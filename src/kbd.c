/* Insert Coin - Switch Edition: the on-screen keyboard. See kbd.h.
 *
 * The panel is drawn on the same 320x170 canvas as everything else, so its
 * keys are pixel art like the rest of the app: 29x13 canvas pixels, 116x52
 * on the Switch's screen. */
#include <string.h>
#include "plat.h"
#include "kbd.h"

#ifdef IC_3DS
/* the 3DS: the keyboard has the bottom screen to itself, always up while
 * typing; the canvas-sized panel is shown 1:1 there, keys 29x29 */
#define PANEL_H SUB_H                  /* the whole bottom screen, 320x240 */
#define ROW_Y(r) (top + 18 + (r) * 44)
#define KEY_H 42
#define KEY_FONT (&FONT_BIG)
#else
#define PANEL_H 86
#define ROW_Y(r) (top + 10 + (r) * 15)
#define KEY_H 13
#define KEY_FONT (&FONT_BODY)
#endif
#define UNIT 31
#define X0 5

static const char *const PAGES[3][4] = {
    { "1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm,.?" },
    { "1234567890", "QWERTYUIOP", "ASDFGHJKL\"", "ZXCVBNM;:!" },
    { "!@#$%^&*()", "-_=+[]{}\\|", "`~<>/;:'\",", ".?" },
};
/* bottom row: x and width in half units */
enum { BK_SHIFT, BK_SYM, BK_SPACE, BK_DEL, BK_OK, NBK };
static const int BK_X2[NBK] = { 0, 3, 6, 12, 15 };
static const int BK_W2[NBK] = { 3, 3, 6, 3, 5 };

static screen *cur;
static int page, caps, shown, slide, focus_r = 1, focus_c, focus_visible;

#ifdef IC_3DS
static int top_y(void) { return 0; }      /* the bottom screen's top */
#else
static int top_y(void) { return H - PANEL_H + slide; }
#endif
#ifdef IC_3DS
int kbd_top(void) { return H; }          /* never over the canvas */
#else
int kbd_top(void) { return shown || slide < PANEL_H ? top_y() : H; }
#endif

const char *kbd_badge(void) { return page == 2 ? "#+=" : (page == 1 ? "ABC" : "abc"); }

void kbd_attach(screen *s)
{
    cur = s;
    if (!s || s->mode != SCR_TEXT) return;
    page = caps = 0;
    shown = 1;
#ifdef IC_3DS
    slide = 0;
#else
    slide = PANEL_H;            /* slides up from below */
#endif
    focus_r = 1; focus_c = 0;
}

void kbd_wipe(void) { page = caps = 0; }

static int row_len(int r) { return r == 4 ? NBK : (int)strlen(PAGES[page][r]); }

static void key_box(int r, int c, int *x0, int *y0, int *x1, int *y1)
{
    int top = top_y();
    if (r < 4) { *x0 = X0 + c * UNIT; *x1 = *x0 + UNIT - 3; }
    else { *x0 = X0 + BK_X2[c] * UNIT / 2; *x1 = X0 + (BK_X2[c] + BK_W2[c]) * UNIT / 2 - 3; }
    *y0 = ROW_Y(r);
    *y1 = *y0 + KEY_H - 1;
}

static void draw_key(int x0, int y0, int x1, int y1, const char *label, const ic_font *f,
                     int focus, int special, int lit)
{
    uint32_t fill = lit ? PAL_GOLD_DK : (special ? pal_win_bot : pal_win_top);
    t_rounded(x0, y0, x1, y1, focus ? PAL_GOLD : PAL_INK, 2);
    t_rect(x0 + 1, y0 + 1, x1 - 1, y1 - 1, focus ? PAL_GOLD : PAL_GREY);
    t_rect(x0 + 2, y0 + 2, x1 - 2, y1 - 2, fill);
    t_text((x0 + x1 + 1) / 2, y0 + (y1 - y0 + 1 - f->cap) / 2, label, f, PAL_WHITE, 1, ALIGN_CENTER);
}

#ifndef IC_3DS
static const char *HIDE_TAB = "HIDE";
#endif

static void tab_box(const char *label, int right, int y, int *x0, int *x1)
{
    int w = t_width(&FONT_TINY, label) + 8;
    *x1 = right;
    *x0 = right - w;
    (void)y;
}

static void draw_panel(void);

#ifdef IC_3DS
void kbd_render(int frame) { (void)frame; }      /* it's on the bottom screen */

/* sub.c: the keyboard, drawn on the canvas (saved by the caller) for the
 * bottom screen; 0 when nothing is being typed */
/* what the keyboard looks like now: drawn again only when this changes */
uint32_t kbd_look(void)
{
    int typing = cur && cur->mode == SCR_TEXT;
    return (uint32_t)typing << 30 | (uint32_t)page << 24 | (uint32_t)caps << 20 | (uint32_t)focus_visible << 16 |
           (uint32_t)(typing ? focus_r : 0) << 8 | (uint32_t)(typing ? focus_c : 0);
}

