/* Insert Coin - Argon2 on more than one CPU core.
 *
 * Argon2 splits its memory into lanes (the vault uses 4) that may be filled
 * at the same time; it only has to wait for all of them at each of the
 * four sync points of a pass. The result is the same however many cores do
 * the filling, so vaults are unchanged and still open everywhere.
 *
 * At each sync point the platform starts its helpers (plat_workers_run:
 * a New 3DS's third core, the Switch's cores 1 and 2; an old 3DS has none),
 * and they and this thread take lanes off a shared counter until none are
 * left.
 *
 * A lane can't be split, so a helper much slower than this thread makes
 * everything wait for it at each sync point: slower than one core alone.
 * (That was an old 3DS's second core, which belongs to the system and lends
 * an app only part of its time; it's no longer used.) So:
 *   - first a 20 ms race: this thread and the helpers run the same sums,
 *     and helpers that manage under 45% of this thread's speed aren't used
 *     (for the rest of this power-on: the race is only run once);
 *   - then at every sync point: if, with the waiting, it took nearly as
 *     long as this thread would have taken alone, the helpers stop for the
 *     rest of the hash (and the power-on).
 * (third_party/argon2/core.c calls this when IC_ARGON2_WORKERS is defined.) */
#include <string.h>
#include "argon2.h"
#include "core.h"
#include "plat.h"

typedef struct {
    argon2_instance_t *inst;
    argon2_position_t pos;
    volatile int next;
} lane_job;

static int take_lanes_count(lane_job *j)
{
    int done = 0;
    for (;;) {
        int l = __atomic_fetch_add(&j->next, 1, __ATOMIC_SEQ_CST);
        argon2_position_t p;
        if (l >= (int)j->inst->lanes) break;
        p = j->pos;
        p.lane = (uint32_t)l;
        fill_segment(j->inst, p);
        done++;
    }
    return done;
}

static void take_lanes(void *arg) { (void)take_lanes_count(arg); }

/* ---------------------------------------------------------------- the race */

#define RACE_MAX 4
typedef struct {
    volatile int stop, slot;
    uint64_t start[RACE_MAX], iters[RACE_MAX], end[RACE_MAX];
    volatile uint64_t sink;
} race_t;

/* sums much like Argon2's own (64-bit multiply-add, rotate) */
static uint64_t mix(uint64_t a, int n)
{
    uint64_t b = 0x9E3779B97F4A7C15ULL;
    for (int i = 0; i < n; i++) {
        a = a + b + 2 * (uint64_t)(uint32_t)a * (uint32_t)b;
        b = (b ^ a) >> 24 | (b ^ a) << 40;
    }
    return a ^ b;
}

static void race_run(race_t *r, int me)
{
    uint64_t n = 0, x = (uint64_t)me;
    r->start[me] = plat_real_ticks();
    while (!r->stop) { x = mix(x, 64); n++; }
    r->end[me] = plat_real_ticks();
    r->iters[me] = n;
    r->sink ^= x;
}

static void race_helper(void *arg)
{
    race_t *r = arg;
    int me = __atomic_add_fetch(&r->slot, 1, __ATOMIC_SEQ_CST);
    if (me < RACE_MAX) race_run(r, me);
}

/* 1 if the helpers keep up well enough to be worth using */
static int helpers_fast(int *pct)
{
    race_t r;
    int helpers, ok = 1;
    uint64_t t0, main_rate;
    memset(&r, 0, sizeof(r));
    *pct = -1;
    helpers = plat_workers_run(race_helper, &r);
    if (!helpers) return 0;
    t0 = plat_real_ticks();
    {
        uint64_t n = 0, x = 7;
        r.start[0] = t0;
        while (plat_real_ticks() - t0 < PLAT_HZ / 50) { x = mix(x, 64); n++; }
        r.end[0] = plat_real_ticks();
        r.iters[0] = n;
        r.sink ^= x;
    }
    r.stop = 1;
    plat_workers_wait();
    /* per tick since the main thread started: a helper that started late
     * (or got little time) counts as slow, as it would be in the hash */
    main_rate = r.iters[0] * 1000 / (r.end[0] - r.start[0] + 1);
    *pct = 100;
    for (int i = 1; i <= helpers && i < RACE_MAX; i++) {
        uint64_t rate = r.iters[i] * 1000 / (r.end[i] - t0 + 1);
        int p = main_rate ? (int)(rate * 100 / main_rate) : 0;
        if (p < *pct) *pct = p;
        if (p < 45) ok = 0;
    }
    return ok;
}

/* ---------------------------------------------------------------- the hash */

int kdf_cores_used;      /* the last run: this thread + its helpers */
int kdf_helper_pct = -1; /* the slowest helper's speed in the race, % of this thread's; -1 = not raced */
int kdf_helpers_stopped; /* the last run: helpers dropped part way */
static int helpers_off;  /* found too slow: not tried again this power-on */
static int raced;

int ic_fill_memory_blocks(argon2_instance_t *inst)
{
    int use = inst->lanes > 1 && !helpers_off;
    if (use && !raced) {
        int pct = 0;
        raced = 1;
        if (!helpers_fast(&pct)) helpers_off = 1;
        kdf_helper_pct = pct;
        use = !helpers_off;
    }
    kdf_cores_used = 1;
    kdf_helpers_stopped = 0;
    for (uint32_t r = 0; r < inst->passes; ++r)
        for (uint32_t s = 0; s < ARGON2_SYNC_POINTS; ++s) {
            lane_job j;
            int helpers, mine;
            uint64_t t0, t1, t2;
            j.inst = inst;
            j.pos.pass = r;
            j.pos.lane = 0;
            j.pos.slice = (uint8_t)s;
            j.pos.index = 0;
            j.next = 0;
            helpers = use ? plat_workers_run(take_lanes, &j) : 0;
            t0 = plat_real_ticks();
            mine = take_lanes_count(&j);
            t1 = plat_real_ticks();
            plat_workers_wait();          /* the sync point: every lane done */
            t2 = plat_real_ticks();
            if (helpers + 1 > kdf_cores_used) kdf_cores_used = helpers + 1;
            /* with the waiting, no quicker than this thread alone (all the
             * lanes at its own pace, less a tenth): the helpers are too slow */
            if (helpers && mine && (t2 - t0) * 10 * (uint64_t)mine >= 9 * (uint64_t)inst->lanes * (t1 - t0)) {
                use = 0;
                helpers_off = 1;
                kdf_helpers_stopped = 1;
            }
        }
    plat_workers_done();
    return ARGON2_OK;
}
