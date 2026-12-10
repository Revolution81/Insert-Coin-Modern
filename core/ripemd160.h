/* Insert Coin GB/GBC Edition - RIPEMD-160 and HASH160. */
#ifndef IC_RIPEMD160_H
#define IC_RIPEMD160_H
#include <stdint.h>
#include "ic.h"
void ripemd160(const uint8_t *msg, uint8_t len, uint8_t *out) IC_BANKED;  /* len <= 119 */
void hash160(const uint8_t *msg, uint8_t len, uint8_t *out) IC_BANKED;    /* RIPEMD160(SHA256(msg)) */
#endif
