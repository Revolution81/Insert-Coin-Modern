/* Insert Coin - Switch Edition: COIN INVADERS (ui/arcade.py), the game
 * behind the game PIN. Entered at unlock, the game PIN opens this instead
 * of the wallet, so the app looks like what it's styled as: a little
 * arcade game. The signer stays locked (or, in game+wipe mode, has already
 * erased everything).
 *
 * One stage that repeats, a bit faster each wave: five rows of invaders
 * marching and dropping bombs, three shields that wear away, a bonus
 * saucer, three lives, score and a saved high score.
 *
 * Switch: d-pad / stick move, A (or up) fires and starts, hold + for 1.5 s
 * to leave. Touch: tap left or right of the ship to move, on it to fire. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "arcade.h"
#include "widgets.h"
#include "settings.h"
#include "plat.h"
#include "sound.h"

#define TOP 14
#define GROUND 164
#define HOLD_TO_EXIT 1500
#define COLS 9
#define NINV (5 * COLS)

#define C_BG    0xFF080000u
#define C_STAR1 0xFF603C3Cu
#define C_STAR2 0xFFAA7878u
#define C_HUD   0xFF502828u

static const char *const SQUID[2][8] = {
    { "....xxxx....", "...xxxxxx...", "..xxxxxxxx..", ".xx.xxxx.xx.",
      ".xxxxxxxxxx.", "...x....x...", "..x.xxxx.x..", ".x.x....x.x." },
    { "....xxxx....", "...xxxxxx...", "..xxxxxxxx..", ".xx.xxxx.xx.",
      ".xxxxxxxxxx.", "..x.x..x.x..", ".x........x.", "..x......x.." } };
static const char *const CRAB[2][8] = {
    { "..x......x..", "...x....x...", "..xxxxxxxx..", ".xx.xxxx.xx.",
      "xxxxxxxxxxxx", "x.xxxxxxxx.x", "x.x......x.x", "...xx..xx..." },
    { "..x......x..", "x..x....x..x", "x.xxxxxxxx.x", "xxx.xxxx.xxx",
      "xxxxxxxxxxxx", ".xxxxxxxxxx.", "..x......x..", ".x........x." } };
static const char *const OCTO[2][8] = {
    { "....xxxx....", ".xxxxxxxxxx.", "xxxxxxxxxxxx", "xxx..xx..xxx",
      "xxxxxxxxxxxx", "..xxx..xxx..", ".xx..xx..xx.", "..xx....xx.." },
    { "....xxxx....", ".xxxxxxxxxx.", "xxxxxxxxxxxx", "xxx..xx..xxx",
      "xxxxxxxxxxxx", "...xx..xx...", "..xx.xx.xx..", "xx........xx" } };
static const char *const SHIP[8] = { "......x......", ".....xxx.....", ".....xxx.....", ".xxxxxxxxxxx.",
                                     "xxxxxxxxxxxxx", "xxxxxxxxxxxxx", "xxxxxxxxxxxxx", "xxxxxxxxxxxxx" };
static const char *const SAUCER[7] = { ".....xxxxxx.....", "...xxxxxxxxxx...", "..xxxxxxxxxxxx..", ".xx.xx.xx.xx.xx.",
                                       "xxxxxxxxxxxxxxxx", "..xxx..xx..xxx..", "...x........x..." };
static const char *const BOOM[8] = { "x..x...x..x.", ".x..x.x..x..", "..x.....x...", "xx.......xx.",
                                     "..x.....x...", ".x..x.x..x..", "x..x...x..x.", "............" };
static const char *const SHIELD[6] = { "...xxxxx...", "..xxxxxxx..", ".xxxxxxxxx.", "xxxxxxxxxxx",
                                       "xxxxxxxxxxx", "xxx.....xxx" };
enum { SQ, CR, OC };
static const int ROWS[5] = { SQ, CR, CR, OC, OC };
static const int PTS[3] = { 30, 20, 10 };

typedef struct { float x, y; int kind, alive; } inv_t;
typedef struct { float x, y; uint64_t until; int ship; } boom_t;

typedef struct {
    screen s;
    void (*on_exit)(void);
    int state;                   /* 0 title, 1 play, 2 over */
    uint64_t last, exit_since, over_at, dead_until, wave_until;
    int exited;
    float stars[40][3];
    int score, lives, wave, hi;
    inv_t inv[NINV];
    int dir, anim;
    float step_t, ship_x;
    int has_shot;
    float shot[2];
    float bombs[6][2];
    int nbombs;
    boom_t booms[16];
    int nbooms;
    uint8_t shield[3][6][11];
    int has_saucer;
    float saucer[2], saucer_t;
    uint32_t rng;
    uint32_t prev_held;
} arc_s;

