/* Insert Coin - Switch Edition: ui/theme.py in C. See theme.h. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "theme.h"
#include "../third_party/qrcodegen/qrcodegen.h"

uint32_t canvas[W * H];
/* where drawing goes: the canvas, or (t_target) another W-wide buffer */
static uint32_t *tgt = canvas;
static int tgt_h = H;
void t_target(uint32_t *buf, int h)
{
    tgt = buf ? buf : canvas;
    tgt_h = buf ? h : H;
}
#ifdef IC_3DS
int8_t canvas_z[W * H];
int t_z;
void t_depth(int z) { t_z = z; }
#else
void t_depth(int z) { (void)z; }
#endif
uint32_t pal_win_top = PAL_WIN_TOP, pal_win_bot = PAL_WIN_BOT;

static inline uint8_t R(uint32_t c) { return c & 0xFF; }
static inline uint8_t G(uint32_t c) { return (c >> 8) & 0xFF; }
static inline uint8_t B(uint32_t c) { return (c >> 16) & 0xFF; }
static inline uint32_t RGB(int r, int g, int b)
{
    return 0xFF000000u | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}

void t_canvas(void)
{
    for (int i = 0; i < W * H; i++) { canvas[i] = PAL_INK; ZSET(i); }
}

void t_point(int x, int y, uint32_t c)
{
    if ((unsigned)x < W && (unsigned)y < (unsigned)tgt_h) {
        tgt[y * W + x] = c;
        if (tgt == canvas) ZSET(y * W + x);
    }
}

void t_rect(int x0, int y0, int x1, int y1, uint32_t c)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= W) x1 = W - 1;
    if (y1 >= tgt_h) y1 = tgt_h - 1;
    if (x0 > x1) return;
    for (int y = y0; y <= y1; y++) {
        uint32_t *p = tgt + y * W + x0, *e = tgt + y * W + x1;
        while (p <= e) *p++ = c;
#ifdef IC_3DS
        if (tgt == canvas) memset(canvas_z + y * W + x0, (int8_t)t_z, (size_t)(x1 - x0 + 1));
#endif
    }
}

void t_line_h(int x0, int x1, int y, uint32_t c) { t_rect(x0, y, x1, y, c); }

void t_rounded(int x0, int y0, int x1, int y1, uint32_t c, int r)
{
    if (r <= 0) { t_rect(x0, y0, x1, y1, c); return; }
    t_rect(x0 + r, y0, x1 - r, y1, c);
    t_rect(x0, y0 + r, x1, y1 - r, c);
    if (r >= 2) t_rect(x0 + 1, y0 + 1, x1 - 1, y1 - 1, c);
}

void t_set_box_color(int r, int g, int b, int use_default)
{
    double luma;
    if (use_default) { pal_win_top = PAL_WIN_TOP; pal_win_bot = PAL_WIN_BOT; return; }
    luma = 0.299 * r + 0.587 * g + 0.114 * b;
    if (luma > 150) { double k = 150 / luma; r = (int)(r * k); g = (int)(g * k); b = (int)(b * k); }
    pal_win_top = RGB(r, g, b);
    pal_win_bot = RGB((int)(r * 0.32) + 4, (int)(g * 0.32) + 4, (int)(b * 0.42) + 8);
}

/* ---------------------------------------------------------------- text */

static uint32_t utf8_next(const char **ps)
{
    const unsigned char *s = (const unsigned char *)*ps;
    uint32_t c = s[0];
    int n = 1;
    if (c >= 0xF0 && s[1] && s[2] && s[3]) { c = ((c & 7) << 18) | ((s[1] & 63) << 12) | ((s[2] & 63) << 6) | (s[3] & 63); n = 4; }
    else if (c >= 0xE0 && s[1] && s[2]) { c = ((c & 15) << 12) | ((s[1] & 63) << 6) | (s[2] & 63); n = 3; }
    else if (c >= 0xC0 && s[1]) { c = ((c & 31) << 6) | (s[1] & 63); n = 2; }
    *ps += n;
    return c;
}

