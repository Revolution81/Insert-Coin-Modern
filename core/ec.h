/* Insert Coin GB/GBC Edition - secp256k1 for key derivation.
 * Only what BIP32 needs: public key from private key (k*G) and scalar
 * addition mod n. Scalars and public keys are big-endian like Bitcoin. */
#ifndef IC_EC_H
#define IC_EC_H

#include <stdint.h>
#include "ic.h"

/* pub33 = compressed public key of private key k (32 bytes, big-endian).
 * Returns 0 if k is not in [1, n-1]. */
uint8_t ec_pubkey(const uint8_t *k, uint8_t *pub33) IC_BANKED;

/* r = (a + b) mod n, big-endian. Returns 0 if a >= n (BIP32 says skip). */
uint8_t ec_scalar_add(const uint8_t *a, const uint8_t *b, uint8_t *r) IC_BANKED;

/* fixed-bank helper: m * 16^window * G, x||y little-endian (64 bytes) */
void ec_table_fetch(uint8_t window, uint8_t m, uint8_t *out);

#endif
