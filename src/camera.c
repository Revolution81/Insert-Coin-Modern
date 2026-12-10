/* Insert Coin - the camera: QR scanning and camera noise (ui/camera.py,
 * ui/qrscreens.py ScanScreen, in C).
 *
 * The scan screen asks the platform for frames, decodes QR codes in them
 * with quirc and feeds what they say to a collector (scan.c) until a whole
 * payload is in: one QR, or every part of an animated BBQr or UR. The
 * bottom screen is the Cardputer's: a small posterized, blue-tinted
 * viewfinder (it reads as a game camera and hides detail), the hint and
 * the progress. On a 3DS the bottom screen shows the live picture big, to aim.
 *
 * quirc only ever sees pixels, and the collector only text: a hostile QR
 * can't do more than show an error and keep the camera scanning. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "camera.h"
#include "theme.h"
#include "ui.h"
#include "widgets.h"
#include "../third_party/quirc/quirc.h"

#define PV_W 132
#define PV_H 99

/* the newest camera frame, for the bottom screen (sub.c) */
const uint8_t *cam_sub_frame;
unsigned cam_sub_count;

typedef struct {
    screen s;
    char title[32], hint[64], tab[24];
    unsigned accept;                 /* 1 << scan_kind; 0 = anything */
    scan_done_fn done;
    void (*tab_fn)(void *arg);
    void *arg;
    collector col;
    struct quirc *q;
    uint8_t *gray;
    uint8_t preview[PV_W * PV_H];
    int have_preview, open, finished, frames;
    char error[96];
} scan_s;

static void zero(void *p, size_t n) { volatile uint8_t *v = p; while (n--) *v++ = 0; }

/* utf-8 text only, as Python's bytes.decode("utf-8") would accept */
static int utf8_ok(const uint8_t *p, int n)
{
    for (int i = 0; i < n;) {
        uint8_t c = p[i];
        int k;
        if (c < 0x80) k = 0;
        else if (c >= 0xC2 && c <= 0xDF) k = 1;
        else if ((c & 0xF0) == 0xE0) k = 2;
        else if (c >= 0xF0 && c <= 0xF4) k = 3;
        else return 0;
        if (i + k > n - 1) return 0;
        for (int j = 1; j <= k; j++) if ((p[i + j] & 0xC0) != 0x80) return 0;
        i += k + 1;
    }
    return 1;
}

/* wrap(text, cols) from ui/widgets.py: by characters */
static int wrap_cols(const char *text, int cols, char out[][64], int maxl)
{
    int n = 0;
    char cur[64] = "";
    const char *p = text;
    while (*p) {
        char word[64];
        int wl = 0;
        while (*p == ' ') p++;
        if (!*p) break;
        while (*p && *p != ' ' && wl < 63) word[wl++] = *p++;
        while (*p && *p != ' ') p++;
        word[wl] = 0;
        if (cur[0] && (int)strlen(cur) + 1 + wl > cols) {
            if (n < maxl) snprintf(out[n], 64, "%s", cur);
            n++;
            snprintf(cur, sizeof(cur), "%s", word);
        } else if (cur[0]) {
            size_t l = strlen(cur);
            snprintf(cur + l, sizeof(cur) - l, " %s", word);
        } else snprintf(cur, sizeof(cur), "%s", word);
    }
    if (cur[0]) { if (n < maxl) snprintf(out[n], 64, "%s", cur); n++; }
    return n < maxl ? n : maxl;
}

static void cam_off(scan_s *c)
{
    if (c->open) plat_cam_close();
    c->open = 0;
    cam_sub_frame = NULL;
}

static void cam_on(scan_s *c)
{
    if (c->open || c->finished) return;
    if (!plat_cam_open()) {
        snprintf(c->error, sizeof(c->error), "camera not available");
        return;
    }
    c->open = 1;
}

/* the 132x99 preview: the middle 4:3 of the frame, autocontrast, as the
 * Cardputer's Scanner.step (it resizes a 640x480 frame) */
