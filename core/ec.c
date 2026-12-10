/* Insert Coin GB/GBC Edition - secp256k1 field and group arithmetic.
 *
 * Field elements are 32 bytes, little-endian, always fully reduced mod p.
 * k*G uses the precomputed table (tools/gen_ectable.py): one mixed
 * Jacobian+affine addition per non-zero 4-bit digit of k, then one
 * inversion. Not constant time: the Game Boy has no attacker sharing it.
 */
#ifdef __SDCC
#pragma bank 255
#endif
#include "ec.h"

typedef uint8_t fe[32];

static const fe P = {
    0x2F,0xFC,0xFF,0xFF,0xFE,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
    0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF };
/* n, big-endian */
static const uint8_t N_BE[32] = {
    0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFE,
    0xBA,0xAE,0xDC,0xE6,0xAF,0x48,0xA0,0x3B,0xBF,0xD2,0x5E,0x8C,0xD0,0x36,0x41,0x41 };

/* ------------------------------------------------------------ field */

static uint8_t ge_p(const uint8_t *a);
static void sub_p(uint8_t *a);

#ifdef __SDCC
/* SM83 assembly multiply/square (tools/gen_fe_asm.py) on fixed RAM. */
#include "fixedram.h"
#include "fe_gb.h"
#define X64 FIX_FE_T

static void load_b(const uint8_t *b)
{
    uint8_t m;
    uint8_t *br = FIX_FE_BR, *bc = FIX_FE_BC;
    for (m = 0; m < 32; m++) {
        uint8_t v = b[31 - m];
        br[m] = v;
        bc[m] = (uint8_t)~v;
    }
}

static void fe_mul256(const uint8_t *a, const uint8_t *b)
{
    ic_copy(FIX_FE_A, a, 32);
    load_b(b);
    fe_mul_core();
}

static void fe_sqr256(const uint8_t *a)
{
    ic_copy(FIX_FE_A, a, 32);
    load_b(a);
    fe_sqr_core();
}
#elif defined(IC_NES)
/* NES: 6502 assembly (tools/gen_fe_6502.py) multiplies and reduces in one go;
 * the result is below 2^256, and one subtraction of p finishes it. */
void fe6_mul(const uint8_t *a, const uint8_t *b, uint8_t *r);
void fe6_sqr(const uint8_t *a, uint8_t *r);
void fe6_wipe(void);
static const uint8_t *mul_a, *mul_b;

static void fe_mul256(const uint8_t *a, const uint8_t *b)
{
    mul_a = a;
    mul_b = b;
}

static void fe_sqr256(const uint8_t *a)
{
    mul_a = a;
    mul_b = 0;
}
#elif defined(IC_MD)
/* Genesis: the 68000 multiplies 16 x 16 -> 32 (MULU.W), so 16-bit limbs. */
static uint8_t X64[64];
static uint16_t T16[32];

static void mul16(const uint8_t *a, const uint8_t *b)
{
    uint16_t A[16], B[16], hi = 0;
    uint32_t lo = 0, p;
    uint8_t i, k;
    for (i = 0; i < 16; i++) {
        A[i] = (uint16_t)(a[i * 2] | (a[i * 2 + 1] << 8));
        B[i] = (uint16_t)(b[i * 2] | (b[i * 2 + 1] << 8));
    }
    for (k = 0; k < 31; k++) {
        uint8_t i0 = k > 15 ? (uint8_t)(k - 15) : 0, i1 = k < 15 ? k : 15;
        const uint16_t *pa = A + i0, *pb = B + (k - i0);
        for (i = i0; i <= i1; i++) {
            p = (uint32_t)*pa++ * *pb--;
            lo += p;
            if (lo < p) hi++;
        }
        T16[k] = (uint16_t)lo;
        lo = (lo >> 16) | ((uint32_t)hi << 16);
        hi = 0;
    }
    T16[31] = (uint16_t)lo;
}

/* r = T16 mod p, using 2^256 = 2^32 + 977 (mod p) */
static void reduce16(uint8_t *r)
{
    uint16_t R[16], V[3];
    uint32_t c = 0;
    uint8_t i;
    for (i = 0; i < 16; i++) {                  /* lo + hi * 977 + (hi << 32) */
        c += (uint32_t)T16[i] + (uint32_t)T16[16 + i] * 977u;
        if (i >= 2) c += T16[14 + i];
        R[i] = (uint16_t)c;
        c >>= 16;
    }
    c += T16[30];                               /* past 2^256: c + T30 + T31 << 16 */
    V[0] = (uint16_t)c;
    c = (c >> 16) + T16[31];
    V[1] = (uint16_t)c;
    V[2] = (uint16_t)(c >> 16);
    while (V[0] | V[1] | V[2]) {                /* fold V * (2^32 + 977) */
        c = 0;
        for (i = 0; i < 16; i++) {
            c += R[i];
            if (i < 3) c += (uint32_t)V[i] * 977u;
            if (i >= 2 && i < 5) c += V[i - 2];
            R[i] = (uint16_t)c;
            c >>= 16;
        }
        V[0] = (uint16_t)c; V[1] = V[2] = 0;
    }
    for (i = 0; i < 16; i++) { r[i * 2] = (uint8_t)R[i]; r[i * 2 + 1] = (uint8_t)(R[i] >> 8); }
    if (ge_p(r)) sub_p(r);
}