static uint32_t rnd(arc_s *a) { a->rng ^= a->rng << 13; a->rng ^= a->rng >> 17; a->rng ^= a->rng << 5; return a->rng; }
static float frand(arc_s *a) { return (float)(rnd(a) % 100000) / 100000.0f; }

static void sprite(const char *const *rows, int h, int x, int y, uint32_t c)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; rows[j][i]; i++)
            if (rows[j][i] != '.' && x + i >= 0 && x + i < W && y + j >= 0 && y + j < H) t_point(x + i, y + j, c);
}

static const char *const *inv_rows(int kind, int f) { return kind == SQ ? SQUID[f] : kind == CR ? CRAB[f] : OCTO[f]; }
static uint32_t inv_color(int kind) { return kind == SQ ? PAL_PINK : kind == CR ? PAL_CYAN : PAL_GREEN; }

static void new_wave(arc_s *a)
{
    int k = 0;
    a->wave++;
    for (int r = 0; r < 5; r++)
        for (int c = 0; c < COLS; c++, k++) { a->inv[k].x = 34 + c * 24; a->inv[k].y = 26 + r * 14; a->inv[k].kind = ROWS[r]; a->inv[k].alive = 1; }
    a->dir = 1; a->step_t = 0; a->anim = 0;
    a->ship_x = W / 2 - 6;
    a->has_shot = 0; a->nbombs = 0; a->nbooms = 0;
    for (int i = 0; i < 3; i++)
        for (int r = 0; r < 6; r++)
            for (int c = 0; c < 11; c++) a->shield[i][r][c] = SHIELD[r][c] == 'x';
    a->has_saucer = 0; a->saucer_t = 12;
    a->dead_until = 0; a->wave_until = 0;
}

static void new_game(arc_s *a)
{
    a->score = 0; a->lives = 3; a->wave = 0;
    new_wave(a);
    a->state = 1;
}

static int shield_hit(arc_s *a, float px, float py, int down)
{
    for (int i = 0; i < 3; i++) {
        int sx = 48 + i * 96, sy = 132, c = (int)((px - sx) / 2), r = (int)((py - sy) / 2);
        if (px < sx || py < sy || c >= 11 || r >= 6 || !a->shield[i][r][c]) continue;
        /* a small bite around the hit, deeper in the bullet's direction */
        static const int D[4][2] = { { 0, 0 }, { -1, 0 }, { 1, 0 }, { 0, 1 } };
        for (int k = 0; k < 4; k++) {
            int cc = c + D[k][0], rr = r + (k == 3 ? (down ? 1 : -1) : D[k][1]);
            if (cc < 0 || cc >= 11 || rr < 0 || rr >= 6) continue;
            if (k == 0 || frand(a) < 0.6f) a->shield[i][rr][cc] = 0;
        }
        return 1;
    }
    return 0;
}

static void add_boom(arc_s *a, float x, float y, uint64_t until, int ship)
{
    if (a->nbooms < 16) { a->booms[a->nbooms].x = x; a->booms[a->nbooms].y = y; a->booms[a->nbooms].until = until; a->booms[a->nbooms].ship = ship; a->nbooms++; }
}

static void game_over(arc_s *a, uint64_t now)
{
    a->state = 2;
    a->over_at = now;
    if (a->score > a->hi) { a->hi = a->score; settings.arcade_hi = a->hi; settings_save(); }
}

