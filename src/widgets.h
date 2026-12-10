/* Insert Coin - Switch Edition: reusable screens (ui/widgets.py). */
#ifndef IC_WIDGETS_H
#define IC_WIDGETS_H
#include <stdio.h>
#include "ui.h"

#define WRAP_COLS 80
#define MENU_MAX 100
#define TB_MAX 255

int wrap_px(const char *text, int max_px, const ic_font *f, char lines[][WRAP_COLS], int maxlines);

/* TextBuffer: an editable line driven by text events */
typedef struct { char text[TB_MAX + 1]; int len, pos, max; } textbuf;
void tb_init(textbuf *b, const char *init, int max_len);
void tb_apply(textbuf *b, const event *e);
void tb_wipe(textbuf *b);

/* sky, status bar: the start of most screens */
void screen_bg(screen *s, int hills);

void menu_set_items(screen *s, const menu_item *items, int n);
void menu_set_info(screen *s, const char *const *info, int n);
int  menu_selected(screen *s);
void menu_select(screen *s, int i);
screen *confirm_screen_ex(const char *title, const char *const *lines, int n,
                          action_fn on_yes, action_fn on_no, void *arg,
                          int danger, const char *yes, const char *no);
/* submit returns NULL when done, or an error shown under the field */
typedef const char *(*text_submit_fn)(void *arg, const char *text);
screen *text_screen(const char *title, const char *prompt, int kind, int masked, int max_len,
                    const char *initial, text_submit_fn submit, void *arg);
/* the Cardputer's TextInputScreen options */
typedef struct {
    const char *allowed;                          /* only these characters (NULL: any) */
    void (*info)(const char *text, char *out, int cap);   /* a gold line under the field */
    int empty_ok;
} text_opts;
/* the Cardputer's tab=("UNITS", fn): ZR calls fn (it may change the prompt) */
void text_set_tab(screen *s, const char *label, void (*fn)(screen *s));
void text_set_empty_ok(screen *s, int ok);
void text_set_error(screen *s, const char *msg);     /* the red line under the field */
screen *text_screen_ex(const char *title, const char *prompt, int kind, int masked, int max_len,
                       const char *initial, text_submit_fn submit, void *arg, const text_opts *o);

/* AnimatedQRScreen with one frame per view (ui/qrscreens.py): left/right or
 * ZR switch views. Each view: tab name, title, QR text, lines beside it. */
typedef struct { const char *tab, *title, *data; const char *lines[8]; int nlines; } qr_view;
screen *qr_screen(const qr_view *views, int n);

/* AnimatedQRScreen with many frames (BBQr parts), playing at 2 a second;
 * left/right stop it and step through by hand. Frames and lines are copied. */
screen *anim_qr_screen(const char *title, char *const *frames, int n,
                       const char *const *lines, int nlines);
/* BBQr (core/qr.py bbqr_encode, uncompressed base32 "2"): frames of at most
 * 136 data characters. Returns how many (malloc'd strings), 0 if too big. */
int bbqr_encode(const uint8_t *data, size_t len, char ftype, char ***frames);
int bbqr_encode_max(const uint8_t *data, size_t len, char ftype, int max_chars, char ***frames);
void bbqr_free(char **frames, int n);

/* a busy window while work runs (the Cardputer's BusyScreen + app.job). The
 * Switch runs the work on the spot: the window is drawn first. */
typedef void (*job_fn)(void *arg);
void ui_job(const char *label, job_fn work, job_fn done, void *arg);

#endif
