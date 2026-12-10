/* Insert Coin GB/GBC Edition - BIP39 seed -> BIP32 -> BIP84 receive keys.
 *
 *   seed    = PBKDF2-HMAC-SHA512(words, "mnemonic" + passphrase, 2048)
 *   master  = HMAC-SHA512("Bitcoin seed", seed)
 *   account = m/84'/0'/0'          -> zpub
 *   chain   = m/84'/0'/0'/0        -> kept in RAM for receive addresses
 *   address = chain/i  -> P2WPKH "bc1q..."
 *
 * Constants are copied to RAM before being passed to code in other ROM
 * banks: a pointer into this bank is unreadable once another is mapped.
 */
#ifdef __SDCC
#pragma bank 255
#endif
#include "wallet.h"
#include "sha512.h"
#include "ripemd160.h"
#include "ec.h"
#include "encode.h"
#include "bip39.h"
#ifdef __SDCC
#include "fixedram.h"
#endif

uint16_t ic_base, ic_len;

typedef struct { uint8_t k[32]; uint8_t c[32]; } xkey;

static xkey    key;                 /* working key during derivation */
static xkey    master;              /* m, kept only for the lazy fingerprint */
static xkey    k840;                /* m/84'/0', for the zpub parent fingerprint */
static uint8_t have_fps;
static xkey    chain;               /* m/84'/0'/0'/0 */
static uint8_t chain_pub[33];
static uint8_t acct_pub[33];
static uint8_t acct_chaincode[32];
static uint8_t acct_parent_fp[4];
static uint8_t master_fp[4];
static uint8_t opened;

static uint8_t buf[256];            /* sentence, then HMAC messages */
static uint8_t I[64];
static uint8_t pub[33];
static uint8_t h160[20];

/* child key derivation, private -> private (BIP32 CKDpriv).
 * parent_pub must hold the parent's public key for non-hardened indexes. */
static uint8_t ckd(xkey *k, uint8_t i3, uint8_t i2, uint8_t i1, uint8_t i0, const uint8_t *parent_pub)
{
    uint8_t n;
    if (i3 & 0x80) {
        buf[0] = 0;
        for (n = 0; n < 32; n++) buf[1 + n] = k->k[n];
    } else {
        for (n = 0; n < 33; n++) buf[n] = parent_pub[n];
    }
    buf[33] = i3; buf[34] = i2; buf[35] = i1; buf[36] = i0;
    hmac_sha512(k->c, 32, buf, 37, I);
    if (!ec_scalar_add(I, k->k, k->k)) return 0;
    for (n = 0; n < 32; n++) k->c[n] = I[32 + n];
    ic_wipe(I, 64);
    ic_wipe(buf, 37);
    return 1;
}

/* Stage weights out of 1000, by measured time on the Game Boy:
 * the seed (PBKDF2) dominates; each public key is one point multiply. */
static void stage(uint16_t base, uint16_t len)
{
    ic_base = base;
    ic_len = len;
    ic_progress(0, 1);
}

uint8_t wallet_open(const uint16_t *widx, uint8_t nwords, const char *passphrase) IC_BANKED
{
    static uint8_t salt[8 + 100];
    static char word[9];
    uint16_t len = 0;
    uint8_t i, j, slen;

    wallet_wipe();

    /* mnemonic sentence: words joined by single spaces */
    for (i = 0; i < nwords; i++) {
        bip39_word(widx[i], word);
        if (i) buf[len++] = ' ';
        for (j = 0; word[j]; j++) buf[len++] = (uint8_t)word[j];
    }
    ic_wipe(word, sizeof(word));
    salt[0] = 'm'; salt[1] = 'n'; salt[2] = 'e'; salt[3] = 'm';
    salt[4] = 'o'; salt[5] = 'n'; salt[6] = 'i'; salt[7] = 'c';
    for (slen = 8; passphrase[slen - 8] && slen < sizeof(salt); slen++)
        salt[slen] = (uint8_t)passphrase[slen - 8];

    /* the seed: by far the longest step */
    stage(0, 820);
    pbkdf2_sha512(buf, len, salt, slen, 2048, I);
    ic_wipe(buf, sizeof(buf));
    ic_wipe(salt, sizeof(salt));

    /* master key: HMAC("Bitcoin seed", seed) */
    for (i = 0; i < 64; i++) buf[64 + i] = I[i];
    buf[0] = 'B'; buf[1] = 'i'; buf[2] = 't'; buf[3] = 'c'; buf[4] = 'o'; buf[5] = 'i';
    buf[6] = 'n'; buf[7] = ' '; buf[8] = 's'; buf[9] = 'e'; buf[10] = 'e'; buf[11] = 'd';
    hmac_sha512(buf, 12, buf + 64, 64, I);
    ic_wipe(buf, 128);
    for (i = 0; i < 32; i++) { key.k[i] = I[i]; key.c[i] = I[32 + i]; }
    ic_wipe(I, 64);
    master = key;

    /* m/84'/0' (kept for the zpub's parent fingerprint), m/84'/0'/0' = account */
    if (!ckd(&key, 0x80, 0, 0, 84, 0)) goto fail;
    if (!ckd(&key, 0x80, 0, 0, 0, 0)) goto fail;
    k840 = key;
    if (!ckd(&key, 0x80, 0, 0, 0, 0)) goto fail;
    stage(820, 60);
    if (!ec_pubkey(key.k, acct_pub)) goto fail;
    for (i = 0; i < 32; i++) acct_chaincode[i] = key.c[i];

    /* m/84'/0'/0'/0 = receive chain */
    if (!ckd(&key, 0, 0, 0, 0, acct_pub)) goto fail;
    stage(880, 60);
    if (!ec_pubkey(key.k, chain_pub)) goto fail;
    chain = key;
    ic_wipe(&key, sizeof(key));
    stage(940, 60);                 /* the first address comes next */
    opened = 1;
    return 1;
fail:
    wallet_wipe();
    return 0;
}

