/* Insert Coin GB/GBC Edition - BIP39 mnemonic encoding (English). */
#include "bip39.h"
#include "sha256.h"

#ifdef __SDCC
#include <gbdk/platform.h>
#else
#define BANKED
#endif

void wl_lo_get(uint16_t i, char *out) BANKED;
void wl_hi_get(uint16_t i, char *out) BANKED;

void bip39_indices(const uint8_t *entropy, uint8_t words, uint16_t *idx)
{
    uint8_t buf[33];
    uint8_t hash[32];
    uint8_t n = (uint8_t)(words * 4u / 3u);     /* 12, 18, 24 words: 16, 24, 32 bytes */
    uint8_t i, w, b;
    uint16_t bit, v;

    for (i = 0; i < n; i++) buf[i] = entropy[i];
    sha256(buf, n, hash);
    buf[n] = hash[0];              /* checksum: first n/4 bits of SHA-256 */

    for (w = 0; w < words; w++) {
        v = 0;
        bit = (uint16_t)w * 11u;
        for (b = 0; b < 11; b++, bit++) {
            v <<= 1;
            if (buf[bit >> 3] & (0x80u >> (bit & 7u))) v |= 1;
        }
        idx[w] = v;
    }
    ic_wipe(buf, sizeof(buf));
    ic_wipe(hash, sizeof(hash));
}

void bip39_word(uint16_t i, char *out)
{
    if (i < 1024) wl_lo_get(i, out);
    else          wl_hi_get(i, out);
}

/* Compare word i with prefix p[0..n): <0, 0 (word starts with p), >0. */
static int8_t cmp_prefix(uint16_t i, const char *p, uint8_t n)
{
    static char w[9];
    uint8_t k;
    bip39_word(i, w);
    for (k = 0; k < n; k++) {
        if (w[k] != p[k]) return (w[k] < p[k]) ? -1 : 1;   /* w[k] = 0 sorts first */
    }
    return 0;
}

void bip39_range(const char *prefix, uint8_t n, uint16_t *lo, uint16_t *hi)
{
    bip39_range_in(prefix, n, 0, 2048, lo, hi);
}

void bip39_range_in(const char *prefix, uint8_t n, uint16_t a, uint16_t b,
                    uint16_t *lo, uint16_t *hi)
{
    uint16_t m, end = b;
    while (a < b) {                     /* first word >= prefix */
        m = (uint16_t)((a + b) >> 1);
        if (cmp_prefix(m, prefix, n) < 0) a = (uint16_t)(m + 1); else b = m;
    }
    *lo = a;
    b = end;
    while (a < b) {                     /* first word > every prefix match */
        m = (uint16_t)((a + b) >> 1);
        if (cmp_prefix(m, prefix, n) <= 0) a = (uint16_t)(m + 1); else b = m;
    }
    *hi = a;
}

/* Letters that can follow prefix[0..n) within the words lo..hi-1 (which
 * all start with that prefix): valid[c] = 1 for 'a' + c. One fetch per
 * distinct next letter plus a binary search to skip its block. */
void bip39_next_letters(char *prefix, uint8_t n, uint16_t lo, uint16_t hi, uint8_t *valid)
{
    static char w[9];
    uint16_t a, b;
    uint8_t c;
    for (c = 0; c < 26; c++) valid[c] = 0;
    while (lo < hi) {
        bip39_word(lo, w);
        if (!w[n]) { lo++; continue; }          /* the prefix itself is a word */
        c = (uint8_t)(w[n] - 'a');
        valid[c] = 1;
        prefix[n] = w[n];
        bip39_range_in(prefix, (uint8_t)(n + 1), lo, hi, &a, &b);
        lo = b;
    }
    prefix[n] = 0;
}

uint8_t bip39_check(const uint16_t *idx, uint8_t words)
{
    uint8_t buf[33];
    uint8_t hash[32];
    uint8_t n = (uint8_t)(words * 4u / 3u), cs_bits = (uint8_t)(words / 3);
    uint8_t w, b, ok;
    uint16_t bit = 0;

    for (b = 0; b < 33; b++) buf[b] = 0;
    for (w = 0; w < words; w++) {
        for (b = 0; b < 11; b++, bit++) {
            if (idx[w] & (0x400u >> b)) buf[bit >> 3] |= (uint8_t)(0x80u >> (bit & 7u));
        }
    }
    sha256(buf, n, hash);
    ok = (uint8_t)((hash[0] ^ buf[n]) >> (8 - cs_bits)) == 0;
    ic_wipe(buf, sizeof(buf));
    ic_wipe(hash, sizeof(hash));
    return ok;
}
