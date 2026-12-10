/* Insert Coin GB/GBC Edition - SHA-512 (FIPS 180-4), HMAC (RFC 2104),
 * PBKDF2 (RFC 8018). Portable C; the compression function can be replaced
 * by SM83 assembly on the Game Boy (IC_ASM_SHA512). */
#ifdef __SDCC
#pragma bank 255
#endif
#include "sha512.h"

#ifdef IC_MD
/* 68000 assembly version in md/sha512_68k.s (tools/gen_sha512_68k.py). */
#define IC_ASM_SHA512
#endif
#ifdef IC_NES
/* 6502 assembly version in nes/sha512_6502.s (tools/gen_sha512_6502.py). */
#define IC_ASM_SHA512
#endif

#ifdef __SDCC
/* SM83 assembly version in sha512_gb.c (its own ROM bank). */
#define IC_ASM_SHA512
void sha512_compress_b(uint8_t *h, const uint8_t *block) IC_BANKED;
#define sha512_compress(h, b) sha512_compress_b(h, b)
#include "fixedram.h"
void pbkdf2_iters_b(uint8_t n) IC_BANKED;

/* big-endian 64-bit words <-> little-endian */
static void swap64s(uint8_t *dst, const uint8_t *src)
{
    uint8_t i, j;
    for (i = 0; i < 64; i += 8)
        for (j = 0; j < 8; j++) dst[i + j] = src[i + 7 - j];
}
#endif

static const uint8_t IV[64] = {
    0x6a,0x09,0xe6,0x67,0xf3,0xbc,0xc9,0x08, 0xbb,0x67,0xae,0x85,0x84,0xca,0xa7,0x3b,
    0x3c,0x6e,0xf3,0x72,0xfe,0x94,0xf8,0x2b, 0xa5,0x4f,0xf5,0x3a,0x5f,0x1d,0x36,0xf1,
    0x51,0x0e,0x52,0x7f,0xad,0xe6,0x82,0xd1, 0x9b,0x05,0x68,0x8c,0x2b,0x3e,0x6c,0x1f,
    0x1f,0x83,0xd9,0xab,0xfb,0x41,0xbd,0x6b, 0x5b,0xe0,0xcd,0x19,0x13,0x7e,0x21,0x79
};

#ifndef IC_ASM_SHA512
static const uint64_t K[80] = {
    0x428a2f98d728ae22ULL,0x7137449123ef65cdULL,0xb5c0fbcfec4d3b2fULL,0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL,0x59f111f1b605d019ULL,0x923f82a4af194f9bULL,0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL,0x12835b0145706fbeULL,0x243185be4ee4b28cULL,0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL,0x80deb1fe3b1696b1ULL,0x9bdc06a725c71235ULL,0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL,0xefbe4786384f25e3ULL,0x0fc19dc68b8cd5b5ULL,0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL,0x4a7484aa6ea6e483ULL,0x5cb0a9dcbd41fbd4ULL,0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL,0xa831c66d2db43210ULL,0xb00327c898fb213fULL,0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL,0xd5a79147930aa725ULL,0x06ca6351e003826fULL,0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL,0x2e1b21385c26c926ULL,0x4d2c6dfc5ac42aedULL,0x53380d139d95b3dfULL,
    0x650a73548baf63deULL,0x766a0abb3c77b2a8ULL,0x81c2c92e47edaee6ULL,0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL,0xa81a664bbc423001ULL,0xc24b8b70d0f89791ULL,0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL,0xd69906245565a910ULL,0xf40e35855771202aULL,0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL,0x1e376c085141ab53ULL,0x2748774cdf8eeb99ULL,0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL,0x4ed8aa4ae3418acbULL,0x5b9cca4f7763e373ULL,0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL,0x78a5636f43172f60ULL,0x84c87814a1f0ab72ULL,0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL,0xa4506cebde82bde9ULL,0xbef9a3f7b2c67915ULL,0xc67178f2e372532bULL,
    0xca273eceea26619cULL,0xd186b8c721c0c207ULL,0xeada7dd6cde0eb1eULL,0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL,0x0a637dc5a2c898a6ULL,0x113f9804bef90daeULL,0x1b710b35131c471bULL,
    0x28db77f523047d84ULL,0x32caab7b40c72493ULL,0x3c9ebe0a15c9bebcULL,0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL,0x597f299cfc657e2aULL,0x5fcb6fab3ad6faecULL,0x6c44198c4a475817ULL
};

