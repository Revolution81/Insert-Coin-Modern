/* Insert Coin GB/GBC Edition - SHA-512, HMAC-SHA512, PBKDF2-HMAC-SHA512. */
#ifndef IC_SHA512_H
#define IC_SHA512_H

#include <stdint.h>
#include "ic.h"

/* State is 8 big-endian 64-bit words stored as bytes (h[0..63]), so the
 * same layout works for the portable C and the SM83 assembly compressor. */
typedef struct {
    uint8_t  h[64];
    uint8_t  buf[128];
    uint8_t  buflen;
    uint16_t blocks;      /* 128-byte blocks compressed so far */
} sha512_ctx;

void sha512_init(sha512_ctx *c) IC_BANKED;
void sha512_update(sha512_ctx *c, const uint8_t *data, uint16_t len) IC_BANKED;
void sha512_final(sha512_ctx *c, uint8_t *out) IC_BANKED;

/* HMAC-SHA512 of msg under key. */
void hmac_sha512(const uint8_t *key, uint16_t klen,
                 const uint8_t *msg, uint16_t mlen, uint8_t *out) IC_BANKED;

/* PBKDF2-HMAC-SHA512 with one 64-byte output block (all BIP39 needs).
 * Reports progress through ic_progress(). */
void pbkdf2_sha512(const uint8_t *pass, uint16_t plen,
                   const uint8_t *salt, uint8_t slen,
                   uint16_t iterations, uint8_t *out) IC_BANKED;

/* One compression: state h (64 bytes) absorbs a 128-byte block. */
void sha512_compress(uint8_t *h, const uint8_t *block);

#endif
