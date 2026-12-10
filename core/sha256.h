/* Insert Coin GB/GBC Edition - SHA-256 (FIPS 180-4)
 * Portable C: the same file builds into the Game Boy ROM (SDCC/GBDK)
 * and into the PC reference tool, so both run identical code. */
#ifndef IC_SHA256_H
#define IC_SHA256_H

#include <stdint.h>
#include "ic.h"

typedef struct {
    uint32_t h[8];
    uint8_t  buf[64];
    uint8_t  buflen;
    uint32_t bits_lo;   /* message length in bits (low 32)  */
    uint32_t bits_hi;   /* message length in bits (high 32) */
} sha256_ctx;

void sha256_init(sha256_ctx *c) IC_BANKED;
void sha256_update(sha256_ctx *c, const uint8_t *data, uint16_t len) IC_BANKED;
void sha256_final(sha256_ctx *c, uint8_t *out) IC_BANKED;
void sha256(const uint8_t *data, uint16_t len, uint8_t *out) IC_BANKED;

#endif
