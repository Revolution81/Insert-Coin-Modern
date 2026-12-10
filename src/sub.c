/* Insert Coin - the second screen (the 3DS's bottom screen, 320x240).
 *
 * Everything happens on the top screen; the bottom (touch) screen helps:
 *   - while typing: the keyboard, big keys for the stylus (kbd.c);
 *   - while scanning: the camera's live picture, to aim with;
 *   - whenever a screen shows a QR code: the same code, as big as it fits
 *     (phones and webcams read it much more easily);
 *   - otherwise: the title scene.
 * The keyboard, title and anything else from theme.c are drawn on the
 * canvas, put back after, and copied 1:1 into the middle. */
#include <string.h>
#include "plat.h"
#include "theme.h"
#include "screens.h"
#include "ui.h"
#include "kbd.h"
#include "camera.h"
#include "../third_party/qrcodegen/qrcodegen.h"

extern uint8_t t_qr_last[qrcodegen_BUFFER_LEN_MAX];
extern unsigned t_qr_count;
extern void (*t_text_hook)(int x, int y, const char *s);

#define PAD_Y ((SUB_H - H) / 2)

static uint32_t saved[W * H];
static unsigned seen_qr, seen_cam;
static uint64_t last_ms = ~0ull;
static int showing;        /* 0 nothing yet, 1 title, 2 qr, 3 camera, 4 keyboard */
static unsigned title_frame;
static int on_title;

static void fill(uint32_t *t, int x0, int y0, int x1, int y1, uint32_t c)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= SUB_W) x1 = SUB_W - 1;
    if (y1 >= SUB_H) y1 = SUB_H - 1;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) t[y * SUB_W + x] = c;
}

static void big_qr(uint32_t *t)
{
    int n = qrcodegen_getSize(t_qr_last), m = (SUB_H - 8) / (n + 4), size, x0, y0;
    if (m < 1) m = 1;
    size = (n + 4) * m;
    x0 = (SUB_W - size) / 2;
    y0 = (SUB_H - size) / 2;
    fill(t, 0, 0, SUB_W - 1, SUB_H - 1, PAL_INK);
    fill(t, x0, y0, x0 + size - 1, y0 + size - 1, PAL_WHITE);
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++)
            if (qrcodegen_getModule(t_qr_last, i, j)) {
                int px = x0 + (i + 2) * m, py = y0 + (j + 2) * m;
                fill(t, px, py, px + m - 1, py + m - 1, PAL_INK);
            }
}

/* the camera's picture: the middle 320 of its 400 columns, gold brackets */
static void camera(uint32_t *t, const uint8_t *g)
{
    int off = (CAM_W - SUB_W) / 2;
    for (int y = 0; y < SUB_H; y++)
        for (int x = 0; x < SUB_W; x++) {
            uint32_t v = g[y * CAM_W + off + x];
            t[y * SUB_W + x] = 0xFF000000u | v << 16 | v << 8 | v;
        }
    for (int k = 0; k < 4; k++) {
        int cx = k & 1 ? SUB_W - 40 : 40, cy = k & 2 ? SUB_H - 30 : 30, sx = k & 1 ? -1 : 1, sy = k & 2 ? -1 : 1;
        fill(t, sx > 0 ? cx : cx - 24, cy, sx > 0 ? cx + 24 : cx, cy + 2, PAL_GOLD);
        fill(t, cx, sy > 0 ? cy : cy - 24, cx + 2, sy > 0 ? cy + 24 : cy, PAL_GOLD);
    }
}

/* the simulator's text log: text on the bottom screen is at y + 1000 */
static void (*main_hook)(int, int, const char *);
static void sub_hook(int x, int y, const char *s) { if (main_hook) main_hook(x, y + 1000, s); }

/* the title scene, drawn on the canvas (put back after) and stretched to
 * fill the bottom screen */
static void title(uint32_t *t)
{
    memcpy(saved, canvas, sizeof(canvas));
    main_hook = t_text_hook;
    t_text_hook = NULL;
    title_draw(1, ui_ms());
    t_text_hook = main_hook;
#ifdef IC_3DS
    ui_scale(canvas, t, SUB_W, 0, 0, SUB_W, SUB_H);
#else
    for (int y = 0; y < H && PAD_Y + y < SUB_H; y++) memcpy(t + (PAD_Y + y) * SUB_W, canvas + y * W, W * 4);
#endif
    memcpy(canvas, saved, sizeof(canvas));
    memset(saved, 0, sizeof(saved));
}

/* the keyboard, drawn straight onto the bottom screen, only when it changed
 * (the simulator logs its text every frame, for the tests) */
extern unsigned title_shown;
static int keyboard(uint32_t *t)
{
#ifdef IC_3DS
    static uint32_t kbd_drawn = ~0u;
    uint32_t look = kbd_look();
    main_hook = t_text_hook;
    if (look != kbd_drawn || showing != 4 || main_hook) {
        t_text_hook = main_hook && (look >> 30 & 1) ? sub_hook : NULL;    /* logged while typing */
        kbd_render_sub(t);
        t_text_hook = main_hook;
        kbd_drawn = look;
        return 1;
    }
    return 0;
#else
    (void)t;
    return 0;
#endif
}

/* called once a frame, after the canvas is drawn; 1 if it changed */
int sub_draw(void)
{
    uint32_t *t = plat_sub_begin();
    uint64_t ms = ui_ms();
    if (!t) return 0;
    if (cam_sub_frame && cam_sub_count != seen_cam) {     /* scanning: the viewfinder */
        seen_cam = cam_sub_count;
        camera(t, cam_sub_frame);
        plat_sub_end();
        showing = 3;
        last_ms = ms;
        return 1;
    }
    if (showing == 3 && cam_sub_frame) return 0;
    if (t_qr_count != seen_qr) {                   /* a QR on the canvas this frame */
        seen_qr = t_qr_count;
        big_qr(t);
        plat_sub_end();
        showing = 2;
        last_ms = ms;
        return 1;
    }
    if (showing == 2 && ms - last_ms < 150) return 0;    /* between QR frames */
    /* past the title: the keyboard, always (dimmed while not typing) */
    if (title_shown != title_frame) {
        title_frame = title_shown;
        on_title = 1;
    } else on_title = 0;
    if (!on_title) {
        int drew = keyboard(t);
        if (drew) plat_sub_end();
        showing = 4;
        return drew;
    }
    if (showing == 1 && ms - last_ms < 100) return 0;    /* the title: 10 fps */
    title(t);
    plat_sub_end();
    showing = 1;
    last_ms = ms;
    return 1;
}

/* forget what was on the second screen */
void sub_wipe(void)
{
    uint32_t *t = plat_sub_begin();
    if (t) { memset(t, 0, SUB_W * SUB_H * 4); plat_sub_end(); }
    memset(t_qr_last, 0, sizeof(t_qr_last));
    showing = 0;
}
