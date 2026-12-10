/* Insert Coin - Switch Edition: screen stack, main loop, input. See ui.h. */
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "ui.h"
#include "settings.h"
#include "sound.h"
#include "net.h"
#include "kbd.h"
#include "plat.h"
#include "signer.h"

#define MAXSTACK 32
static screen *stack[MAXSTACK];
static int depth;
static unsigned gen;          /* bumped on every stack change */
int ui_mode = MODE_VAULT;
void (*ui_idle_hook)(uint64_t idle_ms);

static uint64_t t0;

uint64_t ui_ms(void) { return (plat_ticks() - t0) / (PLAT_HZ / 1000); }

static void show(screen *s)
{
    if (s->on_show) s->on_show(s);
    kbd_attach(s);
}

void ui_push(screen *s)
{
    if (depth < MAXSTACK) stack[depth++] = s;
    gen++;
    show(s);
}

static void drop(screen *s)
{
    gen++;
    if (s->destroy) s->destroy(s);
    else free(s);
}

void ui_pop(void)
{
    if (!depth) return;
    drop(stack[--depth]);
    if (depth) show(stack[depth - 1]);
}

void ui_replace(screen *s)
{
    if (depth) drop(stack[--depth]);
    ui_push(s);
}

void ui_home(void)
{
    while (depth > 1) drop(stack[--depth]);
    if (depth) show(stack[0]);
}

unsigned ui_gen(void) { return gen; }

void ui_home_clear(void)
{
    while (depth) drop(stack[--depth]);
}

screen *ui_top(void) { return depth ? stack[depth - 1] : NULL; }
int ui_depth(void) { return depth; }

uint32_t ui_held;

void ui_status_bar(screen *s)
{
    double bat;
    int chg;
    plat_battery(&bat, &chg);
    t_status_bar(s && s->signer ? MODE_SIGNER : ui_mode, bat, chg,
                 settings.online && net_link_up(), settings.server[0] != 0,
                 s && s->mode == SCR_TEXT ? kbd_badge() : NULL, 0);
}

void ui_quit(void)
{
    while (depth) drop(stack[--depth]);
    kbd_wipe();
    signer_lock();
    memset(canvas, 0, sizeof(canvas));
    plat_exit();
    exit(0);
}

static void bars(uint32_t *fb)
{
    for (int y = 0; y < CV_TOP; y++)
        for (int x = 0; x < SCR_W; x++) {
            fb[y * SCR_W + x] = PAL_INK;
            fb[(SCR_H - 1 - y) * SCR_W + x] = PAL_INK;
        }
}

#ifdef IC_3DS
/* ---- the 3DS top screen: SETUP › SCREEN
 *   FILL   the whole 400x240 (1.25x across, 1.41x down)
 *   FIT    1.25x both ways, 400x212, thin bars above and below
 *   SHARP  1:1, 320x170 in the middle
 * Scaling is by area: each screen pixel takes the canvas pixels it covers,
 * so most stay pure and only the seams between two are blended (crisp,
 * with no pixel drawn wider than its neighbours). */
typedef struct { uint16_t i; uint8_t w; } tap_t;      /* source i, weight of i+1 */

static void make_taps(tap_t *t, int sn, int dn)
{
    for (int o = 0; o < dn; o++) {
        long start = (long)o * sn, end = start + sn, b;
        int i0 = (int)(start / dn), w = 0;
        b = (long)(i0 + 1) * dn;
        if (end > b && i0 + 1 < sn) w = (int)((end - b) * 256 / sn);
        t[o].i = (uint16_t)i0;
        t[o].w = (uint8_t)(w > 255 ? 255 : w);
    }
}

static inline uint32_t mix(uint32_t a, uint32_t b, int w)
{
    uint32_t rb, g;
    if (!w) return a;
    rb = ((a & 0xFF00FFu) * (uint32_t)(256 - w) + (b & 0xFF00FFu) * (uint32_t)w) >> 8;
    g = ((a & 0xFF00u) * (uint32_t)(256 - w) + (b & 0xFF00u) * (uint32_t)w) >> 8;
    return 0xFF000000u | (rb & 0xFF00FFu) | (g & 0xFF00u);
}

