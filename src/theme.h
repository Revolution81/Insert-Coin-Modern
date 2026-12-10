/* Insert Coin - Switch Edition: the Cardputer Zero app's 16-bit RPG theme
 * (ui/theme.py), in C. Everything draws onto a 320x170 canvas, exactly as
 * the Cardputer does; the platform shows it 4x bigger (1280x680).
 *
 * Coordinates follow Pillow: boxes are inclusive (x0, y0, x1, y1). */
#ifndef IC_THEME_H
#define IC_THEME_H
#include <stdint.h>
#include "art.h"

#define W 320
#define H 170

extern uint32_t canvas[W * H];

/* Depth, for the 3DS's 3D screen: every pixel drawn gets t_z, the depth
 * it's drawn at (0 the screen, below 0 behind it, above 0 out of it); the
 * platform turns it into the two eyes' pictures. Elsewhere it costs
 * nothing. Draw with T_Z(z) { ... } or set t_z and put it back. */
#ifdef IC_3DS
extern int8_t canvas_z[W * H];
extern int t_z;
#define ZSET(i) (canvas_z[i] = (int8_t)t_z)
#else
#define ZSET(i) ((void)0)
#endif
#define Z_FAR   (-4)      /* the sky's top */
#define Z_BACK  (-2)
#define Z_NEAR  2
#define Z_POP   3
void t_depth(int z);      /* t_z = z (nothing elsewhere) */
/* draw into buf (W wide, h tall) instead of the canvas; NULL: the canvas */
void t_target(uint32_t *buf, int h);
extern uint32_t pal_win_top, pal_win_bot;     /* the box colour (settings) */

enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };
enum { B_LIGHT, B_GOLD, B_RED, B_CYAN, B_ORANGE };
enum { MODE_VAULT, MODE_ONLINE, MODE_WATCH, MODE_SIGNER };

void t_canvas(void);                                   /* fill with ink */
void t_rect(int x0, int y0, int x1, int y1, uint32_t c);
void t_line_h(int x0, int x1, int y, uint32_t c);
void t_point(int x, int y, uint32_t c);
void t_rounded(int x0, int y0, int x1, int y1, uint32_t c, int r);
int  t_width(const ic_font *f, const char *s);
/* returns the x after the text, like theme.text() */
int  t_text(int x, int y, const char *s, const ic_font *f, uint32_t c, int shadow, int align);
void t_image(const ic_image *im, int x, int y, int scale);
void t_mask(const ic_image *im, int x, int y, uint32_t c);      /* one colour */
void t_sky(const ic_image *sky, int top);
void t_window(int x0, int y0, int x1, int y1, const char *title, int border);
void t_window_fill(int x0, int y0, int x1, int y1, const char *title, int border,
                   uint32_t top, uint32_t bot);
void t_cursor(int x, int y, int frame);
void t_bar(int x0, int y0, int x1, int y1, double frac, uint32_t fill, uint32_t dark, int segments);
void t_battery(int x, int y, double frac, int charging);
void t_status_bar(int mode, double battery, int charging, int online, int own_server,
                  const char *typing, int temp);
void t_stamp(int secure);
void t_dialog(const char *const *lines, int n, int frame, int more);
void t_text_field(int x0, int y0, int x1, int y1, const char *value, int pos, int frame,
                  int masked, int peek);
typedef struct { const char *left, *right; uint32_t color; } t_row;
void t_list_view(int x0, int y0, int x1, int y1, const t_row *rows, int n, int sel,
                 int frame, const char *title, int row_h, const char *empty);
void t_menu(int x0, int y0, int x1, int y1, const char *const *items, int n, int sel,
            int cols, const char *title, int frame, int border, int row_h);
void t_hearts(int x, int y, int total, int left);
void t_gems(int x, int y, int total, int filled, int scale, int gap, int only);
int  t_qr(const char *data, int x, int y, int module, int border);
int  t_qr_modules(const char *data);         /* its width in modules, 0 if too long */
void t_set_box_color(int r, int g, int b, int use_default);

/* number formats, like theme.fmt_btc / fmt_sats */
void fmt_btc(int64_t sats, char *out);
void fmt_sats(int64_t sats, int sign, char *out);

#endif
