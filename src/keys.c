/* Insert Coin - Switch Edition: keys and addresses. See keys.h. */
#include <stdio.h>
#include <string.h>
#include "keys.h"
#include "plat.h"
#include "sha256.h"
#include "sha512.h"
#include "ripemd160.h"
#include "encode.h"
#include "secp256k1.h"
#include "secp256k1_extrakeys.h"

static secp256k1_context *ctx;

static void zero(void *p, size_t n)
{
    volatile uint8_t *v = p;
    while (n--) *v++ = 0;
}

void keys_init(void)
{
    uint8_t seed[32];
    if (ctx) return;
    ctx = secp256k1_context_create(SECP256K1_CONTEXT_NONE);
    /* blinding against side channels, from the console's RNG */
    plat_random(seed, 32);
    if (!secp256k1_context_randomize(ctx, seed)) { /* blinding is optional; carry on */ }
    zero(seed, 32);
}

void *keys_ctx(void) { keys_init(); return ctx; }

int network_mainnet(const char *network) { return !strcmp(network, "bitcoin"); }

static void h160(const uint8_t *in, uint8_t len, uint8_t out[20])
{
    uint8_t h[32];
    sha256(in, len, h);
    ripemd160(h, 32, out);
}

void hd_wipe(hdkey *k) { zero(k, sizeof(*k)); }

int hd_from_seed(const uint8_t seed[64], hdkey *out)
{
    static const uint8_t K[] = "Bitcoin seed";
    uint8_t I[64];
    keys_init();
    hmac_sha512(K, 12, seed, 64, I);
    memset(out, 0, sizeof(*out));
    if (!secp256k1_ec_seckey_verify(ctx, I)) { zero(I, 64); return 0; }
    out->key[0] = 0;
    memcpy(out->key + 1, I, 32);
    memcpy(out->chain, I + 32, 32);
    out->priv = 1;
    zero(I, 64);
    return 1;
}

int hd_pub33(const hdkey *k, uint8_t out[33])
{
    secp256k1_pubkey p;
    size_t n = 33;
    keys_init();
    if (!k->priv) { memcpy(out, k->key, 33); return 1; }
    if (!secp256k1_ec_pubkey_create(ctx, &p, k->key + 1)) return 0;
    return secp256k1_ec_pubkey_serialize(ctx, out, &n, &p, SECP256K1_EC_COMPRESSED);
}

void hd_fingerprint(const hdkey *k, uint8_t out[4])
{
    uint8_t pub[33], h[20];
    hd_pub33(k, pub);
    h160(pub, 33, h);
    memcpy(out, h, 4);
}

int hd_child(const hdkey *k, uint32_t i, hdkey *out)
{
    uint8_t data[37], I[64], pub[33];
    hdkey c;
    keys_init();
    if (!hd_pub33(k, pub)) return 0;
    if (i & HARD) {
        if (!k->priv) return 0;                 /* no hardened child from a public key */
        memcpy(data, k->key, 33);
    } else {
        memcpy(data, pub, 33);
    }
    data[33] = (uint8_t)(i >> 24); data[34] = (uint8_t)(i >> 16);
    data[35] = (uint8_t)(i >> 8);  data[36] = (uint8_t)i;
    hmac_sha512(k->chain, 32, data, 37, I);
    memset(&c, 0, sizeof(c));
    if (k->priv) {
        memcpy(c.key + 1, k->key + 1, 32);
        if (!secp256k1_ec_seckey_tweak_add(ctx, c.key + 1, I)) goto bad;
        c.priv = 1;
    } else {
        secp256k1_pubkey p;
        size_t n = 33;
        if (!secp256k1_ec_pubkey_parse(ctx, &p, k->key, 33)) goto bad;
        if (!secp256k1_ec_pubkey_tweak_add(ctx, &p, I)) goto bad;
        secp256k1_ec_pubkey_serialize(ctx, c.key, &n, &p, SECP256K1_EC_COMPRESSED);
    }
    memcpy(c.chain, I + 32, 32);
    c.depth = (uint8_t)(k->depth + 1);
    hd_fingerprint(k, c.parent_fp);
    c.child = i;
    *out = c;
    zero(&c, sizeof(c)); zero(I, 64); zero(data, sizeof(data));
    return 1;
bad:
    zero(&c, sizeof(c)); zero(I, 64); zero(data, sizeof(data));
    return 0;
}