/* src (W x H) into dst (stride dstride) at (dx, dy), dw x dh */
void ui_scale(const uint32_t *src, uint32_t *dst, int dstride, int dx, int dy, int dw, int dh)
{
    static tap_t tx[SCR_W], ty[SCR_H];
    static int cw, ch;
    static uint32_t hrow[H][SCR_W];
    if (cw != dw || ch != dh) { make_taps(tx, W, dw); make_taps(ty, H, dh); cw = dw; ch = dh; }
    for (int y = 0; y < H; y++) {
        const uint32_t *s = src + y * W;
        uint32_t *o = hrow[y];
        if (dw == W) { memcpy(o, s, W * 4); continue; }
        for (int x = 0; x < dw; x++) o[x] = mix(s[tx[x].i], s[tx[x].i + (tx[x].w ? 1 : 0)], tx[x].w);
    }
    for (int y = 0; y < dh; y++) {
        uint32_t *o = dst + (dy + y) * dstride + dx;
        const uint32_t *a = hrow[ty[y].i];
        int w = ty[y].w;
        if (!w) { memcpy(o, a, (size_t)dw * 4); continue; }
        {
            const uint32_t *b = hrow[ty[y].i + 1];
            for (int x = 0; x < dw; x++) o[x] = mix(a[x], b[x], w);
        }
    }
}

static void place(int *x, int *y, int *w, int *h)
{
    switch (settings.display) {
    case 1:  *w = SCR_W; *h = H * SCR_W / W; *x = 0; *y = (SCR_H - *h) / 2; break;   /* FIT */
    case 2:  *w = W; *h = H; *x = (SCR_W - W) / 2; *y = (SCR_H - H) / 2; break;       /* SHARP */
    default: *w = SCR_W; *h = SCR_H; *x = 0; *y = 0; break;                           /* FILL */
    }
}

static void frame_ink(uint32_t *fb, int x, int y, int w, int h)
{
    if (w == SCR_W && h == SCR_H) return;
    for (int yy = 0; yy < SCR_H; yy++)
        for (int xx = 0; xx < SCR_W; xx++)
            if (yy < y || yy >= y + h || xx < x || xx >= x + w) fb[yy * SCR_W + xx] = PAL_INK;
}

/* One eye's row of the 3D picture: each canvas pixel moves sideways by its
 * depth (out of the screen: right for the left eye, left for the right),
 * nearer pixels win, and gaps take what was behind.
 * EYE_PX: canvas pixels each eye moves per unit of depth, slider up. */
#define EYE_PX 0.75f
static void eye_row(uint32_t *px, int cy, const int *shift)
{
    static int8_t zb[W];
    const uint32_t *src = canvas + cy * W;
    const int8_t *zs = canvas_z + cy * W;
    memset(zb, -128, sizeof(zb));
    for (int x = 0; x < W; x++) {
        int z = zs[x], tx = x + shift[z + 8];
        if ((unsigned)tx < W && z >= zb[tx]) { px[tx] = src[x]; zb[tx] = (int8_t)z; }
    }
    /* gaps: the farther neighbour's depth, and the canvas pixel that depth
     * would have put here, if that's the background itself */
    for (int x = 0, l = -1; x < W; x++) {
        if (zb[x] != -128) { l = x; continue; }
        {
            int r = x + 1, zf, sx;
            while (r < W && zb[r] == -128) r++;
            zf = l < 0 ? (r < W ? zb[r] : 0) : r >= W ? zb[l] : (zb[l] < zb[r] ? zb[l] : zb[r]);
            sx = x - shift[zf + 8];
            sx = sx < 0 ? 0 : sx >= W ? W - 1 : sx;
            if (zs[sx] <= zf) px[x] = src[sx];
            else px[x] = l < 0 ? px[r] : r >= W ? px[l] : zb[l] <= zb[r] ? px[l] : px[r];
            zb[x] = (int8_t)zf;
        }
    }
}

/* Only what changed is redone: canvas rows are compared with the last
 * frame's (pixels and depth); a changed row is moved for each eye and
 * scaled across again, and only the screen rows it reaches are rebuilt and
 * sent (plat_dirty_rows). A menu cursor moving touches a few rows, not the
 * whole screen: the old 3DS's 268 MHz CPU can't redo 2 x 400 x 240 pixels
 * every frame and keep up. */