/* the keyboard on the bottom screen: always there once past the title;
 * dimmed (and not listening) when nothing is being typed */
void kbd_render_sub(uint32_t *buf)
{
    int typing = cur && cur->mode == SCR_TEXT;
    int fv = focus_visible;
    if (!typing) focus_visible = 0;
    t_target(buf, SUB_H);
    draw_panel();
    t_target(NULL, 0);
    focus_visible = fv;
    if (!typing)
        for (int i = 0; i < SUB_W * SUB_H; i++) buf[i] = 0xFF000000u | ((buf[i] >> 1) & 0x7F7F7Fu);
}
#else
void kbd_render(int frame)
{
    int tx0, tx1;
    (void)tx0;
    (void)frame;
    if (!cur || cur->mode != SCR_TEXT) return;
    if (!shown) {
        if (slide < PANEL_H) slide += 17;
        if (slide >= PANEL_H) {
            /* hidden: a small tab in the corner brings it back */
            const char *l = "KEYBOARD";
            tab_box(l, W - 4, H - 10, &tx0, &tx1);
            t_rounded(tx0, H - 11, tx1, H - 1, PAL_DIM, 2);
            t_text(tx0 + 4, H - 8, l, &FONT_TINY, PAL_WHITE, 0, ALIGN_LEFT);
            slide = PANEL_H;
            return;
        }
    } else if (slide > 0) {
        slide -= 17;
        if (slide < 0) slide = 0;
    }
    draw_panel();
}
#endif

static void draw_panel(void)
{
    int top = top_y();
    t_rect(0, top, W - 1, top + PANEL_H - 1, PAL_INK);
    t_line_h(0, W - 1, top, PAL_DIM);
    /* header: what the buttons do (dim), then the two tabs */
#ifdef IC_3DS
    t_text(6, top + 6, "B DEL  Y SPACE  X SHIFT  L SYMBOLS  START OK", &FONT_TINY, PAL_DIM, 0, ALIGN_LEFT);
#else
    {
        int hx0, hx1;
        t_text(6, top + 3, "B DEL  Y SPACE  X SHIFT  " BTN_P " OK", &FONT_TINY, PAL_DIM, 0, ALIGN_LEFT);
        tab_box(HIDE_TAB, W - 4, top, &hx0, &hx1);
        t_rounded(hx0, top + 1, hx1, top + 8, PAL_DIM, 2);
        t_text(hx0 + 4, top + 3, HIDE_TAB, &FONT_TINY, PAL_WHITE, 0, ALIGN_LEFT);
    }
#endif
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < row_len(r); c++) {
            int x0, y0, x1, y1;
            char lab[2] = { PAGES[page][r][c], 0 };
            key_box(r, c, &x0, &y0, &x1, &y1);
            draw_key(x0, y0, x1, y1, lab, KEY_FONT, focus_visible && focus_r == r && focus_c == c, 0, 0);
        }
    {
        static const char *const BL[NBK] = { "ABC", "#+=", "SPACE", "DEL", "OK" };
        for (int c = 0; c < NBK; c++) {
            int x0, y0, x1, y1;
            const char *l = BL[c];
            if (c == BK_SHIFT && page != 0) l = "abc";
            if (c == BK_SYM && page == 2) l = "abc";
            key_box(4, c, &x0, &y0, &x1, &y1);
            draw_key(x0, y0, x1, y1, l, KEY_H > 20 ? &FONT_BODY : &FONT_TINY, focus_visible && focus_r == 4 && focus_c == c, 1,
                     (c == BK_SHIFT && caps) || c == BK_OK);
        }
    }
}

/* ---------------------------------------------------------------- input */

static int push(event *ev, int n, int max, ev_kind k, int v)
{
    if (n < max) { ev[n].kind = k; ev[n].value = v; n++; }
    return n;
}

static int type_char(event *ev, int n, int max, char ch)
{
    n = push(ev, n, max, EV_CHAR, (unsigned char)ch);
    if (page == 1 && !caps) page = 0;      /* shift is for one key */
    return n;
}

static int press_bottom(int c, event *ev, int n, int max)
{
    switch (c) {
    case BK_SHIFT:
        if (page == 1) { if (!caps) caps = 1; else { caps = 0; page = 0; } }
        else { page = 1; caps = 0; }
        break;
    case BK_SYM: page = page == 2 ? 0 : 2; caps = 0; break;
    case BK_SPACE: n = push(ev, n, max, EV_CHAR, ' '); break;
    case BK_DEL: n = push(ev, n, max, EV_BACKSPACE, 0); break;
    case BK_OK: n = push(ev, n, max, EV_SUBMIT, 0); break;
    }
    if (focus_r < 4 && focus_c >= row_len(focus_r)) focus_c = row_len(focus_r) - 1;
    return n;
}

static int hit(int x, int y, int x0, int y0, int x1, int y1) { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }

