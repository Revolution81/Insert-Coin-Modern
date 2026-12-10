/* Insert Coin - Switch Edition: PC simulator backend, for the tests.
 *
 * Reads one command per line on stdin. Before each command it prints the
 * text drawn in the last frame ("T x y text" lines, then "END"):
 *   press A[+B...] [frames]   buttons down for one frame, then idle frames (3)
 *   hold A[+B...] frames      buttons held for that many frames
 *   tap X Y [frames]          a touch tap at X, Y
 *   frames N                  N idle frames
 *   snap FILE                 save the last frame (1280x720) as a PPM picture
 *   canvas FILE               save the last 320x170 canvas as a PPM picture
 *   sub FILE                  (3DS build) save the bottom screen, 320x240
 *   snapr FILE                (3DS build) the right eye's top screen ("snap": the left)
 *   slider X                  (3DS build) the 3D slider, 0..1
 *   ctap X Y [frames]         (3DS build) a tap on the top screen, which a
 *                             real 3DS can't feel: tests use it to pick rows.
 *                             On the 3DS build plain "tap" is the bottom screen.
 *   quit                      the system asks the app to close
 * The console's RNG is a repeatable stream (see plat_random) so runs repeat.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "theme.h"
#include "sha256.h"

extern void (*t_text_hook)(int x, int y, const char *s);

static uint32_t frame[SCR_W * SCR_H], shown[SCR_W * SCR_H], shown_canvas[W * H];
static uint64_t ticks = 1000003;
static int idle;
static uint32_t held_keys;
static int held_frames;

#define MAXT 400
typedef struct { int x, y; char s[120]; } trec;
static trec cur[MAXT], last[MAXT];
static int ncur, nlast;

static void hook(int x, int y, const char *s)
{
    if (ncur < MAXT) {
        cur[ncur].x = x; cur[ncur].y = y;
        strncpy(cur[ncur].s, s, sizeof(cur[ncur].s) - 1);
        cur[ncur].s[sizeof(cur[ncur].s) - 1] = 0;
        ncur++;
    }
}

void plat_init(void) { t_text_hook = hook; setvbuf(stdout, NULL, _IOFBF, 1 << 16); }
void plat_exit(void) { printf("EXIT\n"); fflush(stdout); }
const char *plat_name(void) { return "Simulator"; }
const char *plat_data_dir(void) { const char *d = getenv("IC_DATA"); return d ? d : "simdata"; }
const char *plat_sd_root(void) { return getenv("IC_SDROOT"); }
uint32_t *plat_begin(void) { return frame; }
/* IC_SIM_CONSOLE stands in for the console's secret (3DS and Switch builds) */
int plat_console_key(const char *parts, uint8_t out[32], char *used, int cap)
{
#if 1                                  /* both builds: the 3DS's and the Switch's tie */
    const char *v = getenv("IC_SIM_CONSOLE");
    uint8_t in[64];
    size_t n;
    if (!v || !*v || (parts && strcmp(parts, "sim"))) return 0;
    n = strlen(v) < sizeof(in) ? strlen(v) : sizeof(in);
    memcpy(in, v, n);
    sha256(in, (uint16_t)n, out);
    if (used) snprintf(used, (size_t)cap, "sim");
    return 1;
#else
    (void)parts; (void)out; (void)used; (void)cap;
    return 0;
#endif
}

/* Argon2 helpers: one pthread, so the tests run the many-core path */
#include <pthread.h>
#include <unistd.h>
static pthread_t helper;
static int helper_on;
static void *helper_main(void *a)
{
    void **p = a;
    const char *slow = getenv("IC_SIM_SLOW_HELPER");    /* ms: a helper that starts late, as a busy core */
    if (slow) usleep((useconds_t)atoi(slow) * 1000);
    ((void (*)(void *))p[0])(p[1]);
    return NULL;
}
int plat_workers_run(void (*fn)(void *), void *arg)
{
    static void *pa[2];
    pa[0] = (void *)fn;
    pa[1] = arg;
    helper_on = !getenv("IC_SIM_ONE_CORE") && pthread_create(&helper, NULL, helper_main, pa) == 0;
    return helper_on;
}
#include <time.h>
uint64_t plat_real_ticks(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * PLAT_HZ + (uint64_t)t.tv_nsec * (PLAT_HZ / 1000000) / 1000;
}
void plat_workers_done(void) {}
void plat_workers_wait(void) { if (helper_on) pthread_join(helper, NULL); helper_on = 0; }

void plat_brightness(int level) { if (level) printf("BRIGHTNESS %d\n", level); }

uint32_t plat_kdf_max_kib(void) { const char *v = getenv("IC_SIM_KDF_MAX_KIB"); return v ? (uint32_t)atoi(v) : 0; }