int hd_path(const hdkey *k, const uint32_t *path, int n, hdkey *out)
{
    hdkey a = *k, b;
    for (int i = 0; i < n; i++) {
        if (!hd_child(&a, path[i], &b)) { hd_wipe(&a); return 0; }
        a = b;
        hd_wipe(&b);
    }
    *out = a;
    hd_wipe(&a);
    return 1;
}

int hd_public(const hdkey *k, hdkey *out)
{
    hdkey p = *k;
    if (k->priv && !hd_pub33(k, p.key)) return 0;
    p.priv = 0;
    *out = p;
    zero(&p, sizeof(p));
    return 1;
}

int hd_serialize(const hdkey *k, int mainnet, char *out)
{
    /* xpub 0488B21E, xprv 0488ADE4, tpub 043587CF, tprv 04358394 */
    static const uint8_t V[4][4] = { {0x04, 0x88, 0xB2, 0x1E}, {0x04, 0x88, 0xAD, 0xE4},
                                     {0x04, 0x35, 0x87, 0xCF}, {0x04, 0x35, 0x83, 0x94} };
    uint8_t b[78];
    memcpy(b, V[(mainnet ? 0 : 2) + (k->priv ? 1 : 0)], 4);
    b[4] = k->depth;
    memcpy(b + 5, k->parent_fp, 4);
    b[9] = (uint8_t)(k->child >> 24); b[10] = (uint8_t)(k->child >> 16);
    b[11] = (uint8_t)(k->child >> 8); b[12] = (uint8_t)k->child;
    memcpy(b + 13, k->chain, 32);
    memcpy(b + 45, k->key, 33);
    base58check(b, 78, out);
    zero(b, sizeof(b));
    return 1;
}

void bip39_seed(const char *mnemonic, const char *passphrase, uint8_t out[64])
{
    uint8_t salt[8 + 101];
    size_t pl = strlen(passphrase);
    if (pl > 100) pl = 100;
    memcpy(salt, "mnemonic", 8);
    memcpy(salt + 8, passphrase, pl);
    pbkdf2_sha512((const uint8_t *)mnemonic, (uint16_t)strlen(mnemonic), salt, (uint8_t)(8 + pl), 2048, out);
    zero(salt, sizeof(salt));
}

void account_path(int kind, int n, int mainnet, uint32_t path[3])
{
    path[0] = (kind == KIND_TR ? 86u : 84u) | HARD;
    path[1] = (mainnet ? 0u : 1u) | HARD;
    path[2] = (uint32_t)n | HARD;
}

/* ---------------------------------------------------------------- bech32 */

static uint32_t polymod(const uint8_t *v, int n)
{
    static const uint32_t G[5] = { 0x3b6a57b2, 0x26508e6d, 0x1ea119fa, 0x3d4233dd, 0x2a1462b3 };
    uint32_t c = 1;
    for (int i = 0; i < n; i++) {
        uint8_t b = (uint8_t)(c >> 25);
        c = (c & 0x1ffffff) << 5 ^ v[i];
        for (int k = 0; k < 5; k++) if ((b >> k) & 1) c ^= G[k];
    }
    return c;
}

