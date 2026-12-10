/* Insert Coin - Switch Edition: the signer, the only code that holds the
 * seed (core/signer.py's role). On the Cardputer it is a separate locked-down
 * process; on the Switch it is this module: the rest of the app asks it for
 * public things (fingerprint, network, status) and it draws its own screens
 * for anything secret (secure.c). Weaker than a process boundary; the
 * honest notes say so. */
#ifndef IC_SIGNER_H
#define IC_SIGNER_H
#include "vault.h"

int  signer_has_seed(void);
int  signer_unlocked(void);
/* set up a new or restored seed: vault written, then unlocked */
int  signer_setup(const char *pin, const char *mnemonic, const char *network,
                  const char *passphrase, int store_passphrase);
/* the vault's answer (V_*); tries_left for V_WRONG */
int  signer_unlock(const char *pin, const char *passphrase_if_asked, int *tries_left);
int  signer_check_pin(const char *pin, int *tries_left);   /* counts a try */
int  signer_passphrase_stored(void);
void signer_lock(void);                                   /* forget the seed */
void signer_wipe_device(void);                            /* vault + settings gone */
const char *signer_fingerprint(void);                     /* "73c5da0a", "" when locked */
const char *signer_network(void);
int  signer_decoy(void);
int  signer_seedqr_digits(char out[97], int *n);   /* BACKUP › SEEDQR BACKUP */
/* the duress, wipe and game PINs: set or not (shown in SECURITY › PINS) */
int  signer_duress_set(void);
int  signer_wipe_set(void);
const char *signer_game_pin(void);       /* "", "game" or "game+wipe" */
void signer_note_pins(int duress, int wipe, const char *game);   /* -1 / NULL: unchanged */
/* an account's public key (m/84'|86'/coin'/n'), for the watch-only wallet */
#include "keys.h"
int  signer_account_key(int kind, int n, hdkey *pub);
/* an address derived from the seed itself (VERIFY: compare with the app's) */
int  signer_address(int kind, int n, int branch, uint32_t i, char *out);
/* the key the app's own data (accounts, labels) is encrypted with */
void signer_appdata_key(uint8_t out[32]);
/* the words, only to show them on the signer's own screen; wipe after */
int  signer_words(char out[][9], int *n);

/* PSBTs (psbt.h): check one against the seed, then sign exactly that one */
#include "psbt.h"
int  signer_psbt_check(psbt *p, psbt_summary **out, char *err, size_t cap);
int  signer_psbt_sign(psbt *p, const char *code, char *err, size_t cap);   /* inputs signed; code: phone 2FA */
/* the online cap: sats a day that may be signed while the console is online
 * (0 = Online mode only receives). Today's spent in *spent. */
int64_t signer_cap(int64_t *spent);
int  signer_set_cap(int64_t sats);          /* 0 if refused (raising it with the policy locked) */

/* signer_unlock's answer when a login countdown is set: the PIN was right,
 * the wallet opens once signer_login_wait() reaches 0 (signer_finish_login) */
#define V_WAIT 50
int  signer_countdown_s(void);
int  signer_set_countdown(int seconds);      /* 0 off, or 60 s to 24 h */
int  signer_login_wait(void);                /* seconds left, -1 if none */
int  signer_finish_login(void);
void signer_cancel_login(void);

/* the spending policy (policy.h). Changes: after your PIN, and with the
 * policy locked, right after signer_check_bypass. NULL ok, else why not */
#include "policy.h"
int  signer_policy(policy_t *out);
int  signer_policy_locked(void);
int  signer_check_bypass(const char *bp, int *tries_left);   /* V_OK, V_WRONG, V_WIPED */
int  signer_is_bypass(const char *pin);
const char *signer_policy_change(int field, int64_t value, const char *addr);
const char *signer_set_totp(const char *secret, const char *code);   /* secret NULL: off */
const char *signer_set_bypass(const char *pin, const char *new_bypass);
const char *signer_clear_bypass(void);

#endif