static void ship_hit(arc_s *a, uint64_t now)
{
    a->lives--;
    add_boom(a, a->ship_x, GROUND - 8, now + 800, 1);
    a->nbombs = 0;
    a->has_shot = 0;
    plat_rumble(1);
    sound_play("game_hit");
    if (a->lives <= 0) game_over(a, now);
    else a->dead_until = now + 1200;
}

static void shot_hits(arc_s *a, uint64_t now)
{
    float x = a->shot[0], y = a->shot[1];
    if (y < TOP) { a->has_shot = 0; return; }
    if (shield_hit(a, x, y, 0)) { a->has_shot = 0; return; }
    for (int i = 0; i < NINV; i++) {
        inv_t *v = &a->inv[i];
        if (v->alive && v->x - 1 <= x && x <= v->x + 12 && v->y <= y && y <= v->y + 8) {
            v->alive = 0;
            a->score += PTS[v->kind];
            add_boom(a, v->x, v->y, now + 250, 0);
            a->has_shot = 0;
            sound_play("game_boom");
            return;
        }
    }
    if (a->has_saucer && a->saucer[0] <= x && x <= a->saucer[0] + 15 && TOP + 4 <= y && y <= TOP + 11) {
        static const int B[4] = { 50, 100, 150, 300 };
        a->score += B[rnd(a) % 4];
        add_boom(a, a->saucer[0] + 2, TOP + 4, now + 400, 0);
        a->has_saucer = 0;
        a->has_shot = 0;
        sound_play("game_boom");
    }
}

