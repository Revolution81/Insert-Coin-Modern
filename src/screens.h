/* Insert Coin - Switch Edition: the app's screens. */
#ifndef IC_SCREENS_H
#define IC_SCREENS_H
#include "ui.h"

enum { NET_BITCOIN, NET_TESTNET, NET_SIGNET };

screen *title_screen(void);
void    title_draw(int frame, uint64_t ms);
screen *welcome_screen(void);

#endif
