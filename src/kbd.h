/* Insert Coin - Switch Edition: typing, on Insert Coin's own keyboard.
 *
 * A pixel-art panel that slides up over the bottom of the screen while a
 * field is being typed in. Touch a key, or use the controller (d-pad picks a
 * key, A types it; B delete, Y space, X shift (twice: caps lock), ZL
 * symbols, ZR the Cardputer's TAB, L/R move the cursor, + OK, - hides it).
 * Taps above the panel go to the screen (EV_TAP), e.g. on a suggested word. The gold key highlight
 * shows only after the d-pad is used, so touch typists don't see it.
 *
 * Typing never leaves the app: the Switch's own keyboard opens as a separate
 * system screen, so it isn't used.
 *
 * It produces the Cardputer's text events: CHAR, BACKSPACE, CURSOR, SUBMIT.
 * B on an empty field is BACKSPACE too; text screens take that as "back". */
#ifndef IC_KBD_H
#define IC_KBD_H
#include "ui.h"
#include "plat.h"

void kbd_attach(screen *s);         /* a screen was shown */
void kbd_render(int frame);         /* draw over the canvas (TEXT screens) */
int  kbd_events(const plat_input *in, event *ev, int max);
const char *kbd_badge(void);        /* "abc", "ABC" or "#+=" for the status bar */
int  kbd_top(void);                 /* canvas y where the panel starts (H if hidden) */
void kbd_wipe(void);
#ifdef IC_3DS
void kbd_render_sub(uint32_t *buf); /* the 3DS: the keyboard, drawn on the bottom screen */
uint32_t kbd_look(void);           /* changes when the keyboard's picture would */
#endif

#endif