static void make_preview(scan_s *c)
{
    int cw = CAM_H * 4 / 3, x0 = (CAM_W - cw) / 2, lo = 255, hi = 0;
    for (int y = 0; y < PV_H; y++)
        for (int x = 0; x < PV_W; x++) {
            int sx = x0 + (x * cw + cw / 2) / PV_W, sy = (y * CAM_H + CAM_H / 2) / PV_H;
            uint8_t v = c->gray[sy * CAM_W + sx];
            c->preview[y * PV_W + x] = v;
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
    if (hi > lo)
        for (int i = 0; i < PV_W * PV_H; i++) c->preview[i] = (uint8_t)((c->preview[i] - lo) * 255 / (hi - lo));
    c->have_preview = 1;
}

static void decode_frame(scan_s *c)
{
    int w, h, n;
    uint8_t *img;
    if (!c->q) {
        c->q = quirc_new();
        if (!c->q || quirc_resize(c->q, CAM_W, CAM_H) < 0) { snprintf(c->error, sizeof(c->error), "out of memory"); return; }
    }
    img = quirc_begin(c->q, &w, &h);
    memcpy(img, c->gray, (size_t)CAM_W * CAM_H);
    quirc_end(c->q);
    n = quirc_count(c->q);
    for (int i = 0; i < n && !c->col.done; i++) {
        static struct quirc_code code;
        static struct quirc_data data;
        quirc_extract(c->q, i, &code);
        if (quirc_decode(&code, &data) != QUIRC_SUCCESS) {
            quirc_flip(&code);                          /* seen in a mirror */
            if (quirc_decode(&code, &data) != QUIRC_SUCCESS) continue;
        }
        if (data.payload_len > 0 && data.payload_len < (int)sizeof(data.payload) && utf8_ok(data.payload, data.payload_len)) {
            data.payload[data.payload_len] = 0;
            collector_add(&c->col, (const char *)data.payload);
        }
        zero(&data, sizeof(data));
        zero(&code, sizeof(code));
    }
}

static void finish(scan_s *c)
{
    scanned res = c->col.res;
    scan_done_fn fn = c->done;
    void *arg = c->arg;
    if (c->accept && !(c->accept & (1u << res.kind))) {
        char want[64] = "";
        for (int k = 1; k <= SC_TELEPORT; k++)
            if (c->accept & (1u << k)) {
                size_t l = strlen(want);
                snprintf(want + l, sizeof(want) - l, "%s%s", l ? " or " : "", scan_kind_name((scan_kind)k));
            }
        snprintf(c->error, sizeof(c->error), "That's a %s, not a %s", scan_kind_name(res.kind), want);
        collector_free(&c->col);
        collector_init(&c->col);
        return;
    }
    memset(&c->col.res, 0, sizeof(c->col.res));         /* it's ours now */
    c->col.res.sats = -1;
    c->finished = 1;
    cam_off(c);
    ui_pop();                                            /* frees c */
    fn(&res, arg);
    scanned_free(&res);
}

/* the camera's work for one frame (called from render: once a frame) */
static void poll(scan_s *c)
{
    int r;
    if (!c->open || c->finished) return;
    r = plat_cam_frame(c->gray);
    if (r < 0) { snprintf(c->error, sizeof(c->error), "camera stopped"); cam_off(c); return; }
    if (r == 0) return;
    c->frames++;
    cam_sub_frame = c->gray;
    cam_sub_count++;
    make_preview(c);
    decode_frame(c);
    if (c->col.error[0]) {
        snprintf(c->error, sizeof(c->error), "%.60s", c->col.error);
        c->col.error[0] = 0;
    }
}

static void render(screen *s, int frame)
{
    scan_s *c = (scan_s *)s;
    int vx = 11, vy = 30, vw = PV_W, vh = PV_H, x = 166, got, total;
    char lines[4][64];
    poll(c);
    if (c->col.done && !c->finished) {
        finish(c);                                       /* may free c */
        if (ui_top() != s) { ui_draw_now(); return; }
    }
    screen_bg(s, 0);
    t_window(4, 18, 150, H - 6, c->title, B_LIGHT);
    t_rect(vx - 1, vy - 1, vx + vw, vy + vh, PAL_INK);
    if (c->have_preview && c->open) {
        static const uint32_t TINT[4] = { 0xFF280C0Au, 0xFF6F5149u, 0xFFB79688u, 0xFFFFDCC8u };
        for (int y = 0; y < vh; y++)
            for (int xx = 0; xx < vw; xx++)
                canvas[(vy + y) * W + vx + xx] = TINT[c->preview[y * PV_W + xx] / 64];
    }
    {
        static const int BR[4][4] = { { 8, 8, 1, 1 }, { -9, 8, -1, 1 }, { 8, -9, 1, -1 }, { -9, -9, -1, -1 } };
        for (int i = 0; i < 4; i++) {
            int cx = (BR[i][0] < 0 ? vx + vw : vx) + BR[i][0], cy = (BR[i][1] < 0 ? vy + vh : vy) + BR[i][1];
            int sx = BR[i][2], sy = BR[i][3];
            int ax = sx > 0 ? cx : cx - 12, bx = sx > 0 ? cx + 12 : cx;
            int ay = sy > 0 ? cy : cy - 12, by = sy > 0 ? cy + 12 : cy;
            t_rect(ax, cy, bx, cy + 1, PAL_GOLD);
            t_rect(cx, ay, cx + 1, by, PAL_GOLD);
        }
    }
    if (frame % 2 == 0 && c->have_preview && c->open) t_line_h(vx + 4, vx + vw - 5, vy + vh / 2, PAL_RED);
    t_window(156, 18, W - 5, H - 6, NULL, B_LIGHT);
    if (c->error[0]) {
        int n = wrap_cols(c->error, 18, lines, 4);
        for (int i = 0; i < n; i++) t_text(x, 32 + i * 11, lines[i], &FONT_TINY, PAL_RED, 1, ALIGN_LEFT);
    } else {
        int n = wrap_cols(c->hint, 16, lines, 3);
        for (int i = 0; i < n; i++) t_text(x, 32 + i * 12, lines[i], &FONT_BODY, PAL_LIGHT, 1, ALIGN_LEFT);
    }
    collector_progress(&c->col, &got, &total);
    if (total > 1) {
        char p[24];
        snprintf(p, sizeof(p), "PART %d/%d", got, total);
        t_text(x, 86, p, &FONT_BODY, PAL_GOLD, 1, ALIGN_LEFT);
        t_bar(x, 100, W - 16, 108, (double)got / total, PAL_GOLD, PAL_GOLD_DK, 1);
    } else if (c->open && !c->error[0]) {
        static const char *const DOTS[4] = { "SCANNING", "SCANNING.", "SCANNING..", "SCANNING..." };
        t_text(x, 86, DOTS[(ui_ms() * 3 / 1000) % 4], &FONT_BODY, PAL_CYAN, 1, ALIGN_LEFT);
    }
    if (c->tab_fn) {
        char t[40];
        snprintf(t, sizeof(t), "%s %s", BTN_ZR, c->tab);
        t_text(x, 128, t, &FONT_TINY, PAL_GOLD, 1, ALIGN_LEFT);
    }
    t_text(x, 140, "B CANCEL", &FONT_TINY, PAL_GREY, 1, ALIGN_LEFT);
}

static void handle(screen *s, const event *e)
{
    scan_s *c = (scan_s *)s;
    if (e->kind == EV_BACK || e->kind == EV_HOME) { ui_pop(); return; }
    if (c->tab_fn && (e->kind == EV_TAB || (e->kind == EV_NAV && e->value == NAV_PGDN))) {
        void (*fn)(void *) = c->tab_fn;
        void *arg = c->arg;
        ui_pop();                                         /* camera off */
        fn(arg);
    }
}

static void on_show(screen *s) { cam_on((scan_s *)s); }

static void destroy(screen *s)
{
    scan_s *c = (scan_s *)s;
    cam_off(c);
    if (c->q) quirc_destroy(c->q);
    collector_free(&c->col);
    if (c->gray) { zero(c->gray, (size_t)CAM_W * CAM_H); free(c->gray); }
    zero(c, sizeof(*c));
    free(c);
}

screen *scan_screen(const char *title, const char *hint, unsigned accept, scan_done_fn done, void *arg,
                    const char *tab_label, void (*tab_fn)(void *arg))
{
    scan_s *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    snprintf(c->title, sizeof(c->title), "%s", title);
    snprintf(c->hint, sizeof(c->hint), "%s", hint ? hint : "POINT AT A QR CODE");
    if (tab_label) snprintf(c->tab, sizeof(c->tab), "%s", tab_label);
    c->accept = accept;
    c->done = done;
    c->tab_fn = tab_fn;
    c->arg = arg;
    collector_init(&c->col);
    c->gray = calloc(1, (size_t)CAM_W * CAM_H);
    c->s.title = c->title;
    c->s.mode = SCR_MENU;
    c->s.quiet = 1;
    c->s.render = render;
    c->s.handle = handle;
    c->s.on_show = on_show;
    c->s.destroy = destroy;
    return &c->s;
}

int camera_available(void)
{
#ifdef IC_3DS
    return 1;
#else
    return 0;
#endif
}
