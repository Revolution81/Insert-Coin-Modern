/* Insert Coin GB/GBC Edition - RIPEMD-160 and HASH160 (RIPEMD-160 of SHA-256).
 * Portable C, written from the RIPEMD-160 specification (Dobbertin,
 * Bosselaers, Preneel 1996). Only short messages are needed here. */
#ifdef __SDCC
#pragma bank 255
#endif
#include "ripemd160.h"
#include "sha256.h"

static const uint8_t RL[80] = {
    0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15, 7,4,13,1,10,6,15,3,12,0,9,5,2,14,11,8,
    3,10,14,4,9,15,8,1,2,7,0,6,13,11,5,12, 1,9,11,10,0,8,12,4,13,3,7,15,14,5,6,2,
    4,0,5,9,7,12,2,10,14,1,3,8,11,6,15,13 };
static const uint8_t RR[80] = {
    5,14,7,0,9,2,11,4,13,6,15,8,1,10,3,12, 6,11,3,7,0,13,5,10,14,15,8,12,4,9,1,2,
    15,5,1,3,7,14,6,9,11,8,12,2,10,0,4,13, 8,6,4,1,3,11,15,0,5,12,2,13,9,7,10,14,
    12,15,10,4,1,5,8,7,6,2,13,14,0,3,9,11 };
static const uint8_t SL[80] = {
    11,14,15,12,5,8,7,9,11,13,14,15,6,7,9,8, 7,6,8,13,11,9,7,15,7,12,15,9,11,7,13,12,
    11,13,6,7,14,9,13,15,14,8,13,6,5,12,7,5, 11,12,14,15,14,15,9,8,9,14,5,6,8,6,5,12,
    9,15,5,11,6,8,13,12,5,12,13,14,11,8,5,6 };
static const uint8_t SR[80] = {
    8,9,9,11,13,15,15,5,7,7,8,11,14,14,12,6, 9,13,15,7,12,8,9,11,7,7,12,7,6,15,13,11,
    9,7,15,11,8,6,6,14,12,13,5,14,13,13,7,5, 15,5,8,11,14,14,6,14,6,9,12,9,12,5,15,8,
    8,5,12,9,12,5,14,6,8,13,6,5,15,13,11,11 };
static const uint32_t KL[5] = { 0x00000000UL, 0x5A827999UL, 0x6ED9EBA1UL, 0x8F1BBCDCUL, 0xA953FD4EUL };
static const uint32_t KR[5] = { 0x50A28BE6UL, 0x5C4DD124UL, 0x6D703EF3UL, 0x7A6D76E9UL, 0x00000000UL };

#define ROL(x,n) (((x) << (n)) | ((x) >> (32 - (n))))

static uint32_t f(uint8_t j, uint32_t x, uint32_t y, uint32_t z)
{
    switch (j) {
    case 0: return x ^ y ^ z;
    case 1: return (x & y) | (~x & z);
    case 2: return (x | ~y) ^ z;
    case 3: return (x & z) | (y & ~z);
    default: return x ^ (y | ~z);
    }
}

static uint32_t X[16];
static uint32_t H[5];

static void compress(const uint8_t *p)
{
    uint32_t al, bl, cl, dl, el, ar, br, cr, dr, er, t;
    uint8_t j;
    for (j = 0; j < 16; j++, p += 4)
        X[j] = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    al = ar = H[0]; bl = br = H[1]; cl = cr = H[2]; dl = dr = H[3]; el = er = H[4];
    for (j = 0; j < 80; j++) {
        uint8_t r = j >> 4;
        t = al + f(r, bl, cl, dl) + X[RL[j]] + KL[r];
        t = ROL(t, SL[j]) + el;
        al = el; el = dl; dl = ROL(cl, 10); cl = bl; bl = t;
        t = ar + f((uint8_t)(4 - r), br, cr, dr) + X[RR[j]] + KR[r];
        t = ROL(t, SR[j]) + er;
        ar = er; er = dr; dr = ROL(cr, 10); cr = br; br = t;
    }
    t = H[1] + cl + dr;
    H[1] = H[2] + dl + er;
    H[2] = H[3] + el + ar;
    H[3] = H[4] + al + br;
    H[4] = H[0] + bl + cr;
    H[0] = t;
}

/* Messages up to 119 bytes (one or two blocks). */
void ripemd160(const uint8_t *msg, uint8_t len, uint8_t *out) IC_BANKED
{
    static uint8_t buf[128];
    uint16_t bits = (uint16_t)len * 8u;
    uint8_t i, nblk = (len + 9u <= 64u) ? 1 : 2;
    uint8_t end = nblk == 1 ? 64 : 128;

    for (i = 0; i < end; i++) buf[i] = i < len ? msg[i] : 0;
    buf[len] = 0x80;
    buf[end - 8] = (uint8_t)bits;          /* length, little-endian bits */
    buf[end - 7] = (uint8_t)(bits >> 8);

    H[0] = 0x67452301UL; H[1] = 0xEFCDAB89UL; H[2] = 0x98BADCFEUL;
    H[3] = 0x10325476UL; H[4] = 0xC3D2E1F0UL;
    compress(buf);
    if (nblk == 2) compress(buf + 64);
    for (i = 0; i < 20; i++) out[i] = (uint8_t)(H[i >> 2] >> ((i & 3) * 8));
    ic_wipe(buf, sizeof(buf));
    ic_wipe(X, sizeof(X));
}

void hash160(const uint8_t *msg, uint8_t len, uint8_t *out) IC_BANKED
{
    static uint8_t h[32];
    sha256(msg, len, h);
    ripemd160(h, 32, out);
    ic_wipe(h, 32);
}