#define ROR64(x,n) (((x) >> (n)) | ((x) << (64 - (n))))

#if !defined(IC_SWITCH) && !defined(IC_3DS)
static uint64_t W[16];
static uint64_t S[8];
#endif

static uint64_t load64(const uint8_t *p)
{
    uint64_t v = 0;
    uint8_t i;
    for (i = 0; i < 8; i++) v = (v << 8) | p[i];
    return v;
}

static void store64(uint8_t *p, uint64_t v)
{
    int8_t i;
    for (i = 7; i >= 0; i--) { p[i] = (uint8_t)v; v >>= 8; }
}

#if defined(IC_SWITCH) || defined(IC_3DS)
/* The consoles: the 64-bit words kept in locals, 8 rounds unrolled (no
 * moving of the state), about 4x quicker; it makes the unlock's PBKDF2
 * (2048 rounds for the BIP39 seed) a lot shorter. */
#define IC_FAST64
#include <string.h>
#define BSIG0(x) (ROR64(x, 28) ^ ROR64(x, 34) ^ ROR64(x, 39))
#define BSIG1(x) (ROR64(x, 14) ^ ROR64(x, 18) ^ ROR64(x, 41))
#define SSIG0(x) (ROR64(x, 1) ^ ROR64(x, 8) ^ ((x) >> 7))
#define SSIG1(x) (ROR64(x, 19) ^ ROR64(x, 61) ^ ((x) >> 6))
#define RND(a, b, c, d, e, f, g, h, i) do { \
        uint64_t t1_ = h + BSIG1(e) + (g ^ (e & (f ^ g))) + K[i] + w[(i) & 15]; \
        uint64_t t2_ = BSIG0(a) + ((a & b) | (c & (a | b))); \
        d += t1_; h = t1_ + t2_; } while (0)

static void c512(uint64_t st[8], const uint64_t in[16])
{
    uint64_t w[16];
    uint64_t a = st[0], b = st[1], c = st[2], d = st[3], e = st[4], f = st[5], g = st[6], h = st[7];
    int i;
    for (i = 0; i < 16; i++) w[i] = in[i];
    for (i = 0; i < 80; i += 8) {
        if (i >= 16)
            for (int k = 0; k < 8; k++) {
                int j = i + k;
                w[j & 15] += SSIG1(w[(j - 2) & 15]) + w[(j - 7) & 15] + SSIG0(w[(j - 15) & 15]);
            }
        RND(a, b, c, d, e, f, g, h, i);
        RND(h, a, b, c, d, e, f, g, i + 1);
        RND(g, h, a, b, c, d, e, f, i + 2);
        RND(f, g, h, a, b, c, d, e, i + 3);
        RND(e, f, g, h, a, b, c, d, i + 4);
        RND(d, e, f, g, h, a, b, c, i + 5);
        RND(c, d, e, f, g, h, a, b, i + 6);
        RND(b, c, d, e, f, g, h, a, i + 7);
    }
    st[0] += a; st[1] += b; st[2] += c; st[3] += d; st[4] += e; st[5] += f; st[6] += g; st[7] += h;
}

/* c512 leaves its last message words on the stack: run it once more on
 * zeros, which writes over the same place with nothing secret */
static void c512_scrub(void)
{
    uint64_t z[16], st[8];
    memset(z, 0, sizeof(z));
    memset(st, 0, sizeof(st));
    c512(st, z);
}