static void fe_mul256(const uint8_t *a, const uint8_t *b)
{
    mul16(a, b);
}
#define fe_sqr256(a) fe_mul256(a, a)
#else
/* PC and GBA: 32-bit words, 64-bit products (ARM's UMULL). */
static uint8_t X64[64];
static uint32_t T32[16];

static uint32_t ld32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void st32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* T32 = a * b, product scanning with a 96-bit column accumulator */
static void mul32(const uint8_t *a, const uint8_t *b)
{
    uint32_t A[8], B[8], hi = 0;
    uint64_t lo = 0, p;
    uint8_t i, k;
    for (i = 0; i < 8; i++) { A[i] = ld32(a + i * 4); B[i] = ld32(b + i * 4); }
    for (k = 0; k < 15; k++) {
        uint8_t i0 = k > 7 ? (uint8_t)(k - 7) : 0, i1 = k < 7 ? k : 7;
        for (i = i0; i <= i1; i++) {
            p = (uint64_t)A[i] * B[k - i];
            lo += p;
            if (lo < p) hi++;
        }
        T32[k] = (uint32_t)lo;
        lo = (lo >> 32) | ((uint64_t)hi << 32);
        hi = 0;
    }
    T32[15] = (uint32_t)lo;
}

/* r = T32 mod p, using 2^256 = 2^32 + 977 (mod p) */
static void reduce32(uint8_t *r)
{
    uint32_t R[8];
    uint64_t c = 0, v;
    uint8_t i;
    for (i = 0; i < 8; i++) {                   /* lo + hi * 977 + (hi << 32) */
        c += (uint64_t)T32[i] + (uint64_t)T32[8 + i] * 977u;
        if (i) c += T32[7 + i];
        R[i] = (uint32_t)c;
        c >>= 32;
    }
    c += T32[15];                               /* what spilled past 2^256 */
    while (c) {                                 /* fold again: c * (2^32 + 977) */
        v = c;
        c = (uint64_t)R[0] + v * 977u;
        R[0] = (uint32_t)c; c >>= 32;
        c += (uint64_t)R[1] + v;
        R[1] = (uint32_t)c; c >>= 32;
        for (i = 2; i < 8 && c; i++) {
            c += R[i];
            R[i] = (uint32_t)c;
            c >>= 32;
        }
    }
    for (i = 0; i < 8; i++) st32(r + i * 4, R[i]);
    if (ge_p(r)) sub_p(r);
}

static void fe_mul256(const uint8_t *a, const uint8_t *b)
{
    mul32(a, b);
}
#define fe_sqr256(a) fe_mul256(a, a)
#endif

static uint8_t ge_p(const uint8_t *a)   /* a >= p ? */
{
    int8_t i;
    for (i = 31; i >= 0; i--) {
        if (a[i] != P[i]) return a[i] > P[i];
    }
    return 1;
}

static void sub_p(uint8_t *a)
{
    uint16_t b = 0;
    uint8_t i;
    for (i = 0; i < 32; i++) {
        uint16_t d = (uint16_t)a[i] - P[i] - b;
        a[i] = (uint8_t)d;
        b = (d >> 8) & 1;
    }
}

#ifdef __SDCC
static void reduce_into(uint8_t *r)
{
    fe_reduce_core();
    ic_copy(r, X64, 32);
}
#elif defined(IC_NES)
static void reduce_into(uint8_t *r)
{
    if (mul_b) fe6_mul(mul_a, mul_b, r);
    else fe6_sqr(mul_a, r);
    if (ge_p(r)) sub_p(r);
}
#elif defined(IC_MD)
static void reduce_into(uint8_t *r)
{
    reduce16(r);
}
#else
static void reduce_into(uint8_t *r)
{
    reduce32(r);
}
#endif

static void fe_mul(uint8_t *r, const uint8_t *a, const uint8_t *b)
{
    fe_mul256(a, b);
    reduce_into(r);
}

static void fe_sqr(uint8_t *r, const uint8_t *a)
{
    fe_sqr256(a);
    reduce_into(r);
}