static void update(arc_s *a, uint64_t now)
{
    float dt;
    int alive = 0;
    float maxy = 0;
    uint32_t held = ui_held, pressed = held & ~a->prev_held;
    a->prev_held = held;
    if (!a->last) a->last = now;
    dt = (float)(now - a->last) / 1000.0f;
    if (dt > 0.1f) dt = 0.1f;
    a->last = now;
    /* hold + to leave */
    if (held & K_PLUS) { if (!a->exit_since) a->exit_since = now; }
    else a->exit_since = 0;
    if (a->exit_since && now - a->exit_since >= HOLD_TO_EXIT && !a->exited) {
        a->exited = 1;
        a->on_exit();
        return;
    }
    for (int i = 0; i < 40; i++) {
        a->stars[i][1] += a->stars[i][2] * 6 * dt;
        if (a->stars[i][1] >= H) a->stars[i][1] = TOP;
    }
    if (pressed & (K_A | K_UP | K_ZR | K_R)) {
        if (a->state == 0 || (a->state == 2 && now >= a->over_at + 1000)) { new_game(a); return; }
        if (a->state == 1 && !a->has_shot && now >= a->dead_until) {
            a->has_shot = 1; a->shot[0] = a->ship_x + 6; a->shot[1] = GROUND - 10;
            sound_play("game_shot");
        }
    }
    if (a->state != 1) return;
    if (a->wave_until && now < a->wave_until) return;
    a->wave_until = 0;
    if (now >= a->dead_until) {
        int v = ((held & K_RIGHT) ? 1 : 0) - ((held & K_LEFT) ? 1 : 0);
        a->ship_x += v * 130 * dt;
        if (a->ship_x < 4) a->ship_x = 4;
        if (a->ship_x > W - 17) a->ship_x = W - 17;
    }
    /* the shot, in 2 px steps so it can't pass through an invader */
    if (a->has_shot) {
        float dist = 260 * dt;
        while (dist > 0 && a->has_shot) {
            float st = dist < 2 ? dist : 2;
            dist -= st;
            a->shot[1] -= st;
            shot_hits(a, now);
        }
    }
    /* the march: fewer invaders, faster; each wave a little quicker */
    for (int i = 0; i < NINV; i++) if (a->inv[i].alive) alive++;
    if (alive) {
        float frac = (float)alive / NINV, sp = 1 - 0.07f * (a->wave - 1);
        float interval = (0.05f + 0.55f * frac) * (sp < 0.55f ? 0.55f : sp);
        if (interval < 0.04f) interval = 0.04f;
        a->step_t += dt;
        if (a->step_t >= interval) {
            float lo = 1e9f, hi = -1e9f;
            a->step_t = 0;
            a->anim ^= 1;
            for (int i = 0; i < NINV; i++) if (a->inv[i].alive) { if (a->inv[i].x < lo) lo = a->inv[i].x; if (a->inv[i].x + 12 > hi) hi = a->inv[i].x + 12; }
            if ((a->dir > 0 && hi + 4 > W - 4) || (a->dir < 0 && lo - 4 < 4)) {
                for (int i = 0; i < NINV; i++) a->inv[i].y += 6;
                a->dir = -a->dir;
            } else {
                for (int i = 0; i < NINV; i++) a->inv[i].x += 4 * a->dir;
            }
            /* the bottom invader of a random column drops a bomb now and then */
            if (a->nbombs < 2 + (a->wave / 2 < 2 ? a->wave / 2 : 2) && frand(a) < 0.35f) {
                int pick = (int)(rnd(a) % (uint32_t)alive), k = 0;
                for (int i = 0; i < NINV; i++) {
                    if (!a->inv[i].alive) continue;
                    if (k++ == pick) {
                        inv_t *b = &a->inv[i];
                        for (int j = 0; j < NINV; j++)
                            if (a->inv[j].alive && (int)(a->inv[j].x / 4 + 0.5f) == (int)(b->x / 4 + 0.5f) && a->inv[j].y > b->y) b = &a->inv[j];
                        a->bombs[a->nbombs][0] = b->x + 6; a->bombs[a->nbombs][1] = b->y + 8; a->nbombs++;
                        break;
                    }
                }
            }
        }
    }
    /* bombs */
    for (int i = 0; i < a->nbombs; ) {
        float dist = (80 + 8 * (a->wave < 6 ? a->wave : 6)) * dt;
        int gone = 0;
        while (dist > 0 && !gone) {
            float st = dist < 2 ? dist : 2;
            dist -= st;
            a->bombs[i][1] += st;
            if (a->bombs[i][1] > GROUND || shield_hit(a, a->bombs[i][0], a->bombs[i][1], 1)) gone = 1;
            else if (now >= a->dead_until && a->ship_x - 1 <= a->bombs[i][0] && a->bombs[i][0] <= a->ship_x + 13 &&
                     GROUND - 8 <= a->bombs[i][1] && a->bombs[i][1] <= GROUND) {
                ship_hit(a, now);
                return;
            }
        }
        if (gone) { a->bombs[i][0] = a->bombs[a->nbombs - 1][0]; a->bombs[i][1] = a->bombs[a->nbombs - 1][1]; a->nbombs--; }
        else i++;
    }
    /* the saucer */
    if (!a->has_saucer) {
        a->saucer_t -= dt;
        if (a->saucer_t <= 0) {
            int d = rnd(a) & 1 ? 1 : -1;
            a->has_saucer = 1;
            a->saucer[0] = d < 0 ? W : -16;
            a->saucer[1] = (float)d;
            a->saucer_t = 15 + frand(a) * 10;
        }
    } else {
        a->saucer[0] += a->saucer[1] * 60 * dt;
        if (a->saucer[0] < -20 || a->saucer[0] > W + 4) a->has_saucer = 0;
    }
    for (int i = 0; i < a->nbooms; ) { if (a->booms[i].until <= now) a->booms[i] = a->booms[--a->nbooms]; else i++; }
    for (int i = 0; i < NINV; i++) if (a->inv[i].alive && a->inv[i].y > maxy) maxy = a->inv[i].y;
    if (!alive) { new_wave(a); a->wave_until = now + 1200; }
    else if (maxy + 8 >= GROUND - 10) game_over(a, now);       /* they landed */
}