void sha512_compress(uint8_t *h, const uint8_t *block)
{
    uint64_t st[8], in[16];
    uint8_t i;
    for (i = 0; i < 8; i++) st[i] = load64(h + i * 8);
    for (i = 0; i < 16; i++) in[i] = load64(block + i * 8);
    c512(st, in);
    for (i = 0; i < 8; i++) store64(h + i * 8, st[i]);
    ic_wipe(st, sizeof(st));
    ic_wipe(in, sizeof(in));
    c512_scrub();
}
#else
void sha512_compress(uint8_t *h, const uint8_t *block)
{
    uint64_t t1, t2, w;
    uint8_t i;
    for (i = 0; i < 8; i++) S[i] = load64(h + i * 8);
    for (i = 0; i < 80; i++) {
        if (i < 16) {
            w = load64(block + i * 8);
        } else {
            uint64_t a = W[(i - 2) & 15], b = W[(i - 15) & 15];
            w = (ROR64(a, 19) ^ ROR64(a, 61) ^ (a >> 6)) + W[(i - 7) & 15] +
                (ROR64(b, 1) ^ ROR64(b, 8) ^ (b >> 7)) + W[i & 15];
        }
        W[i & 15] = w;
        t1 = S[7] + (ROR64(S[4], 14) ^ ROR64(S[4], 18) ^ ROR64(S[4], 41)) +
             ((S[4] & S[5]) ^ (~S[4] & S[6])) + K[i] + w;
        t2 = (ROR64(S[0], 28) ^ ROR64(S[0], 34) ^ ROR64(S[0], 39)) +
             ((S[0] & S[1]) ^ (S[0] & S[2]) ^ (S[1] & S[2]));
        S[7] = S[6]; S[6] = S[5]; S[5] = S[4]; S[4] = S[3] + t1;
        S[3] = S[2]; S[2] = S[1]; S[1] = S[0]; S[0] = t1 + t2;
    }
    for (i = 0; i < 8; i++) store64(h + i * 8, load64(h + i * 8) + S[i]);
    ic_wipe(W, sizeof(W));
    ic_wipe(S, sizeof(S));
}
#endif /* IC_FAST64 */
#endif

void sha512_init(sha512_ctx *c) IC_BANKED
{
    ic_copy(c->h, IV, 64);
    c->buflen = 0;
    c->blocks = 0;
}

void sha512_update(sha512_ctx *c, const uint8_t *data, uint16_t len) IC_BANKED
{
    while (len--) {
        c->buf[c->buflen++] = *data++;
        if (c->buflen == 128) {
            sha512_compress(c->h, c->buf);
            c->buflen = 0;
            c->blocks++;
        }
    }
}

void sha512_final(sha512_ctx *c, uint8_t *out) IC_BANKED
{
    uint32_t bits = ((uint32_t)c->blocks * 128u + c->buflen) * 8u;
    uint8_t i;
    c->buf[c->buflen++] = 0x80;
    if (c->buflen > 112) {
        while (c->buflen < 128) c->buf[c->buflen++] = 0;
        sha512_compress(c->h, c->buf);
        c->buflen = 0;
    }
    while (c->buflen < 124) c->buf[c->buflen++] = 0;
    c->buf[124] = (uint8_t)(bits >> 24);
    c->buf[125] = (uint8_t)(bits >> 16);
    c->buf[126] = (uint8_t)(bits >> 8);
    c->buf[127] = (uint8_t)bits;
    sha512_compress(c->h, c->buf);
    for (i = 0; i < 64; i++) out[i] = c->h[i];
    ic_wipe(c, sizeof(*c));
}

/* ---- HMAC ---- */

static sha512_ctx hc;
static uint8_t pad[128];
static uint8_t inner_state[64], outer_state[64];

/* Prepare the ipad / opad states for a key (RFC 2104). */
static void hmac_setup(const uint8_t *key, uint16_t klen)
{
    uint8_t i;
    ic_wipe(pad, 128);
    if (klen > 128) {
        sha512_init(&hc);
        sha512_update(&hc, key, klen);
        sha512_final(&hc, pad);
    } else {
        ic_copy(pad, key, klen);
    }
    for (i = 0; i < 128; i++) pad[i] ^= 0x36;
    ic_copy(inner_state, IV, 64);
    sha512_compress(inner_state, pad);
    for (i = 0; i < 128; i++) pad[i] ^= 0x36 ^ 0x5c;
    ic_copy(outer_state, IV, 64);
    sha512_compress(outer_state, pad);
    ic_wipe(pad, 128);
}

static void hmac_finish(const uint8_t *msg, uint16_t mlen, uint8_t *out)
{
    ic_copy(hc.h, inner_state, 64);
    hc.buflen = 0;
    hc.blocks = 1;
    sha512_update(&hc, msg, mlen);
    sha512_final(&hc, out);
    ic_copy(hc.h, outer_state, 64);
    hc.buflen = 0;
    hc.blocks = 1;
    sha512_update(&hc, out, 64);
    sha512_final(&hc, out);
}