int kbd_events(const plat_input *in, event *ev, int max)
{
#ifdef IC_3DS
    /* touches on the bottom screen are the keyboard's; a tap on the canvas
     * (only the simulator can) goes to the screen */
    int n = 0, tx = in->tx, ty = in->ty, tap = in->tap && ty >= 0 && ty < (in->tsub ? SUB_H : H);
    uint32_t k = in->down & ~(uint32_t)K_MINUS;                 /* no hiding it */
    if (!cur) return 0;
    if (tap && !in->tsub) {
        if (n < max) { ev[n].kind = EV_TAP; ev[n].x = tx; ev[n].y = ty; n++; }
        tap = 0;
    }
#else
    int n = 0, tx = (in->tx - CV_LEFT) / CV_SCALE, ty = (in->ty - CV_TOP) / CV_SCALE, tap = in->tap && ty >= 0 && ty < H;
    uint32_t k = in->down;
    if (!cur) return 0;
#endif

    if (!shown) {
        int tx0, tx1;
        tab_box("KEYBOARD", W - 4, H - 10, &tx0, &tx1);
        if ((k & (K_MINUS | K_A)) || (tap && hit(tx, ty, tx0, H - 11, tx1, H - 1))) { shown = 1; return 0; }
        if (tap && n < max) { ev[n].kind = EV_TAP; ev[n].x = tx; ev[n].y = ty; n++; }
        if (k & K_B) n = push(ev, n, max, EV_BACKSPACE, 0);
        if (k & K_PLUS) n = push(ev, n, max, EV_SUBMIT, 0);
        if (k & K_ZR) n = push(ev, n, max, EV_TAB, 0);
        if (k & K_L) n = push(ev, n, max, EV_CURSOR, CUR_LEFT);
        if (k & K_R) n = push(ev, n, max, EV_CURSOR, CUR_RIGHT);
        return n;
    }

    if (tap && ty < top_y()) {                    /* above the panel: the screen's */
        if (n < max) { ev[n].kind = EV_TAP; ev[n].x = tx; ev[n].y = ty; n++; }
        tap = 0;
    }
    if (tap) {
        focus_visible = 0;
#ifndef IC_3DS
        {
            int top = top_y(), hx0, hx1;
            tab_box(HIDE_TAB, W - 4, top, &hx0, &hx1);
            if (hit(tx, ty, hx0, top, hx1, top + 9)) { shown = 0; return n; }
        }
#endif
        for (int r = 0; r < 5; r++)
            for (int c = 0; c < row_len(r); c++) {
                int x0, y0, x1, y1;
                key_box(r, c, &x0, &y0, &x1, &y1);
                if (hit(tx, ty, x0, y0 - 1, x1 + 2, y1 + 1)) {
                    focus_r = r; focus_c = c;
                    return r < 4 ? type_char(ev, n, max, PAGES[page][r][c]) : press_bottom(c, ev, n, max);
                }
            }
    }
    if (k & K_DPAD) {
        if (!focus_visible) { focus_visible = 1; k &= ~K_DPAD; }   /* first press just shows it */
        if (k & K_RIGHT) focus_c = (focus_c + 1) % row_len(focus_r);
        if (k & K_LEFT) focus_c = (focus_c + row_len(focus_r) - 1) % row_len(focus_r);
        if (k & (K_UP | K_DOWN)) {
            int x0, y0, x1, y1, cx, best = 0, bd = 1 << 30, r;
            key_box(focus_r, focus_c, &x0, &y0, &x1, &y1);
            cx = (x0 + x1) / 2;
            r = (focus_r + ((k & K_UP) ? 4 : 1)) % 5;
            for (int c = 0; c < row_len(r); c++) {
                int a0, b0, a1, b1, d;
                key_box(r, c, &a0, &b0, &a1, &b1);
                d = (a0 + a1) / 2 - cx;
                if (d < 0) d = -d;
                if (d < bd) { bd = d; best = c; }
            }
            focus_r = r;
            focus_c = best;
        }
    }
    if ((k & K_A) && !focus_visible) {      /* like the d-pad: the first A just shows where you are */
        focus_visible = 1;
        k &= ~(uint32_t)K_A;
    }
    if (k & K_A) {
        n = focus_r < 4 ? type_char(ev, n, max, PAGES[page][focus_r][focus_c]) : press_bottom(focus_c, ev, n, max);
    }
    if (k & K_B) n = push(ev, n, max, EV_BACKSPACE, 0);
    if (k & K_Y) n = push(ev, n, max, EV_CHAR, ' ');
    if (k & K_X) n = press_bottom(BK_SHIFT, ev, n, max);
    if (k & K_ZL) n = press_bottom(BK_SYM, ev, n, max);
    if (k & K_PLUS) n = push(ev, n, max, EV_SUBMIT, 0);
    if (k & K_ZR) n = push(ev, n, max, EV_TAB, 0);
    if (k & K_MINUS) shown = 0;
    if (k & K_L) n = push(ev, n, max, EV_CURSOR, CUR_LEFT);
    if (k & K_R) n = push(ev, n, max, EV_CURSOR, CUR_RIGHT);
    return n;
}