static void arc_render(screen *s, int frame)
{
    arc_s *a = (arc_s *)s;
    uint64_t now = ui_ms();
    char hud[32];
    (void)frame;
    update(a, now);
    if (a->exited) return;
    /* 3D (3DS): space far back, slow stars furthest; invader rows step
     * forward; shields, the ship and its shots in front; explosions pop */
    t_depth(Z_FAR);
    t_rect(0, 0, W - 1, H - 1, C_BG);
    for (int i = 0; i < 40; i++) {
        t_depth(a->stars[i][2] == 1 ? Z_FAR : Z_BACK - 1);
        t_point((int)a->stars[i][0], (int)a->stars[i][1], a->stars[i][2] == 1 ? C_STAR1 : C_STAR2);
    }
    t_depth(0);
    /* the HUD starts after the corner the signer always paints */
    snprintf(hud, sizeof(hud), "SCORE %06d", a->score);
    t_text(18, 2, hud, &FONT_TINY, PAL_WHITE, 0, ALIGN_LEFT);
    snprintf(hud, sizeof(hud), "HI %06d", a->hi);
    t_text(W / 2, 2, hud, &FONT_TINY, PAL_GOLD, 1, ALIGN_CENTER);
    for (int i = 0; i < (a->state == 1 ? a->lives : 0); i++) sprite(SHIP, 8, W - 16 - i * 16, 3, PAL_GOLD);
    t_line_h(0, W - 1, TOP - 1, C_HUD);
    if (a->state == 0) {
        static const char *const PTXT[3] = { "= 30 PTS", "= 20 PTS", "= 10 PTS" };
        int y = 74;
        t_depth(Z_NEAR);
        t_text(W / 2, 26, "COIN", &FONT_BIG, PAL_GOLD, 1, ALIGN_CENTER);
        t_text(W / 2, 46, "INVADERS", &FONT_BIG, PAL_GOLD, 1, ALIGN_CENTER);
        t_depth(0);
        for (int k = 0; k < 3; k++, y += 14) {
            sprite(inv_rows(k, (int)(now / 500) % 2), 8, 112, y, inv_color(k));
            t_text(134, y, PTXT[k], &FONT_TINY, PAL_LIGHT, 0, ALIGN_LEFT);
        }
        sprite(SAUCER, 7, 110, y, PAL_RED);
        t_text(134, y, "= ??? PTS", &FONT_TINY, PAL_LIGHT, 0, ALIGN_LEFT);
        if ((now / 500) % 2 == 0) t_text(W / 2, 136, "PRESS A TO START", &FONT_TINY, PAL_WHITE, 1, ALIGN_CENTER);
        t_text(W / 2, 152, "< > MOVE   A FIRE", &FONT_TINY, PAL_GREY, 0, ALIGN_CENTER);
    } else {
        int blink = now < a->dead_until && (now / 125) % 2 == 0, dying = 0;
        for (int i = 0; i < NINV; i++)
            if (a->inv[i].alive) {
                int z = ((int)a->inv[i].y - 26) / 28 - 1;      /* they come closer as they descend */
                t_depth(z < Z_BACK ? Z_BACK : z > 1 ? 1 : z);
                sprite(inv_rows(a->inv[i].kind, a->anim), 8, (int)a->inv[i].x, (int)a->inv[i].y, inv_color(a->inv[i].kind));
            }
        t_depth(1);
        for (int i = 0; i < 3; i++)
            for (int r = 0; r < 6; r++)
                for (int c = 0; c < 11; c++)
                    if (a->shield[i][r][c]) t_rect(48 + i * 96 + c * 2, 132 + r * 2, 49 + i * 96 + c * 2, 133 + r * 2, PAL_GREEN);
        t_depth(Z_BACK);
        if (a->has_saucer) sprite(SAUCER, 7, (int)a->saucer[0], TOP + 4, PAL_RED);
        t_depth(Z_NEAR);
        for (int i = 0; i < a->nbooms; i++) if (a->booms[i].ship) dying = 1;
        if (a->state == 1 && !dying && !blink) sprite(SHIP, 8, (int)a->ship_x, GROUND - 8, PAL_GOLD);
        if (a->has_shot) for (int k = 0; k <= 4; k++) t_point((int)a->shot[0], (int)a->shot[1] + k, PAL_WHITE);
        for (int i = 0; i < a->nbombs; i++) {
            int x = (int)a->bombs[i][0], y = (int)a->bombs[i][1], zig = (y / 3) % 2;
            for (int k = 0; k <= 2; k++) t_point(x - zig + (zig * 2 * k) / 2, y + k, PAL_ORANGE_LT);
            for (int k = 0; k <= 2; k++) t_point(x + zig - (zig * 2 * k) / 2, y + 2 + k, PAL_ORANGE_LT);
        }
        t_depth(Z_POP);
        for (int i = 0; i < a->nbooms; i++) sprite(BOOM, 8, (int)a->booms[i].x, (int)a->booms[i].y, a->booms[i].ship ? PAL_ORANGE : PAL_WHITE);
        t_depth(0);
        t_line_h(0, W - 1, GROUND + 1, PAL_GREEN_DK);
        if (a->state == 2) {
            t_depth(Z_POP);
            t_rect(70, 66, W - 71, 110, PAL_RED);
            t_rect(71, 67, W - 72, 109, C_BG);
            t_text(W / 2, 74, "GAME OVER", &FONT_BIG, PAL_RED, 1, ALIGN_CENTER);
            if (now >= a->over_at + 1000 && (now / 500) % 2 == 0)
                t_text(W / 2, 96, "INSERT COIN  (A)", &FONT_TINY, PAL_GOLD, 1, ALIGN_CENTER);
        } else if (a->wave_until) {
            char w[16];
            snprintf(w, sizeof(w), "WAVE %d", a->wave);
            t_depth(Z_NEAR);
            t_text(W / 2, 80, w, &FONT_BIG, PAL_GOLD, 1, ALIGN_CENTER);
        }
        t_depth(0);
    }
    if (a->exit_since) {
        float f = (float)(now - a->exit_since) / HOLD_TO_EXIT;
        if (f > 1) f = 1;
        t_rect(W / 2 - 50, H - 9, W / 2 + 50, H - 4, PAL_GREY);
        t_rect(W / 2 - 49, H - 8, W / 2 + 49, H - 5, C_BG);
        if (f > 0) t_rect(W / 2 - 49, H - 8, W / 2 - 49 + (int)(98 * f), H - 5, PAL_GOLD);
    }
}