/* the camera (3DS build): a playlist of PGM frames, CAM_W x CAM_H, set
 * with "cam FILE..." ("cam none": no camera); none set: a flat grey */
static char cam_list[16][128];
static int cam_n, cam_i, cam_none;
#ifdef IC_3DS
static int cam_is_open;
#endif
static uint8_t cam_buf[CAM_W * CAM_H];
#ifdef IC_3DS
uint8_t plat_cam_open(void) { if (cam_none) return 0; cam_is_open = 1; printf("CAM ON\n"); return 1; }
void plat_cam_close(void) { if (cam_is_open) printf("CAM OFF\n"); cam_is_open = 0; }
static int load_pgm(const char *path, uint8_t *g)
{
    FILE *f = fopen(path, "rb");
    int w, h, mx;
    if (!f) return 0;
    if (fscanf(f, "P5 %d %d %d", &w, &h, &mx) != 3 || w != CAM_W || h != CAM_H) { fclose(f); return 0; }
    fgetc(f);
    if (fread(g, 1, CAM_W * CAM_H, f) != CAM_W * CAM_H) { fclose(f); return 0; }
    fclose(f);
    return 1;
}
int plat_cam_frame(uint8_t *gray)
{
    if (!cam_is_open) return -1;
    if (!cam_n) { memset(gray, 90, CAM_W * CAM_H); return 1; }
    if (!load_pgm(cam_list[cam_i % cam_n], gray)) return -1;
    cam_i++;
    return 1;
}
uint8_t plat_cam_noise(uint8_t out[32])
{
    static uint32_t n;
    uint8_t in[20];
    if (cam_none) return 0;
    memcpy(in, "sim-camera-noise", 16);
    memcpy(in + 16, &n, 4);
    n++;
    sha256(in, 20, out);
    return 1;
}
#else
uint8_t plat_cam_open(void) { return 0; }
int plat_cam_frame(uint8_t *gray) { (void)gray; return -1; }
void plat_cam_close(void) {}
uint8_t plat_cam_noise(uint8_t out[32]) { (void)out; return 0; }
#endif
#ifdef IC_3DS
static uint32_t frame_r[SCR_W * SCR_H], shown_r[SCR_W * SCR_H];
static float slider;
uint32_t *plat_begin_right(void) { return frame_r; }
void plat_dirty_rows(int y0, int y1) { (void)y0; (void)y1; }
float plat_3d_level(void) { return slider; }
#else
uint32_t *plat_begin_right(void) { return NULL; }
void plat_dirty_rows(int y0, int y1) { (void)y0; (void)y1; }
float plat_3d_level(void) { return 0; }
#endif
#ifdef IC_3DS
static uint32_t subfb[SUB_W * SUB_H], shown_sub[SUB_W * SUB_H];
uint32_t *plat_sub_begin(void) { return subfb; }
void plat_sub_end(void) {}
#else
uint32_t *plat_sub_begin(void) { return NULL; }
void plat_sub_end(void) {}
#endif

void plat_end(void)
{
    memcpy(shown, frame, sizeof(frame));
    memcpy(shown_canvas, canvas, sizeof(canvas));
#ifdef IC_3DS
    memcpy(shown_r, frame_r, sizeof(frame_r));
    memcpy(shown_sub, subfb, sizeof(subfb));
#endif
    memcpy(last, cur, sizeof(trec) * (size_t)ncur);
    nlast = ncur;
    ncur = 0;            /* the app draws the next canvas before plat_begin */
    ticks += PLAT_HZ / 60 + (ticks % 7);
}

uint64_t plat_ticks(void) { return ticks; }

/* A deterministic stand-in for the console's RNG, so test runs repeat:
 * bytes of SHA-256("insert-coin-sim-rng" || counter), a new block each time. */
#include "sha256.h"
uint8_t plat_random(void *out, uint32_t n)
{
    static uint32_t ctr;
    uint8_t blk[32], in[24];
    for (uint32_t i = 0; i < n; i += 32) {
        memcpy(in, "insert-coin-sim-rng", 19);
        memcpy(in + 19, &ctr, 4);
        ctr++;
        sha256(in, 23, blk);
        memcpy((uint8_t *)out + i, blk, n - i < 32 ? n - i : 32);
    }
    if (getenv("IC_SIM_RNG_LOG")) {          /* tests check the seed recipe with these */
        printf("RNG %u ", (unsigned)n);
        for (uint32_t i = 0; i < n; i++) printf("%02x", ((uint8_t *)out)[i]);
        printf("\n");
    }
    return 1;
}

void plat_motion_read(plat_motion *m)
{
    for (int i = 0; i < 3; i++) { m->acc[i] = (float)(ticks % 97) / 97.0f; m->gyro[i] = (float)i; }
}

void plat_rumble(uint8_t strong) { (void)strong; }
void plat_battery(double *frac, int *charging) { *frac = 0.8; *charging = 0; }