static const ic_glyph *glyph(const ic_font *f, uint32_t cp)
{
    if (cp >= 32 && cp < 127) return &f->g[cp - 32];
    for (int i = 0; i < IC_NEXTRA; i++) if (IC_EXTRA_CP[i] == cp) return &f->g[95 + i];
    return &f->g['?' - 32];
}

int t_width(const ic_font *f, const char *s)
{
    int w = 0;
    while (*s) w += glyph(f, utf8_next(&s))->adv;
    return w;
}

static void draw_str(int x, int y, const char *s, const ic_font *f, uint32_t c)
{
    while (*s) {
        const ic_glyph *g = glyph(f, utf8_next(&s));
        const uint8_t *b = f->bits + g->off;
        for (int j = 0; j < g->h; j++)
            for (int i = 0; i < g->w; i++)
                if (b[j * g->w + i]) t_point(x + g->dx + i, y + g->dy + j, c);
        x += g->adv;
    }
}

void (*t_text_hook)(int x, int y, const char *s);

int t_text(int x, int y, const char *s, const ic_font *f, uint32_t c, int shadow, int align)
{
    int w = t_width(f, s);
    if (align == ALIGN_CENTER) x -= w / 2;
    else if (align == ALIGN_RIGHT) x -= w;
    if (t_text_hook) t_text_hook(x, y, s);
    if (shadow) draw_str(x + 1, y + 1, s, f, PAL_SHADOW);
    draw_str(x, y, s, f, c);
    return x + w;
}

/* ---------------------------------------------------------------- images */

void t_image(const ic_image *im, int x, int y, int scale)
{
    for (int j = 0; j < im->h; j++)
        for (int i = 0; i < im->w; i++) {
            uint8_t v = im->px[j * im->w + i];
            if (!v) continue;
            if (scale == 1) t_point(x + i, y + j, im->pal[v]);
            else t_rect(x + i * scale, y + j * scale, x + i * scale + scale - 1, y + j * scale + scale - 1, im->pal[v]);
        }
}

void t_mask(const ic_image *im, int x, int y, uint32_t c)
{
    for (int j = 0; j < im->h; j++)
        for (int i = 0; i < im->w; i++)
            if (im->px[j * im->w + i]) t_point(x + i, y + j, c);
}

void t_sky(const ic_image *sky, int top)
{
    /* the picture, decoded once (the last few skies kept) and copied */
    static struct { const ic_image *img; uint32_t px[W * H]; } cache[3];
    static int next;
    int k;
    for (k = 0; k < 3 && cache[k].img != sky; k++) {}
    if (k == 3) {
        k = next;
        next = (next + 1) % 3;
        for (int i = 0; i < W * H; i++) cache[k].px[i] = sky->pal[sky->px[i]];
        cache[k].img = sky;
    }
    if (top < 0) top = 0;
    memcpy(canvas + top * W, cache[k].px + top * W, (size_t)(H - top) * W * 4);
#ifdef IC_3DS
    for (int y = top; y < H; y++)                  /* far at the top, nearer at the ground */
        memset(canvas_z + y * W, (int8_t)(Z_FAR + (y * 3 + H / 2) / H), W);
#endif
}

/* ---------------------------------------------------------------- windows */

static void edges(int border, uint32_t *a, uint32_t *b)
{
    switch (border) {
    case B_GOLD:   *a = PAL_GOLD;   *b = PAL_GOLD_DK; break;
    case B_RED:    *a = PAL_RED;    *b = PAL_RED_DK; break;
    case B_CYAN:   *a = PAL_CYAN;   *b = PAL_CYAN_DK; break;
    case B_ORANGE: *a = PAL_ORANGE; *b = PAL_ORANGE_DK; break;
    default:       *a = PAL_LIGHT;  *b = PAL_GREY; break;
    }
}

