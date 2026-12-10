/* Insert Coin - Switch Edition: the encrypted seed (core/vault.py in C).
 *
 *   key  = Argon2id(PIN, salt, 64 MiB, 3 passes, 4 lanes)
 *   file = JSON header + two slots, each AES-256-GCM(key, 512-byte padded payload)
 *
 * The same file format as the Cardputer Zero: a seed.vault made on one opens
 * on the other. Two slots always (the real seed, and the duress decoy or
 * noise), a wipe-PIN tag and a game-PIN tag that are noise until set, a try
 * counter bumped before each attempt (tries.json), and the vault erased
 * after too many wrong PINs.
 *
 * Files live in the data folder: sdmc:/switch/InsertCoin/ on the Switch.
 * Honest limit, as on the Cardputer: someone who copies the SD card can try
 * PINs offline, slowed only by Argon2. Use a long PIN or a passphrase you
 * don't store. */
#ifndef IC_VAULT_H
#define IC_VAULT_H
#include <stdint.h>

#define VAULT_DEFAULT_TRIES 10
#define VAULT_SECRET_MAX 255
#define VAULT_PP_MAX 100

typedef struct {
    char network[16];
    int max_tries, tries_left, pp_stored, chip, bound;   /* bound: tied to this 3DS */
} vault_info_t;

typedef struct {
    char mnemonic[VAULT_SECRET_MAX + 1];   /* words, or a master xprv/tprv */
    char passphrase[VAULT_PP_MAX + 1];
    int pp_null;                           /* no stored passphrase: ask every unlock */
    int decoy, duress_set, wipe_set, slot;
    char game[12];                         /* "", "game" or "game+wipe" */
} vault_unlocked;

enum {
    V_OK = 0,
    V_WRONG,          /* wrong PIN; tries_left says how many are left */
    V_WIPED,          /* too many wrong PINs (or no vault): erased */
    V_WIPE_PIN,       /* the wipe PIN: erased */
    V_GAME,           /* the game PIN (game only) */
    V_GAME_WIPED,     /* the game PIN in game+wipe mode: erased, then the game */
    V_IN_USE,         /* that PIN is already in use */
    V_BAD_PIN,        /* too short, or the same as your PIN */
    V_CHIP,           /* bound to a secure chip (a Cardputer add-on): can't open here */
    V_NOMEM,          /* its Argon2 memory cost is more than this device has (3DS) */
    V_BOUND,          /* tied to a console: not this one, or its key can't be read now */
    V_ERROR           /* file or crypto failure */
};

void vault_set_dir(const char *dir);       /* default: the platform's data folder */
const char *vault_dir(void);
int  vault_exists(void);
uint32_t vault_needs_kib(void);
const char *vault_bound_kind(void);       /* "3ds", "switch" or "" */
extern uint32_t vault_last_kdf_ms, vault_last_kdf_kib, vault_last_kdf_t;        /* the last Argon2's time */
extern int kdf_helper_pct, kdf_helpers_stopped;                /* the slowest other core's speed, % (-1: not measured) */
extern uint32_t unlock_last_ms;            /* the last unlock, PIN to wallet (secure.c) */
extern int kdf_cores_used;                /* ... and on how many cores (kdf_mt.c) */           /* the vault's Argon2 memory cost, 0 if none */
int  vault_info(vault_info_t *out);
int  vault_create(const char *pin, const char *mnemonic, const char *network,
                  const char *passphrase /* NULL: ask every unlock */, int max_tries);
/* login: the unlock screen itself; only there the game PIN opens the game */
int  vault_unlock(const char *pin, int login, vault_unlocked *out, int *tries_left);
int  vault_change_pin(const char *old_pin, const char *new_pin, int *tries_left);
int  vault_set_duress(const char *pin, const char *duress_pin, const char *decoy_mnemonic,
                      int erase_real, int *tries_left);
int  vault_clear_duress(const char *pin, int *tries_left);
int  vault_set_wipe_pin(const char *pin, const char *wipe_pin, int *tries_left);
int  vault_clear_wipe_pin(const char *pin, int *tries_left);
int  vault_set_game_pin(const char *pin, const char *game_pin, const char *mode, int *tries_left);
int  vault_clear_game_pin(const char *pin, int *tries_left);
void vault_wipe(void);
void vault_forget(vault_unlocked *u);      /* wipe it from memory */

/* Argon2 cost for new vaults (the simulator's tests make it cheap) */
void vault_set_cost(uint32_t t, uint32_t m_kib);

void vault_cost(uint32_t *t, uint32_t *m_kib);
/* for the spending policy's bypass PIN */
int  vault_pin_in_use(const char *pin);
int  vault_count_wrong(int *tries_left);   /* V_WRONG, or V_WIPED at the limit */
void vault_reset_tries(void);

/* small helpers the rest of the app uses too */
void hmac_sha256(const uint8_t *key, uint32_t klen, const uint8_t *msg, uint32_t mlen, uint8_t out[32]);
int  b64_encode(const uint8_t *in, int n, char *out);          /* returns length */
int  b64_decode(const char *in, uint8_t *out, int max);        /* -1 on error */

#endif