static void present_3ds(uint32_t *fb, uint32_t *rfb)
{
    static uint32_t prev[W * H], eye[2][W * H], hrow[2][H][SCR_W];
    static int8_t prevz[W * H];
    static uint8_t changed[H];
    static int valid, last_mode = -1, last_q = -1, last_stereo = -1;
    static tap_t tx[SCR_W], ty[SCR_H];
    float level = plat_3d_level();
    int stereo = rfb && level > 0.02f, q = stereo ? (int)lroundf(level * 32) : 0;
    int x, y, w, h, any = 0, y0 = SCR_H, y1 = -1, sl[17], sr[17];
    place(&x, &y, &w, &h);
    if (!valid || settings.display != last_mode || q != last_q || stereo != last_stereo) {
        memset(changed, 1, sizeof(changed));
        make_taps(tx, W, w);
        make_taps(ty, H, h);
        frame_ink(fb, x, y, w, h);
        if (rfb) frame_ink(rfb, x, y, w, h);
        last_mode = settings.display; last_q = q; last_stereo = stereo; valid = 1;
        y0 = 0; y1 = SCR_H - 1;                          /* bars and all */
    } else
        for (int cy = 0; cy < H; cy++)
            changed[cy] = memcmp(prev + cy * W, canvas + cy * W, W * 4) || memcmp(prevz + cy * W, canvas_z + cy * W, W);
    for (int z = -8; z <= 8; z++) {
        int d = stereo ? (int)lroundf(z * (q / 32.0f) * EYE_PX * 2) : 0;   /* the two eyes apart */
        sl[z + 8] = (d + (d > 0)) / 2;                   /* left: out of the screen = right */
        sr[z + 8] = sl[z + 8] - d;
    }
    for (int cy = 0; cy < H; cy++) {
        if (!changed[cy]) continue;
        any = 1;
        for (int e = 0; e < (stereo ? 2 : 1); e++) {
            const uint32_t *src = canvas + cy * W;
            uint32_t *o = hrow[e][cy];
            if (stereo) { eye_row(eye[e] + cy * W, cy, e ? sr : sl); src = eye[e] + cy * W; }
            if (w == W) memcpy(o, src, W * 4);
            else
                for (int i = 0; i < w; i++) {
                    int k = tx[i].i, wt = tx[i].w;
                    o[i] = wt ? mix(src[k], src[k + 1], wt) : src[k];
                }
        }
    }
    if (any) {
        memcpy(prev, canvas, sizeof(prev));
        memcpy(prevz, canvas_z, sizeof(prevz));
        for (int oy = 0; oy < h; oy++) {
            int i = ty[oy].i, wt = ty[oy].w;
            if (!changed[i] && !(wt && changed[i + 1])) continue;
            for (int e = 0; e < (rfb ? 2 : 1); e++) {
                int ee = stereo ? e : 0;
                uint32_t *o = (e ? rfb : fb) + (y + oy) * SCR_W + x;
                const uint32_t *a = hrow[ee][i];
                if (!wt) memcpy(o, a, (size_t)w * 4);
                else {
                    const uint32_t *bb = hrow[ee][i + 1];
                    for (int k = 0; k < w; k++) o[k] = mix(a[k], bb[k], wt);
                }
            }
            if (y + oy < y0) y0 = y + oy;
            if (y + oy > y1) y1 = y + oy;
        }
    }
    plat_dirty_rows(y0, y1);
}
#endif

/* the canvas, scaled CV_SCALE x and centred, with bars of ink above and below */
static void present(void)
{
    uint32_t *fb = plat_begin(), *rfb = plat_begin_right();
#ifdef IC_3DS
    present_3ds(fb, rfb);
    sub_draw();
    plat_end();
    return;
#endif
    bars(fb);
    for (int cy = 0; cy < H; cy++) {
        uint32_t *row = fb + (CV_TOP + cy * CV_SCALE) * SCR_W;
        const uint32_t *src = canvas + cy * W;
#if CV_SCALE == 1
        memcpy(row + CV_LEFT, src, W * 4);
#else
        for (int cx = 0; cx < W; cx++) {
            uint32_t c = src[cx];
            for (int k = 0; k < CV_SCALE; k++) row[cx * CV_SCALE + k] = c;
        }
        for (int k = 1; k < CV_SCALE; k++) memcpy(row + k * SCR_W, row, SCR_W * 4);
#endif
    }
    if (rfb) memcpy(rfb, fb, SCR_W * SCR_H * 4);        /* flat: the same for both eyes */
    sub_draw();
    plat_end();
}

