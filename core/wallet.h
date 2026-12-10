/* Insert Coin GB/GBC Edition - BIP39 seed, BIP32/BIP84 keys, receive
 * addresses and zpub. Keeps only the BIP84 receive-chain key in RAM. */
#ifndef IC_WALLET_H
#define IC_WALLET_H
#include <stdint.h>
#include "ic.h"

/* Progress for the UI: the current step covers [ic_base, ic_base + ic_len)
 * out of 1000. */
extern uint16_t ic_base, ic_len;

/* Derive everything from the words (and optional passphrase, may be "").
 * passphrase must be in RAM. Returns 1 on success. */
uint8_t wallet_open(const uint16_t *widx, uint8_t nwords, const char *passphrase) IC_BANKED;

/* Receive address m/84'/0'/0'/0/index as "bc1q..." (43 bytes). */
uint8_t wallet_address(uint16_t index, char *out) IC_BANKED;

/* Master and zpub parent fingerprints cost two more point multiplies, so
 * they are computed only when needed (before wallet_zpub / _fingerprint). */
uint8_t wallet_need_fps(void) IC_BANKED;
uint8_t wallet_compute_fps(void) IC_BANKED;

/* Account zpub for watch-only wallets (112 bytes). Call wallet_compute_fps first. */
void wallet_zpub(char *out) IC_BANKED;

/* Master key fingerprint (4 bytes), as wallets show it. */
void wallet_fingerprint(uint8_t *out) IC_BANKED;

void wallet_wipe(void) IC_BANKED;

#endif