void t_window_fill(int x0, int y0, int x1, int y1, const char *title, int border,
                   uint32_t top, uint32_t bot)
{
    uint32_t e0, e1;
    int iy0 = y0 + 3, iy1 = y1 - 3, rows = iy1 - iy0 > 1 ? iy1 - iy0 : 1;
    edges(border, &e0, &e1);
    t_rounded(x0, y0, x1, y1, PAL_INK, 3);
    t_rounded(x0 + 1, y0 + 1, x1 - 1, y1 - 1, e0, 2);
    t_rounded(x0 + 2, y0 + 2, x1 - 2, y1 - 2, e1, 1);
    for (int y = iy0; y <= iy1; y++) {
        /* Python's round() rounds halves to even, like nearbyint */
        double t = nearbyint((double)(y - iy0) / rows * 7) / 7;
        uint32_t c = RGB((int)(R(top) + (R(bot) - R(top)) * t), (int)(G(top) + (G(bot) - G(top)) * t),
                         (int)(B(top) + (B(bot) - B(top)) * t));
        t_line_h(x0 + 3, x1 - 3, y, c);
    }
    if (title) {
        int tw = t_width(&FONT_BODY, title) + 8, tx = x0 + 8;
        t_rounded(tx, y0 - 5, tx + tw, y0 + 6, PAL_INK, 2);
        t_rect(tx + 1, y0 - 4, tx + tw - 1, y0 + 5, e1);
        t_text(tx + 4, y0 - 3, title, &FONT_BODY, PAL_WHITE, 1, ALIGN_LEFT);
    }
}

void t_window(int x0, int y0, int x1, int y1, const char *title, int border)
{
    t_window_fill(x0, y0, x1, y1, title, border, pal_win_top, pal_win_bot);
}

void t_cursor(int x, int y, int frame) { t_image(&SPR_CURSOR, x + (frame % 2), y, 1); }

void t_menu(int x0, int y0, int x1, int y1, const char *const *items, int n, int sel,
            int cols, const char *title, int frame, int border, int row_h)
{
    int col_w = (x1 - x0 - 16) / cols;
    t_window(x0, y0, x1, y1, title, border);
    for (int i = 0; i < n; i++) {
        int cx = x0 + 18 + (i % cols) * col_w, cy = y0 + 10 + (i / cols) * row_h;
        t_text(cx, cy, items[i], &FONT_BODY, i == sel ? PAL_WHITE : PAL_GREY, 1, ALIGN_LEFT);
        if (i == sel) t_cursor(cx - 11, cy, frame);
    }
}

void t_bar(int x0, int y0, int x1, int y1, double frac, uint32_t fill, uint32_t dark, int segments)
{
    int fx;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    t_rect(x0, y0, x1, y1, PAL_INK);
    t_rect(x0 + 1, y0 + 1, x1 - 1, y1 - 1, PAL_BAR_BG);
    fx = x0 + 1 + (int)((x1 - x0 - 2) * frac);
    if (fx > x0 + 1) {
        t_rect(x0 + 1, y0 + 1, fx - 1, y1 - 1, fill);
        t_line_h(x0 + 1, fx - 1, y1 - 1, dark);
        t_line_h(x0 + 1, fx - 1, y0 + 1, PAL_WHITE);
        if (segments)
            for (int sx = x0 + 6; sx < fx - 1; sx += 6) t_rect(sx, y0 + 2, sx, y1 - 2, dark);
    }
}

static const int8_t BOLT[][2] = {
    {9, 0}, {10, 0}, {8, 1}, {9, 1}, {7, 2}, {8, 2}, {9, 2}, {10, 2}, {11, 2},
    {8, 3}, {9, 3}, {7, 4}, {8, 4}, {6, 5}, {7, 5}, {6, 6}
};
#define NBOLT (int)(sizeof(BOLT) / sizeof(BOLT[0]))