void hmac_sha512(const uint8_t *key, uint16_t klen,
                 const uint8_t *msg, uint16_t mlen, uint8_t *out) IC_BANKED
{
    hmac_setup(key, klen);
    hmac_finish(msg, mlen, out);
    ic_wipe(inner_state, 64);
    ic_wipe(outer_state, 64);
}

/* ---- PBKDF2 ---- */

/* A 64-byte message after a 128-byte key block: one padded block. */
static uint8_t blk[128];
static uint8_t st[64];

static void prep_block(void)
{
    uint8_t i;
    blk[64] = 0x80;
    for (i = 65; i < 126; i++) blk[i] = 0;
    blk[126] = 0x06;   /* (128 + 64) * 8 = 1536 bits = 0x600 */
    blk[127] = 0x00;
}

void pbkdf2_sha512(const uint8_t *pass, uint16_t plen,
                   const uint8_t *salt, uint8_t slen,
                   uint16_t iterations, uint8_t *out) IC_BANKED
{
    static uint8_t msg[72];
    uint16_t it;
    uint8_t i;

    hmac_setup(pass, plen);

    /* U1 = HMAC(P, salt || 00000001) */
    ic_copy(msg, salt, slen);
    msg[slen] = 0; msg[slen + 1] = 0; msg[slen + 2] = 0; msg[slen + 3] = 1;
    hmac_finish(msg, (uint16_t)(slen + 4), blk);
    ic_copy(out, blk, 64);

#ifdef __SDCC
    /* all remaining iterations in assembly, on little-endian copies */
    swap64s(FIX_PB_U, blk);
    swap64s(FIX_PB_T, blk);
    swap64s(FIX_PB_IS, inner_state);
    swap64s(FIX_PB_OS, outer_state);
    i = 0;
    (void)i;
    for (it = 1; it < iterations; ) {
        uint8_t n = (iterations - it) > 16 ? 16 : (uint8_t)(iterations - it);
        pbkdf2_iters_b(n);
        it += n;
        ic_progress(it, iterations);
    }
    swap64s(out, FIX_PB_T);
    ic_wipe(FIX_PB_U, 256);
#elif defined(IC_FAST64)
    {
        /* in words throughout: no bytes in and out of every compression */
        uint64_t is[8], os[8], u[16], t[8], x[8];
        for (i = 0; i < 8; i++) {
            is[i] = load64(inner_state + i * 8);
            os[i] = load64(outer_state + i * 8);
            u[i] = t[i] = load64(blk + i * 8);
        }
        u[8] = 0x8000000000000000ULL;
        for (i = 9; i < 15; i++) u[i] = 0;
        u[15] = (128 + 64) * 8;
        for (it = 1; it < iterations; it++) {
            for (i = 0; i < 8; i++) x[i] = is[i];
            c512(x, u);
            for (i = 0; i < 8; i++) u[i] = x[i];
            for (i = 0; i < 8; i++) x[i] = os[i];
            c512(x, u);
            for (i = 0; i < 8; i++) { u[i] = x[i]; t[i] ^= x[i]; }
            if ((it & 255) == 0) ic_progress(it, iterations);
        }
        for (i = 0; i < 8; i++) store64(out + i * 8, t[i]);
        ic_wipe(is, sizeof(is)); ic_wipe(os, sizeof(os)); ic_wipe(u, sizeof(u));
        ic_wipe(t, sizeof(t)); ic_wipe(x, sizeof(x));
        c512_scrub();
    }
#else
    prep_block();
    for (it = 1; it < iterations; it++) {
        /* inner: state(ipad) absorbs U || padding */
        ic_copy(st, inner_state, 64);
        sha512_compress(st, blk);
        ic_copy(blk, st, 64);
        /* outer */
        ic_copy(st, outer_state, 64);
        sha512_compress(st, blk);
        ic_copy(blk, st, 64);
        for (i = 0; i < 64; i++) out[i] ^= blk[i];
#ifdef IC_NES
        ic_progress(it, iterations);         /* each round is a quarter second here */
#else
        if ((it & 15) == 0) ic_progress(it, iterations);
#endif
    }
#endif
    ic_progress(iterations, iterations);
    ic_wipe(blk, 128);
    ic_wipe(st, 64);
    ic_wipe(msg, sizeof(msg));
    ic_wipe(inner_state, 64);
    ic_wipe(outer_state, 64);
}
