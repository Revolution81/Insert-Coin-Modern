/* Insert Coin - Switch Edition: the watch-only wallet (core/wallet.py's
 * receive side, core/accounts.py).
 *
 * It knows each account's public key (from the signer at unlock) and
 * derives addresses from it. Its own data (the accounts you added, which
 * one is open, how far the receive address has moved, your labels) is
 * saved in app-<fingerprint>-<network>.dat, AES-256-GCM with a key made
 * from the seed: a copied SD card shows neither addresses nor labels.
 *
 * Without a connection yet (phase 5) nothing is known to be used, so the
 * receive address is the one you last asked for, and NEW stops 20 ahead,
 * as the Cardputer does (a restore only looks that far). */
#ifndef IC_WATCH_H
#define IC_WATCH_H
#include <stdint.h>
#include "keys.h"

#define MAX_ACCOUNTS 16
#define STOP_GAP 20

typedef struct {
    int kind, n;               /* KIND_WPKH / KIND_TR, account number */
    char name[17];
} account_t;

int  watch_open(void);                       /* after unlock */
void watch_close(void);                      /* at lock: forget everything */
int  watch_count(void);                      /* accounts, MAIN first */
const account_t *watch_account(int i);
int  watch_active(void);
int  watch_switch(int i);
const char *watch_label_of(const account_t *a);   /* "Main", "Taproot #1", ... */
int  watch_add(int kind, const char *name);  /* returns its index, -1 if full */
int  watch_hide(int i);
int  watch_next_number(int kind);

/* the receive address of the open account */
int  watch_receive(uint32_t *index, char *addr);
/* the next one; 0 and a reason when it would go past the gap */
int  watch_new_receive(uint32_t *index, char *addr, const char **why);
int  watch_address(int branch, uint32_t i, char *addr);
const char *watch_label(const char *addr);
void watch_set_label(const char *addr, const char *text);
const char *watch_account_key(char *out);    /* xpub/tpub of the open account */
/* the descriptor wpkh([fp/84'/c'/n']xpub/<0;1>/STAR) (STAR = the asterisk) and the key
 * with its origin [fp/84'/c'/n']xpub, as the Cardputer exports them */
void watch_descriptor(char *desc, char *key_with_origin, int cap);

/* a file sealed like app-*.dat (AES-256-GCM, key from the seed) */
#include <stddef.h>
int   appdata_seal(const char *path, const char *json);
char *appdata_unseal(const char *path, size_t limit);   /* malloc'd text or NULL */
/* the open account's public key, for the wallet (wallet.c) */
const hdkey *watch_account_pub(void);
/* move the receive address past ones the wallet has seen used */
void watch_skip_used(int (*used)(uint32_t i));

#endif
