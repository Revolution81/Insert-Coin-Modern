/* Insert Coin - Switch Edition: the spending policy (core/policy.py), the
 * rules the signer checks before every signature, in Vault and Online mode
 * alike, on top of the online cap:
 *
 *   per_tx       most one payment may send (sats, 0 = no limit)
 *   per_day      most all payments together may send per day (0 = no limit)
 *   cooldown_s   least time between two payments (0 = none)
 *   allow        addresses payments may go to (only while allow_on)
 *   max_fee      highest fee rate the signer will sign (sat/vB)
 *   totp         phone 2FA: a 6-digit code (RFC 6238), above totp_above sats
 *   bypass       a separate BYPASS PIN. While set, the policy is locked:
 *                changing it needs the bypass PIN and then your PIN, and
 *                the seed can't be shown, so the PIN alone can't get round it.
 *
 * Kept in policy-<fp>.dat, sealed with the seed's key: it can't be read or
 * changed on a copied SD card. A damaged file fails closed. */
#ifndef IC_POLICY_H
#define IC_POLICY_H
#include <stdint.h>
#include <stddef.h>

#define POLICY_MAX_ALLOW 50
#define POLICY_MAX_FEE_DEFAULT 1000
#define TOTP_STEP 30
#define CLOCK_FLOOR 1761955200LL      /* 1 Nov 2026 UTC: before this the clock can't be right */

typedef struct {
    int64_t per_tx, per_day, totp_above;
    int cooldown_s, max_fee, allow_on, nallow;
    char allow[POLICY_MAX_ALLOW][96];
    char totp[65];                    /* base32 secret, "" = off */
    /* the bypass PIN: Argon2id(pin, salt) */
    int has_bypass;
    uint8_t bp_salt[16], bp_hash[32];
    uint32_t bp_t, bp_m;
    /* today's state */
    char day[11];
    int64_t spent, last_sign;         /* last_sign: time(), 0 = never */
    uint64_t reset_at;
    int64_t last_step;
    int nsigned;
    struct { char in[8][72]; int nin; int64_t cost; } signed_[32];
    int damaged;
} policy_t;

enum { POL_PER_TX, POL_PER_DAY, POL_COOLDOWN, POL_ALLOW_ON, POL_ALLOW_ADD, POL_ALLOW_REMOVE,
       POL_MAX_FEE, POL_TOTP_ABOVE };

void policy_load(policy_t *p);        /* the open seed's; missing = no policy */
int  policy_save(const policy_t *p);
int  policy_active(const policy_t *p);
int  policy_locked(const policy_t *p);
/* one rule changed (core/policy.py change); NULL ok, else why not */
const char *policy_change(policy_t *p, int field, int64_t value, const char *addr);
void policy_describe(int field, int64_t value, const char *addr, char *out, size_t cap);
/* the day's totals (the same day rule as the online cap) */
void policy_day(policy_t *p);

/* why this payment breaks the policy (the first reason, upper case, "" if
 * none) and whether it needs a 2FA code */
typedef struct { const char *addr; int64_t sats; } policy_send;
void policy_check(const policy_t *p, const policy_send *sends, int nsends, int64_t spend, int64_t fee,
                  double fee_rate, int64_t now, int64_t day_cost, int replaces,
                  char *why, size_t whycap, int *needs_code);

/* TOTP (RFC 6238, SHA-1, 6 digits, 30 s) */
void totp_new_secret(char out[33]);
void totp_code(const char *secret, int64_t step, char out[7]);
int  totp_uri(const char *secret, char *out, size_t cap);
int  clock_ok(void);
/* the step the code matched (one either side), never one already used; -1
 * and a reason if not */
int64_t totp_verify(const char *secret, const char *code, int64_t last_step, const char **why);

/* the bypass PIN */
int  policy_set_bypass(policy_t *p, const char *pin);
int  policy_check_bypass(const policy_t *p, const char *pin);

#endif
