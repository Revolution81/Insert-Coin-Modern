/* Insert Coin GB/GBC Edition - address and key encodings. */
#ifndef IC_ENCODE_H
#define IC_ENCODE_H
#include <stdint.h>
#include "ic.h"
/* out: 43 bytes ("bc1q..." + zero) */
void segwit_address(const uint8_t *h160, char *out) IC_BANKED;
/* out: up to 112 bytes; returns length */
uint8_t base58check(const uint8_t *data, uint8_t len, char *out) IC_BANKED;
#endif
