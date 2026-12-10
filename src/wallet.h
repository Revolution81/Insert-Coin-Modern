/* Insert Coin - Switch Edition: the online wallet of the open account
 * (core/wallet.py WalletService): sync with an Electrum server, balance,
 * history, coins, building payments as PSBTs for the signer, RBF, the
 * outbox for payments signed in Vault mode.
 *
 * What it learns (the account's transactions, block times) is kept in
 * cache-<fp>-<network>-<kind>-<n>.dat, sealed with the seed's key like the
 * app's other data, so the balance shows at once after unlocking and a
 * copied SD card shows nothing. */
#ifndef IC_WALLET_H
#define IC_WALLET_H
#include <stddef.h>
#include <stdint.h>

#define DUST 546
#define RBF_SEQUENCE 0xFFFFFFFDu

typedef struct {
    uint8_t txid[32];
    int64_t delta;               /* in (+) or out (-) of this account */
    int64_t fee;                 /* -1: unknown (not all inputs ours) */
    int confirmed, height;
    int64_t ts;                  /* block time, or when first seen */
} wallet_tx;

typedef struct {
    uint8_t txid[32];
    uint32_t vout;
    int64_t sats;
    int confirmed, change;
    uint32_t index;
    char addr[96];
} wallet_coin;

typedef struct { uint8_t *psbt; size_t len; int64_t fee, amount; } wallet_built;

int     wallet_load(void);                   /* the open account (again after switching) */
void    wallet_close(void);
int     wallet_sync(char *err, size_t cap);   /* connects if needed; sends the outbox */
int     wallet_tip(void);
int64_t wallet_last_sync(void);              /* time(), 0 = never this session */
void    wallet_balance(int64_t *confirmed, int64_t *pending);
int     wallet_history(wallet_tx *out, int max);
int     wallet_coins(wallet_coin *out, int max);
int64_t wallet_available(const wallet_coin *coins, int n);   /* NULL: all */
void    wallet_fees(int out[3]);             /* fast, normal, slow sat/vB */

/* an address to pay: cleaned into out (lowercase bech32). 0 and a short
 * reason (<= 40 chars, for under the text box) if it isn't one */
int     wallet_validate(const char *text, char *out, size_t cap, char *why, size_t whycap);
/* sats < 0: everything (MAX). coins: coin control (NULL: chosen here) */
int     wallet_build(const char *addr, int64_t sats, int rate, const wallet_coin *coins, int ncoins,
                     int fee_from_amount, wallet_built *out, char *err, size_t cap);
int     wallet_consolidate(const wallet_coin *coins, int ncoins, int rate, wallet_built *out,
                           char *err, size_t cap);
/* RBF: our own unconfirmed payment, its fee rate now */
int     wallet_replaceable(const uint8_t txid[32], double *fee_rate);
int     wallet_bump(const uint8_t txid[32], int rate, int cancel, wallet_built *out, char *err, size_t cap);

/* after signing */
int     wallet_broadcast(const uint8_t *raw, size_t len, const uint8_t *replaces, char *err, size_t cap);
int     wallet_outbox_save(const uint8_t *raw, size_t len, const uint8_t *replaces);
int     wallet_outbox_count(void);
void    wallet_outbox_changed(void);     /* the outbox folder was changed elsewhere */

/* labels on transactions (watch.c keeps them, keyed "tx:<txid>") */
const char *wallet_tx_label(const uint8_t txid[32]);
void    wallet_set_tx_label(const uint8_t txid[32], const char *text);

#endif