static void arc_handle(screen *s, const event *e)
{
    arc_s *a = (arc_s *)s;
    /* touch: left or right of the ship moves it a step, on it fires */
    if (e->kind == EV_TAP && a->state == 1) {
        if (e->x < a->ship_x - 4) a->ship_x -= 12;
        else if (e->x > a->ship_x + 16) a->ship_x += 12;
        else if (!a->has_shot) { a->has_shot = 1; a->shot[0] = a->ship_x + 6; a->shot[1] = GROUND - 10; sound_play("game_shot"); }
    } else if (e->kind == EV_TAP && a->state != 1) {
        if (a->state == 0 || ui_ms() >= a->over_at + 1000) new_game(a);
    }
}

screen *arcade_screen(void (*on_exit)(void))
{
    arc_s *a = calloc(1, sizeof(*a));
    a->s.title = "";
    a->s.mode = SCR_MENU;
    a->s.render = arc_render;
    a->s.handle = arc_handle;
    a->s.quiet = 1;
    a->on_exit = on_exit;
    a->hi = settings.arcade_hi;
    plat_random(&a->rng, 4);
    if (!a->rng) a->rng = 0x1234567;
    for (int i = 0; i < 40; i++) {
        a->stars[i][0] = (float)(rnd(a) % W);
        a->stars[i][1] = (float)(TOP + rnd(a) % (H - TOP));
        a->stars[i][2] = (float)(1 + rnd(a) % 2);
    }
    a->prev_held = ui_held;
    return &a->s;
}
