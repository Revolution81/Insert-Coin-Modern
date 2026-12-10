/* Insert Coin GB/GBC Edition - Bech32 (BIP173) SegWit v0 addresses and
 * Base58Check (for the zpub). */
#ifdef __SDCC
#pragma bank 255
#endif
#include "encode.h"
#include "sha256.h"

static const char B32[] = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";
static const char B58[] = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
static const uint32_t GEN[5] = { 0x3b6a57b2UL, 0x26508e6dUL, 0x1ea119faUL, 0x3d4233ddUL, 0x2a1462b3UL };

static uint32_t polymod_step(uint32_t chk, uint8_t v)
{
    uint8_t b = (uint8_t)(chk >> 25), i;
    chk = ((chk & 0x1ffffffUL) << 5) ^ v;
    for (i = 0; i < 5; i++) if ((b >> i) & 1) chk ^= GEN[i];
    return chk;
}

/* "bc1q" + 32 data chars + 6 checksum chars = 42 characters */
void segwit_address(const uint8_t *h160, char *out) IC_BANKED
{
    static uint8_t d[39];
    uint32_t chk = 1, acc = 0;
    uint8_t n = 0, bits = 0, i;

    d[n++] = 0;                                  /* witness version 0 */
    for (i = 0; i < 20; i++) {                   /* 8-bit -> 5-bit groups */
        acc = (acc << 8) | h160[i];
        bits += 8;
        while (bits >= 5) { bits -= 5; d[n++] = (uint8_t)((acc >> bits) & 31); }
    }
    if (bits) d[n++] = (uint8_t)((acc << (5 - bits)) & 31);

    /* checksum over hrp "bc": expand = [3,3,0,2,3] */
    chk = polymod_step(chk, 3); chk = polymod_step(chk, 3);
    chk = polymod_step(chk, 0);
    chk = polymod_step(chk, 2); chk = polymod_step(chk, 3);
    for (i = 0; i < n; i++) chk = polymod_step(chk, d[i]);
    for (i = 0; i < 6; i++) chk = polymod_step(chk, 0);
    chk ^= 1;

    out[0] = 'b'; out[1] = 'c'; out[2] = '1';
    for (i = 0; i < n; i++) out[3 + i] = B32[d[i]];
    for (i = 0; i < 6; i++) out[3 + n + i] = B32[(chk >> (5 * (5 - i))) & 31];
    out[3 + n + 6] = 0;
}

/* Base58Check of data (len <= 78). Returns string length. */
uint8_t base58check(const uint8_t *data, uint8_t len, char *out) IC_BANKED
{
    static uint8_t buf[82];
    static uint8_t h[32];
    static uint8_t digits[120];
    uint8_t i, j, n = 0, zeros = 0, total = (uint8_t)(len + 4);

    for (i = 0; i < len; i++) buf[i] = data[i];
    sha256(buf, len, h);
    sha256(h, 32, h);
    for (i = 0; i < 4; i++) buf[len + i] = h[i];

    while (zeros < total && buf[zeros] == 0) zeros++;
    for (i = zeros; i < total; i++) {           /* digits = digits * 256 + byte */
        uint16_t carry = buf[i];
        for (j = 0; j < n; j++) {
            carry += (uint16_t)digits[j] << 8;
            digits[j] = (uint8_t)(carry % 58u);
            carry /= 58u;
        }
        while (carry) { digits[n++] = (uint8_t)(carry % 58u); carry /= 58u; }
    }
    for (i = 0; i < zeros; i++) out[i] = '1';
    for (j = 0; j < n; j++) out[zeros + j] = B58[digits[n - 1 - j]];
    out[zeros + n] = 0;
    ic_wipe(buf, sizeof(buf));
    ic_wipe(digits, sizeof(digits));
    return (uint8_t)(zeros + n);
}