uint8_t plat_wireless_on(void) { const char *n = getenv("IC_SIM_NET"); return n && *n == '1'; }
void plat_audio_play(const int16_t *pcm, uint32_t n) { (void)pcm; (void)n; }
void plat_sound_event(const char *name) { printf("SND %s\n", name); }
uint8_t plat_net_up(void) { const char *n = getenv("IC_SIM_NET"); return n && *n == '1'; }

static uint32_t keybits(const char *s)
{
    static const struct { const char *n; uint32_t b; } K[] = {
        {"A", K_A}, {"B", K_B}, {"X", K_X}, {"Y", K_Y}, {"L", K_L}, {"R", K_R},
        {"ZL", K_ZL}, {"ZR", K_ZR}, {"PLUS", K_PLUS}, {"MINUS", K_MINUS},
        {"UP", K_UP}, {"DOWN", K_DOWN}, {"LEFT", K_LEFT}, {"RIGHT", K_RIGHT}, {0, 0}};
    uint32_t b = 0;
    char buf[64], *t, *save = 0;
    strncpy(buf, s, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    for (t = strtok_r(buf, "+", &save); t; t = strtok_r(0, "+", &save)) {
        int k;
        for (k = 0; K[k].n; k++) if (!strcmp(K[k].n, t)) b |= K[k].b;
        if (!K[k].n && !b) { fprintf(stderr, "sim: unknown key %s\n", t); }
    }
    return b;
}

static void dump(void)
{
    for (int i = 0; i < nlast; i++) printf("T %d %d %s\n", last[i].x, last[i].y, last[i].s);
    printf("END\n");
    fflush(stdout);
}

static void snap(const char *path, const uint32_t *px, int w, int h)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        uint32_t c = px[i];
        fputc(c & 0xFF, f); fputc((c >> 8) & 0xFF, f); fputc((c >> 16) & 0xFF, f);
    }
    fclose(f);
}

uint8_t plat_poll(plat_input *in)
{
    char line[256], a[64];
    int n, x, y;
    memset(in, 0, sizeof(*in));
    in->tick = ticks;
    if (held_frames > 0) {
        in->held = held_keys;
        if (--held_frames == 0) held_keys = 0;
        return 1;
    }
    if (idle > 0) { idle--; return 1; }
    for (;;) {
        dump();
        if (!fgets(line, sizeof(line), stdin)) return 0;
        line[strcspn(line, "\r\n")] = 0;
        n = 3;
        if (sscanf(line, "press %63s %d", a, &n) >= 1) {
            in->down = in->held = keybits(a);
            idle = n;
            return 1;
        }
        if (sscanf(line, "hold %63s %d", a, &n) == 2) {
            held_keys = keybits(a);
            in->down = in->held = held_keys;
            held_frames = n;
            return 1;
        }
        if (sscanf(line, "ctap %d %d %d", &x, &y, &n) >= 2) {
            in->tap = 1; in->tx = (int16_t)x; in->ty = (int16_t)y;
            idle = n;
            return 1;
        }
        if (sscanf(line, "tap %d %d %d", &x, &y, &n) >= 2) {
            in->tap = 1; in->tx = (int16_t)x; in->ty = (int16_t)y;
#ifdef IC_3DS
            in->tsub = 1;
#endif
            idle = n;
            return 1;
        }
        if (sscanf(line, "frames %d", &n) == 1) { idle = n > 0 ? n - 1 : 0; return 1; }
#ifdef IC_3DS
        if (!strncmp(line, "snapr ", 6) && sscanf(line + 6, "%63s", a) == 1) { snap(a, shown_r, SCR_W, SCR_H); continue; }
#endif
        if (sscanf(line, "snap %63s", a) == 1) { snap(a, shown, SCR_W, SCR_H); continue; }
        if (sscanf(line, "canvas %63s", a) == 1) { snap(a, shown_canvas, W, H); continue; }
#ifdef IC_3DS
        if (sscanf(line, "sub %63s", a) == 1) { snap(a, shown_sub, SUB_W, SUB_H); continue; }
        if (sscanf(line, "slider %f", &slider) == 1) continue;
#endif
        if (!strncmp(line, "cam ", 4)) {
            char *save = 0, *t;
            cam_n = cam_i = 0;
            cam_none = !strcmp(line + 4, "none");
            for (t = strtok_r(line + 4, " ", &save); t && !cam_none && cam_n < 16; t = strtok_r(0, " ", &save))
                snprintf(cam_list[cam_n++], sizeof(cam_list[0]), "%s", t);
            (void)cam_buf;
            continue;
        }
        if (!strcmp(line, "quit")) return 0;
        fprintf(stderr, "sim: bad command: %s\n", line);
    }
}

#ifndef IC_NO_MAIN
int app_main(void);
int main(void) { return app_main(); }
#endif