static int in_bolt(int x, int y)
{
    for (int i = 0; i < NBOLT; i++) if (BOLT[i][0] == x && BOLT[i][1] == y) return 1;
    return 0;
}

void t_battery(int x, int y, double frac, int charging)
{
    uint32_t c = frac > 0.3 || charging ? PAL_GREEN : PAL_RED;
    t_rect(x, y, x + 15, y + 6, PAL_INK);
    t_rect(x + 1, y + 1, x + 14, y + 5, PAL_LIGHT);
    t_rect(x + 2, y + 2, x + 13, y + 4, PAL_INK);
    t_rect(x + 16, y + 2, x + 17, y + 4, PAL_LIGHT);
    for (int s = 0; s < 4; s++)
        if (frac > s / 4.0 + 0.05) t_rect(x + 2 + s * 3, y + 2, x + 3 + s * 3, y + 4, c);
    if (charging) {
        static const int8_t O[4][2] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1} };
        for (int i = 0; i < NBOLT; i++)
            for (int k = 0; k < 4; k++) {
                int bx = BOLT[i][0] + O[k][0], by = BOLT[i][1] + O[k][1];
                if (!in_bolt(bx, by)) t_point(x + bx, y + by, PAL_INK);
            }
        for (int i = 0; i < NBOLT; i++) t_point(x + BOLT[i][0], y + BOLT[i][1], PAL_GOLD);
    }
}

/* typing: NULL in menus, else the badge text ("abc", "ABC", "#+=") */
void t_status_bar(int mode, double battery, int charging, int online, int own_server,
                  const char *typing, int temp)
{
    static const char *const NAME[4] = { "VAULT", "ONLINE", "WATCH", "SIGNER" };
    static const uint32_t FILL[4] = { PAL_PURPLE, PAL_CYAN, PAL_GREEN, PAL_GOLD };
    static const uint32_t TXT[4] = { PAL_WHITE, PAL_INK, PAL_INK, PAL_INK };
    int bw, x0, ix;
    t_rect(0, 0, W - 1, 11, PAL_INK);
    if (typing) {
        int x = 140;
        t_rounded(x, 1, x + 30, 10, PAL_GOLD, 2);
        t_text(x + 4, 2, typing, &FONT_BODY, PAL_INK, 0, ALIGN_LEFT);
    }
    t_line_h(0, W - 1, 11, PAL_DIM);
    bw = t_width(&FONT_BODY, NAME[mode]) + 8;
    x0 = STAMP_W + 2;
    t_rounded(x0, 1, x0 + bw, 10, FILL[mode], 2);
    t_text(x0 + 4, 2, NAME[mode], &FONT_BODY, TXT[mode], 0, ALIGN_LEFT);
    ix = x0 + 6 + bw;
    if (mode == MODE_SIGNER) t_image(&SPR_SHIELD_SIGNER, ix, 2, 1);
    else if (mode == MODE_VAULT) t_image(&SPR_LOCK_VAULT, ix, 2, 1);
    else {
        t_mask(&MASK_WIFI, ix, 2, online ? (own_server ? PAL_GREEN : PAL_CYAN) : PAL_DIM);
        if (!online) {          /* d.line((ix, 9, ix + 7, 2)): a 45-degree line */
            for (int k = 0; k <= 7; k++) t_point(ix + k, 9 - k, PAL_RED);
        }
    }
    if (temp) {
        int tx = ix + 12;
        t_rounded(tx, 1, tx + t_width(&FONT_BODY, "TEMP") + 7, 10, PAL_ORANGE, 2);
        t_text(tx + 4, 2, "TEMP", &FONT_BODY, PAL_INK, 0, ALIGN_LEFT);
    }
    t_battery(W - 21, 2, battery, charging);
}

void t_stamp(int secure)
{
    if (secure) {
        t_rect(0, 0, STAMP_W - 1, STAMP_H - 1, PAL_GOLD);
        t_image(&SPR_SHIELD_STAMP, 3, 2, 1);
    } else {
        t_rect(0, 0, STAMP_W - 1, STAMP_H - 1, PAL_INK);
    }
}