static void fe_add(uint8_t *r, const uint8_t *a, const uint8_t *b)
{
    uint16_t c = 0;
    uint8_t i;
    for (i = 0; i < 32; i++) {
        c += (uint16_t)a[i] + b[i];
        r[i] = (uint8_t)c;
        c >>= 8;
    }
    if (c || ge_p(r)) sub_p(r);
}

static void fe_sub(uint8_t *r, const uint8_t *a, const uint8_t *b)
{
    uint16_t bw = 0;
    uint8_t i;
    for (i = 0; i < 32; i++) {
        uint16_t d = (uint16_t)a[i] - b[i] - bw;
        r[i] = (uint8_t)d;
        bw = (d >> 8) & 1;
    }
    if (bw) {                   /* add p back */
        uint16_t c = 0;
        for (i = 0; i < 32; i++) {
            c += (uint16_t)r[i] + P[i];
            r[i] = (uint8_t)c;
            c >>= 8;
        }
    }
}

static uint8_t fe_is_zero(const uint8_t *a)
{
    uint8_t i, v = 0;
    for (i = 0; i < 32; i++) v |= a[i];
    return v == 0;
}

static void fe_copy(uint8_t *r, const uint8_t *a)
{
    uint8_t i;
    for (i = 0; i < 32; i++) r[i] = a[i];
}

static void fe_sqr_n(uint8_t *r, uint8_t n)
{
    while (n--) fe_sqr(r, r);
}

/* r = a^(p-2) = 1/a, addition chain from libsecp256k1 (255 sqr, 15 mul) */
static fe x2, x3, x11, x22, x44, xt, t1;
static void fe_inv(uint8_t *r, const uint8_t *a)
{
    fe_sqr(x2, a);  fe_mul(x2, x2, a);
    fe_sqr(x3, x2); fe_mul(x3, x3, a);
    fe_copy(xt, x3); fe_sqr_n(xt, 3); fe_mul(xt, xt, x3);        /* x6  */
    fe_sqr_n(xt, 3); fe_mul(xt, xt, x3);                         /* x9  */
    fe_copy(x11, xt); fe_sqr_n(x11, 2); fe_mul(x11, x11, x2);    /* x11 */
    fe_copy(x22, x11); fe_sqr_n(x22, 11); fe_mul(x22, x22, x11); /* x22 */
    fe_copy(x44, x22); fe_sqr_n(x44, 22); fe_mul(x44, x44, x22); /* x44 */
    fe_copy(xt, x44); fe_sqr_n(xt, 44); fe_mul(xt, xt, x44);     /* x88 */
    fe_copy(t1, xt); fe_sqr_n(t1, 88); fe_mul(t1, t1, xt);       /* x176 */
    fe_sqr_n(t1, 44); fe_mul(t1, t1, x44);                       /* x220 */
    fe_sqr_n(t1, 3); fe_mul(t1, t1, x3);                         /* x223 */
    fe_sqr_n(t1, 23); fe_mul(t1, t1, x22);
    fe_sqr_n(t1, 5);  fe_mul(t1, t1, a);
    fe_sqr_n(t1, 3);  fe_mul(t1, t1, x2);
    fe_sqr_n(t1, 2);  fe_mul(r, t1, a);
    ic_wipe(x2, 32); ic_wipe(x3, 32); ic_wipe(x11, 32); ic_wipe(x22, 32);
    ic_wipe(x44, 32); ic_wipe(xt, 32); ic_wipe(t1, 32);
}

/* ------------------------------------------------------------ group */

static fe JX, JY, JZ;          /* accumulator, Jacobian */
static uint8_t jinf;
static fe A, B, C, D, E;       /* temporaries */
static uint8_t Q[64];          /* table point, affine x||y */

static void jdouble(void)
{
    /* dbl-2009-l, a = 0 */
    fe_sqr(A, JX);                       /* A = X^2  */
    fe_sqr(B, JY);                       /* B = Y^2  */
    fe_sqr(C, B);                        /* C = B^2  */
    fe_add(D, JX, B);
    fe_sqr(D, D);
    fe_sub(D, D, A);
    fe_sub(D, D, C);
    fe_add(D, D, D);                     /* D = 2((X+B)^2 - A - C) */
    fe_add(E, A, A);
    fe_add(E, E, A);                     /* E = 3A   */
    fe_mul(JZ, JY, JZ);
    fe_add(JZ, JZ, JZ);                  /* Z3 = 2YZ */
    fe_sqr(A, E);                        /* F = E^2  */
    fe_sub(A, A, D);
    fe_sub(JX, A, D);                    /* X3 = F - 2D */
    fe_sub(B, D, JX);
    fe_mul(B, E, B);
    fe_add(C, C, C); fe_add(C, C, C); fe_add(C, C, C);   /* 8C */
    fe_sub(JY, B, C);                    /* Y3 = E(D - X3) - 8C */
}