/* Fingerprints need two more point multiplies; done only when asked. */
uint8_t wallet_need_fps(void) IC_BANKED
{
    return opened && !have_fps;
}

uint8_t wallet_compute_fps(void) IC_BANKED
{
    uint8_t i;
    if (!opened) return 0;
    if (have_fps) return 1;
    stage(0, 500);
    if (!ec_pubkey(master.k, pub)) return 0;
    hash160(pub, 33, h160);
    for (i = 0; i < 4; i++) master_fp[i] = h160[i];
    stage(500, 500);
    if (!ec_pubkey(k840.k, pub)) return 0;
    hash160(pub, 33, h160);
    for (i = 0; i < 4; i++) acct_parent_fp[i] = h160[i];
    ic_wipe(pub, 33);
    ic_wipe(&master, sizeof(master));
    ic_wipe(&k840, sizeof(k840));
    have_fps = 1;
    return 1;
}

uint8_t wallet_address(uint16_t index, char *out) IC_BANKED
{
    if (!opened || index >= 0x8000u) return 0;
    key = chain;
    if (!ckd(&key, 0, 0, (uint8_t)(index >> 8), (uint8_t)index, chain_pub)) {
        ic_wipe(&key, sizeof(key));
        return 0;
    }
    if (!ec_pubkey(key.k, pub)) { ic_wipe(&key, sizeof(key)); return 0; }
    ic_wipe(&key, sizeof(key));
    hash160(pub, 33, h160);
    segwit_address(h160, out);
    return 1;
}

void wallet_zpub(char *out) IC_BANKED
{
    uint8_t i;
    buf[0] = 0x04; buf[1] = 0xB2; buf[2] = 0x47; buf[3] = 0x46;   /* zpub */
    buf[4] = 3;                                                  /* depth */
    for (i = 0; i < 4; i++) buf[5 + i] = acct_parent_fp[i];
    buf[9] = 0x80; buf[10] = 0; buf[11] = 0; buf[12] = 0;        /* 0' */
    for (i = 0; i < 32; i++) buf[13 + i] = acct_chaincode[i];
    for (i = 0; i < 33; i++) buf[45 + i] = acct_pub[i];
    base58check(buf, 78, out);
    ic_wipe(buf, 78);
}

void wallet_fingerprint(uint8_t *out) IC_BANKED
{
    uint8_t i;
    for (i = 0; i < 4; i++) out[i] = master_fp[i];
}

void wallet_wipe(void) IC_BANKED
{
    ic_wipe(&key, sizeof(key));
    ic_wipe(&chain, sizeof(chain));
    ic_wipe(&master, sizeof(master));
    ic_wipe(&k840, sizeof(k840));
    have_fps = 0;
    ic_wipe(chain_pub, 33);
    ic_wipe(acct_pub, 33);
    ic_wipe(acct_chaincode, 32);
    ic_wipe(acct_parent_fp, 4);
    ic_wipe(master_fp, 4);
    ic_wipe(buf, sizeof(buf));
    ic_wipe(I, 64);
    ic_wipe(pub, 33);
    ic_wipe(h160, 20);
#ifdef __SDCC
    /* work RAM used by the assembly: SHA-512 state and schedule, PBKDF2
     * buffers, field-arithmetic operands */
    ic_wipe((void *)FIX_LOW, (uint16_t)(FIX_HIGH - FIX_LOW));
#endif
    opened = 0;
}