void t_dialog(const char *const *lines, int n, int frame, int more)
{
    int x0 = 4, y0 = H - 40, x1 = W - 5, y1 = H - 4;
    t_window(x0, y0, x1, y1, NULL, B_LIGHT);
    for (int i = 0; i < n; i++) t_text(x0 + 10, y0 + 9 + i * 12, lines[i], &FONT_BODY, PAL_WHITE, 1, ALIGN_LEFT);
    if (more && frame % 2 == 0) t_image(&SPR_DOWN_ARROW, x1 - 14, y1 - 10, 1);
}

void t_text_field(int x0, int y0, int x1, int y1, const char *value, int pos, int frame,
                  int masked, int peek)
{
    char shown[256], vis[64];
    int len = (int)strlen(value), cols = (x1 - x0 - 10) / 8, start, tx, ty, n;
    if (len > 255) len = 255;
    memcpy(shown, value, (size_t)len);
    shown[len] = 0;
    if (masked) {
        memset(shown, '*', (size_t)len);
        if (peek && len && pos == len) shown[len - 1] = value[len - 1];
    }
    t_rect(x0, y0, x1, y1, PAL_INK);
    t_rect(x0 + 1, y0 + 1, x1 - 1, y1 - 1, PAL_DIM);
    t_rect(x0 + 2, y0 + 2, x1 - 1, y1 - 1, PAL_BAR_BG);
    start = pos - cols + 1 > 0 ? pos - cols + 1 : 0;
    n = len - start < cols ? len - start : cols;
    if (n < 0) n = 0;
    if (n > 63) n = 63;
    memcpy(vis, shown + start, (size_t)n);
    vis[n] = 0;
    tx = x0 + 5;
    ty = y0 + (y1 - y0 - 7) / 2;
    t_text(tx, ty, vis, &FONT_BODY, PAL_WHITE, 0, ALIGN_LEFT);
    if (frame % 2 == 0) {
        int cx = tx + (pos - start) * 8;
        t_rect(cx, ty - 1, cx + 7, ty + 8, PAL_GOLD);
        if (pos < len) { char ch[2] = { shown[pos], 0 }; t_text(cx, ty, ch, &FONT_BODY, PAL_INK, 0, ALIGN_LEFT); }
    }
    if (start > 0) t_rect(x0 + 2, y0 + 2, x0 + 3, y1 - 1, PAL_GOLD_DK);
    memset(shown, 0, sizeof(shown));
    memset(vis, 0, sizeof(vis));
}

void t_list_view(int x0, int y0, int x1, int y1, const t_row *rows, int n, int sel,
                 int frame, const char *title, int row_h, const char *empty)
{
    int top_pad = title ? 12 : 8, visible = (y1 - y0 - top_pad - 6) / row_h, first;
    if (visible < 1) visible = 1;
    t_window(x0, y0, x1, y1, title, B_LIGHT);
    if (!n) {
        t_text((x0 + x1) / 2, y0 + top_pad + 8, empty ? empty : "Nothing here yet", &FONT_BODY, PAL_GREY, 1, ALIGN_CENTER);
        return;
    }
    first = sel - visible + 1 > 0 ? sel - visible + 1 : 0;
    if (first > (n - visible > 0 ? n - visible : 0)) first = n - visible > 0 ? n - visible : 0;
    if (first > sel) first = sel;
    for (int i = first; i < n && i < first + visible; i++) {
        int y = y0 + top_pad + (i - first) * row_h, s = i == sel;
        if (s) {
            t_rect(x0 + 4, y - 3, x1 - 8, y + 9, pal_win_bot);
            t_cursor(x0 + 6, y, frame);
        }
        t_text(x0 + 18, y, rows[i].left, &FONT_BODY, s ? PAL_WHITE : PAL_LIGHT, 1, ALIGN_LEFT);
        if (rows[i].right && rows[i].right[0])
            t_text(x1 - 14, y, rows[i].right, &FONT_BODY, rows[i].color ? rows[i].color : PAL_GREY, 1, ALIGN_RIGHT);
    }
    if (n > visible) {
        int tx0 = x1 - 6, ty0 = y0 + 6, tx1 = x1 - 5, ty1 = y1 - 6, span = ty1 - ty0;
        int h = span * visible / n, top;
        if (h < 6) h = 6;
        top = ty0 + (span - h) * first / (n - visible > 1 ? n - visible : 1);
        t_rect(tx0, ty0, tx1, ty1, PAL_INK);
        t_rect(tx0, top, tx1, top + h, PAL_GOLD);
    }
}