/* accumulator += (Q.x, Q.y) */
static void jadd_affine(void)
{
    const uint8_t *qx = Q, *qy = Q + 32;
    if (jinf) {
        fe_copy(JX, qx);
        fe_copy(JY, qy);
        ic_wipe(JZ, 32);
        JZ[0] = 1;
        jinf = 0;
        return;
    }
    /* madd-2007-bl style */
    fe_sqr(A, JZ);                       /* Z1Z1 */
    fe_mul(B, qx, A);                    /* U2 = x2 Z1Z1 */
    fe_mul(A, A, JZ);
    fe_mul(A, qy, A);                    /* S2 = y2 Z1 Z1Z1 */
    fe_sub(B, B, JX);                    /* H = U2 - X1 */
    fe_sub(A, A, JY);                    /* r = S2 - Y1 */
    if (fe_is_zero(B)) {
        if (fe_is_zero(A)) jdouble();
        else jinf = 1;
        return;
    }
    fe_mul(JZ, JZ, B);                   /* Z3 = Z1 H */
    fe_sqr(C, B);                        /* HH */
    fe_mul(D, C, B);                     /* HHH */
    fe_mul(C, JX, C);                    /* V = X1 HH */
    fe_sqr(E, A);                        /* r^2 */
    fe_sub(E, E, D);
    fe_sub(E, E, C);
    fe_sub(JX, E, C);                    /* X3 = r^2 - HHH - 2V */
    fe_sub(C, C, JX);
    fe_mul(C, A, C);                     /* r (V - X3) */
    fe_mul(D, JY, D);                    /* Y1 HHH */
    fe_sub(JY, C, D);
}

static uint8_t scalar_ok(const uint8_t *k)
{
    uint8_t i, nz = 0;
    for (i = 0; i < 32; i++) nz |= k[i];
    if (!nz) return 0;
    for (i = 0; i < 32; i++) {
        if (k[i] != N_BE[i]) return k[i] < N_BE[i];
    }
    return 0;
}

uint8_t ec_pubkey(const uint8_t *k, uint8_t *pub33) IC_BANKED
{
    uint8_t j, m, i;
    if (!scalar_ok(k)) return 0;
    jinf = 1;
    for (j = 0; j < 64; j++) {
        uint8_t byte = k[31 - (j >> 1)];
        m = (j & 1) ? (byte >> 4) : (byte & 15);
        if (m) {
            ec_table_fetch(j, m, Q);
            jadd_affine();
        }
#ifdef IC_NES
        ic_progress(j, 64);
#else
        if ((j & 7) == 7) ic_progress(j, 64);
#endif
    }
    /* to affine: x = X / Z^2, y = Y / Z^3 */
    fe_inv(A, JZ);
    fe_sqr(B, A);
    fe_mul(C, JX, B);                    /* x */
    fe_mul(B, B, A);
    fe_mul(D, JY, B);                    /* y */
    pub33[0] = (uint8_t)(0x02 | (D[0] & 1));
    for (i = 0; i < 32; i++) pub33[1 + i] = C[31 - i];

    ic_wipe(JX, 32); ic_wipe(JY, 32); ic_wipe(JZ, 32);
    ic_wipe(A, 32); ic_wipe(B, 32); ic_wipe(C, 32); ic_wipe(D, 32); ic_wipe(E, 32);
    ic_wipe(Q, 64);
#if defined(IC_MD)
    ic_wipe(X64, 64);
    ic_wipe(T16, sizeof(T16));
#elif defined(IC_NES)
    fe6_wipe();                          /* the assembly's product buffers */
#elif defined(__SDCC)
    ic_wipe(X64, 64);
#else
    ic_wipe(X64, 64);
    ic_wipe(T32, sizeof(T32));
#endif
    return 1;
}

uint8_t ec_scalar_add(const uint8_t *a, const uint8_t *b, uint8_t *r) IC_BANKED
{
    uint16_t c = 0;
    int8_t i;
    uint8_t ge = 1, carry;
    /* a must be < n */
    for (i = 0; i < 32; i++) {
        if (a[i] != N_BE[i]) { if (a[i] > N_BE[i]) return 0; break; }
    }
    if (i == 32) return 0;
    for (i = 31; i >= 0; i--) {
        c += (uint16_t)a[i] + b[i];
        r[i] = (uint8_t)c;
        c >>= 8;
    }
    carry = (uint8_t)c;
    if (!carry) {
        for (i = 0; i < 32; i++) {
            if (r[i] != N_BE[i]) { ge = r[i] > N_BE[i]; break; }
        }
    }
    if (carry || ge) {
        uint16_t bw = 0;
        for (i = 31; i >= 0; i--) {
            uint16_t d = (uint16_t)r[i] - N_BE[i] - bw;
            r[i] = (uint8_t)d;
            bw = (d >> 8) & 1;
        }
    }
    return 1;
}
