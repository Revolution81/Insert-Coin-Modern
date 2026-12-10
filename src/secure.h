/* Insert Coin - Switch Edition: the signer's screens and flows. */
#ifndef IC_SECURE_H
#define IC_SECURE_H
#include "ui.h"

void    secure_create(const char *network);     /* NEW WALLET */
void    secure_restore(const char *network);    /* RESTORE FROM WORDS */
void    secure_unlock(void);
screen *locked_screen(void);
void    secure_change_pin(void);
void    secure_wipe_pin_menu(void);
void    secure_duress_menu(void);
void    secure_show_words(void);
void    secure_seedqr(void);         /* BACKUP › SEEDQR BACKUP */
void    secure_wipe_device(void);

/* from receive.c */
void    receive_start(void);
void    wallets_start(void);

/* from sign.c */
void    sign_start(void);               /* SEND > SIGN PSBT FILE */
#include <stddef.h>
#include <stdint.h>
/* a payment built here (wallet.c): the signer checks and confirms it, then
 * it's broadcast (Online) or kept in the outbox (Vault) */
void    sign_payment(const uint8_t *psbt, size_t len, const uint8_t *replaces, const char *label);
void    sign_scanned(const uint8_t *psbt, size_t len);

/* from online.c */
void    mode_start(void);
void    send_new_payment(void);
#include "scan.h"
void    send_prefilled(const scanned *res);              /* SEND > SCAN A QR: an address */
void    broadcast_scanned(const uint8_t *raw, size_t len);  /* ... a signed transaction */
void    scan_anything(void);                             /* SEND > SCAN A QR */
void    coins_start(void);
void    history_start(void);
void    network_menu(void);
void    online_sync(int quiet);
const char *online_net_line(uint32_t *color);
void    online_after_unlock(void);
void    secure_online_cap(void);

/* phase 6 (the signer's side of SETUP › SECURITY) */
void    secure_guarded(const char *title, const char *note, void (*next)(void));
void    secure_result(const char *why, const char *title, const char *const *ok_lines, int n);
void    secure_bypass_set(void);
void    secure_bypass_clear(void);
void    secure_game_pin(int mode);              /* 0 game, 1 game + wipe, -1 off */
void    secure_set_countdown(int seconds);
/* from guards.c */
void    guards_pins_menu(void);
void    guards_limits_menu(void);

/* from home.c and screens.c */
void    home_start(void);
screen *title_screen(void);
screen *welcome_screen(void);

#endif
