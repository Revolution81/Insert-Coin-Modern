/* Insert Coin - Switch Edition: screens, events and the main loop, after
 * the Cardputer app's ui/widgets.py, ui/input.py and app.py.
 *
 * Input: the Cardputer's two modes. MENU screens get NAV / SELECT / BACK /
 * HOME / HOTKEY; TEXT screens get CHAR / CURSOR / BACKSPACE / SUBMIT /
 * CANCEL, from the on-screen keyboard (touch or controller).
 *
 * Switch buttons in menus: d-pad / stick move, A = OK, B = DEL (back),
 * + = HOME, L / R = page up / down, X and Y = the screen's shortcuts.
 * A tap on the screen arrives as EV_TAP in canvas pixels (320x170). */
#ifndef IC_UI_H
#define IC_UI_H
#include <stdint.h>
#include "theme.h"

typedef enum {
    EV_NONE, EV_NAV, EV_SELECT, EV_BACK, EV_HOME, EV_HOTKEY, EV_TAP,
    EV_CHAR, EV_CURSOR, EV_BACKSPACE, EV_SUBMIT, EV_CANCEL,
    EV_CLEAR,                   /* TEXT: empty the field */
    EV_TAB                      /* TEXT: the Cardputer's TAB (ZR): e.g. take the first match */
} ev_kind;
enum { NAV_UP, NAV_DOWN, NAV_LEFT, NAV_RIGHT, NAV_PGUP, NAV_PGDN };
enum { CUR_LEFT, CUR_RIGHT, CUR_START, CUR_END };

typedef struct { ev_kind kind; int value; int x, y; } event;

enum { SCR_MENU, SCR_TEXT };
/* what a TEXT screen asks for */
enum { TK_TEXT, TK_PIN, TK_WORDS, TK_PASSPHRASE, TK_NUMBER };
#define TK_SECRET(k) ((k) == TK_PIN || (k) == TK_WORDS || (k) == TK_PASSPHRASE)

typedef struct screen screen;
struct screen {
    const char *title;
    int mode;                   /* SCR_MENU or SCR_TEXT */
    int signer;                 /* the signer's own screen: gold shield, SIGNER badge */
    int quiet;                  /* no menu boop (the title, the game) */
    int text_masked;            /* TEXT: the keyboard hides what's typed (PINs) */
    int text_kind;              /* TEXT: TK_* below */
    const char *text_prompt;    /* TEXT: the question */
    int text_max;               /* TEXT: longest text */
    void (*handle)(screen *s, const event *e);
    void (*render)(screen *s, int frame);
    void (*on_show)(screen *s);
    void (*destroy)(screen *s);  /* wipe and free */
};

/* the stack, like app.push / pop / home */
void    ui_push(screen *s);
void    ui_pop(void);
void    ui_replace(screen *s);
void    ui_home(void);           /* back to the bottom screen */
void    ui_home_clear(void);     /* empty the stack (wiping every screen) */
screen *ui_top(void);
unsigned ui_gen(void);          /* changes whenever the stack does */
int     ui_depth(void);

/* status bar for the current mode (VAULT / ONLINE / SIGNER) */
extern int ui_mode;
void ui_status_bar(screen *s);

/* run until the stack is empty or the system closes the app */
void ui_run(void);
/* draw the top screen and show it now (before long work) */
void ui_draw_now(void);
uint64_t ui_ms(void);           /* milliseconds since start */
#ifdef IC_3DS
void     ui_scale(const uint32_t *src, uint32_t *dst, int dstride, int dx, int dy, int dw, int dh);
#endif
int      sub_draw(void);         /* the second screen (sub.c), once a frame */
void     sub_wipe(void);
/* called every frame with the time since the last button or touch */
extern void (*ui_idle_hook)(uint64_t idle_ms);
void     ui_quit(void);          /* wipe everything and leave */
extern uint32_t ui_held;         /* buttons held now (K_*), for the game */

/* generic screens (ui/widgets.py) */
typedef void (*action_fn)(void *arg);
typedef struct menu_item menu_item;
struct menu_item {
    const char *label;
    action_fn action;
    void *arg;
    const char *right;          /* right-hand text, may be NULL */
    uint32_t right_color;
    /* a setting changed in place: LEFT/RIGHT call it with -1/+1 */
    void (*adjust)(void *arg, int step, menu_item *it);
};

screen *menu_screen(const char *title, const menu_item *items, int n,
                    const char *const *info, int ninfo, int back);
screen *message_screen(const char *title, const char *const *lines, int n,
                       const char *big, int border, action_fn then, void *arg);
screen *confirm_screen(const char *title, const char *const *lines, int n,
                       action_fn on_yes, action_fn on_no, void *arg);

#endif