void t_hearts(int x, int y, int total, int left)
{
    for (int i = 0; i < total; i++) t_image(i < left ? &SPR_HEART : &SPR_HEART_OFF, x + i * 9, y, 1);
}

void t_gems(int x, int y, int total, int filled, int scale, int gap, int only)
{
    int step = 8 * scale + gap;
    for (int i = 0; i < total; i++) {
        int lit = only >= 0 ? i == only : i < filled;
        t_image(lit ? &SPR_GEM : &SPR_GEM_OFF, x + i * step, y, scale);
    }
}

int t_qr_modules(const char *data)
{
    static uint8_t qr[qrcodegen_BUFFER_LEN_MAX], tmp[qrcodegen_BUFFER_LEN_MAX];
    if (!qrcodegen_encodeText(data, tmp, qr, qrcodegen_Ecc_LOW, qrcodegen_VERSION_MIN,
                              qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true))
        return 0;
    return qrcodegen_getSize(qr);
}

uint8_t t_qr_last[qrcodegen_BUFFER_LEN_MAX];
unsigned t_qr_count;

int t_qr(const char *data, int x0, int y0, int module, int border)
{
    static uint8_t qr[qrcodegen_BUFFER_LEN_MAX], tmp[qrcodegen_BUFFER_LEN_MAX];
    int n, size;
    if (!qrcodegen_encodeText(data, tmp, qr, qrcodegen_Ecc_LOW, qrcodegen_VERSION_MIN,
                              qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true))
        return 0;
    n = qrcodegen_getSize(qr);
    memcpy(t_qr_last, qr, sizeof(t_qr_last));    /* the top screen shows it big (3DS) */
    t_qr_count++;
    size = (n + border * 2) * module;
    t_rect(x0, y0, x0 + size - 1, y0 + size - 1, PAL_WHITE);
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++)
            if (qrcodegen_getModule(qr, i, j)) {
                int px = x0 + (i + border) * module, py = y0 + (j + border) * module;
                t_rect(px, py, px + module - 1, py + module - 1, PAL_INK);
            }
    memset(tmp, 0, sizeof(tmp));
    return size;
}

/* ---------------------------------------------------------------- numbers */

void fmt_btc(int64_t sats, char *out)
{
    int neg = sats < 0;
    uint64_t a = neg ? (uint64_t)(-sats) : (uint64_t)sats;
    sprintf(out, "%s%llu.%08llu", neg ? "-" : "", (unsigned long long)(a / 100000000u),
            (unsigned long long)(a % 100000000u));
}

void fmt_sats(int64_t sats, int sign, char *out)
{
    char d[32];
    uint64_t a = sats < 0 ? (uint64_t)(-sats) : (uint64_t)sats;
    int n = sprintf(d, "%llu", (unsigned long long)a), k = 0;
    if (sign) out[k++] = sats >= 0 ? '+' : '-';
    else if (sats < 0) out[k++] = '-';
    for (int i = 0; i < n; i++) {
        out[k++] = d[i];
        if ((n - 1 - i) % 3 == 0 && i != n - 1) out[k++] = ',';
    }
    out[k] = 0;
}