int segwit_encode(const char *hrp, int version, const uint8_t *prog, int len, char *out)
{
    static const char C[] = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";
    uint8_t v[128];
    int hl = (int)strlen(hrp), n = 0, d = 0, acc = 0, bits = 0;
    uint32_t mod;
    for (int i = 0; i < hl; i++) v[n++] = (uint8_t)(hrp[i] >> 5);
    v[n++] = 0;
    for (int i = 0; i < hl; i++) v[n++] = (uint8_t)(hrp[i] & 31);
    v[n++] = (uint8_t)version;
    d = n;
    for (int i = 0; i < len; i++) {             /* 8 bits -> 5 bits */
        acc = acc << 8 | prog[i];
        bits += 8;
        while (bits >= 5) { bits -= 5; v[n++] = (uint8_t)(acc >> bits & 31); }
    }
    if (bits) v[n++] = (uint8_t)(acc << (5 - bits) & 31);
    for (int i = 0; i < 6; i++) v[n + i] = 0;
    mod = polymod(v, n + 6) ^ (version ? 0x2bc830a3u : 1u);   /* bech32m for v1+ */
    for (int i = 0; i < 6; i++) v[n + i] = (uint8_t)(mod >> (5 * (5 - i)) & 31);
    n += 6;
    {
        int o = 0;
        memcpy(out, hrp, (size_t)hl);
        o = hl;
        out[o++] = '1';
        for (int i = d - 1; i < n; i++) out[o++] = C[v[i]];
        out[o] = 0;
    }
    return 1;
}

void keys_h160(const uint8_t *in, size_t len, uint8_t out[20]) { h160(in, (uint8_t)len, out); }

int keys_tr_output(const uint8_t pub33[33], uint8_t qx[32])
{
    secp256k1_pubkey p, q;
    secp256k1_xonly_pubkey x, xq;
    uint8_t px[32], tag[32], t[32];
    sha256_ctx h;
    int parity;
    keys_init();
    if (!secp256k1_ec_pubkey_parse(ctx, &p, pub33, 33)) return 0;
    if (!secp256k1_xonly_pubkey_from_pubkey(ctx, &x, &parity, &p)) return 0;
    secp256k1_xonly_pubkey_serialize(ctx, px, &x);
    sha256((const uint8_t *)"TapTweak", 8, tag);
    sha256_init(&h);
    sha256_update(&h, tag, 32);
    sha256_update(&h, tag, 32);
    sha256_update(&h, px, 32);
    sha256_final(&h, t);
    if (!secp256k1_xonly_pubkey_tweak_add(ctx, &q, &x, t)) return 0;
    if (!secp256k1_xonly_pubkey_from_pubkey(ctx, &xq, &parity, &q)) return 0;
    secp256k1_xonly_pubkey_serialize(ctx, qx, &xq);
    return 1;
}

int address_of(int kind, const uint8_t pub33[33], int mainnet, char *out)
{
    const char *hrp = mainnet ? "bc" : "tb";
    keys_init();
    if (kind == KIND_WPKH) {
        uint8_t h[20];
        h160(pub33, 33, h);
        return segwit_encode(hrp, 0, h, 20, out);
    } else {
        /* BIP86: Q = P + H_TapTweak(P)G, key path only */
        secp256k1_pubkey p, q;
        secp256k1_xonly_pubkey x, xq;
        uint8_t px[32], tag[32], t[32], qx[32];
        sha256_ctx h;
        int parity;
        if (!secp256k1_ec_pubkey_parse(ctx, &p, pub33, 33)) return 0;
        if (!secp256k1_xonly_pubkey_from_pubkey(ctx, &x, &parity, &p)) return 0;
        secp256k1_xonly_pubkey_serialize(ctx, px, &x);
        sha256((const uint8_t *)"TapTweak", 8, tag);
        sha256_init(&h);
        sha256_update(&h, tag, 32);
        sha256_update(&h, tag, 32);
        sha256_update(&h, px, 32);
        sha256_final(&h, t);
        if (!secp256k1_xonly_pubkey_tweak_add(ctx, &q, &x, t)) return 0;
        if (!secp256k1_xonly_pubkey_from_pubkey(ctx, &xq, &parity, &q)) return 0;
        secp256k1_xonly_pubkey_serialize(ctx, qx, &xq);
        return segwit_encode(hrp, 1, qx, 32, out);
    }
}