/* menu-mode buttons -> events */
static int menu_events(const plat_input *in, event *ev, int max)
{
    int n = 0;
    static const struct { uint32_t k; ev_kind kind; int v; } MAP[] = {
        {K_UP, EV_NAV, NAV_UP}, {K_DOWN, EV_NAV, NAV_DOWN}, {K_LEFT, EV_NAV, NAV_LEFT},
        {K_RIGHT, EV_NAV, NAV_RIGHT}, {K_L, EV_NAV, NAV_PGUP}, {K_R, EV_NAV, NAV_PGDN},
        {K_ZL, EV_NAV, NAV_PGUP}, {K_ZR, EV_NAV, NAV_PGDN},
        {K_A, EV_SELECT, 0}, {K_B, EV_BACK, 0}, {K_PLUS, EV_HOME, 0},
        {K_X, EV_HOTKEY, 'X'}, {K_Y, EV_HOTKEY, 'Y'}, {K_MINUS, EV_HOTKEY, '-'},
    };
    for (unsigned i = 0; i < sizeof(MAP) / sizeof(MAP[0]) && n < max; i++)
        if (in->down & MAP[i].k) { ev[n].kind = MAP[i].kind; ev[n].value = MAP[i].v; n++; }
    if (in->tap && !in->tsub && n < max) {
#ifdef IC_3DS
        int x = in->tx, y = in->ty;          /* (only the simulator taps the top: canvas pixels) */
#else
        int x = (in->tx - CV_LEFT) / CV_SCALE, y = (in->ty - CV_TOP) / CV_SCALE;
#endif
        if (y >= 0 && y < H) { ev[n].kind = EV_TAP; ev[n].x = x; ev[n].y = y; n++; }
    }
    return n;
}

static int cur_frame;

/* Sir Signer's screens are drawn in the classic blue, whatever the box
 * colour (ui/appearance.py): they stay recognisable */
static void render_screen(screen *s, int frame)
{
    uint32_t top = pal_win_top, bot = pal_win_bot;
    if (s->signer) { pal_win_top = PAL_WIN_TOP; pal_win_bot = PAL_WIN_BOT; }
    s->render(s, frame);
    pal_win_top = top;
    pal_win_bot = bot;
}

void ui_draw_now(void)
{
    screen *s = ui_top();
    if (!s) return;
    render_screen(s, cur_frame);
    if (s->mode == SCR_TEXT) kbd_render(cur_frame);
    t_stamp(s->signer);
    present();
}

void ui_run(void)
{
    static uint32_t rep_held;
    static int rep_count;
    int frame = 0;
    uint64_t last_blink, last_input;
    plat_input in;
    t0 = plat_ticks();
    last_blink = ui_ms();
    last_input = ui_ms();
    while (depth) {
        screen *s = ui_top();
        event ev[16];
        int n;
        uint32_t dp;
        render_screen(s, frame);
        if (s->mode == SCR_TEXT) kbd_render(frame);
        /* the signer's corner mark goes on last, as on the Cardputer
         * (console.compose): gold shield on its screens, ink otherwise */
        t_stamp(s->signer);
        present();
        if (!plat_poll(&in)) ui_quit();
        ui_held = in.held;
        if (in.down || in.held || in.touching || in.tap) last_input = ui_ms();
        if (ui_idle_hook) ui_idle_hook(ui_ms() - last_input);
        /* d-pad repeat: after 1/3 s held, every 1/12 s */
        dp = in.held & K_DPAD;
        if (dp && dp == rep_held) {
            if (++rep_count >= 20 && (rep_count - 20) % 5 == 0) in.down |= dp;
        } else {
            rep_held = dp;
            rep_count = 0;
        }
        if (s->mode == SCR_TEXT) n = kbd_events(&in, ev, 16);
        else n = menu_events(&in, ev, 16);
        /* the menu boop (SETUP › SOUND): the app's own screens only; the
         * signer's (PIN, words) stay silent, as do the title and the game */
        if (s->mode == SCR_MENU && !s->signer && !s->quiet)
            for (int i = 0; i < n; i++)
                if (ev[i].kind == EV_NAV || ev[i].kind == EV_SELECT || ev[i].kind == EV_BACK ||
                    ev[i].kind == EV_HOME || ev[i].kind == EV_TAP) { sound_menu(); break; }
        {
            unsigned g = gen;
            for (int i = 0; i < n && gen == g; i++) s->handle(s, &ev[i]);
        }
        if (ui_ms() - last_blink >= 500) {
            frame ^= 1;
            last_blink = ui_ms();
        }
        cur_frame = frame;
    }
}
