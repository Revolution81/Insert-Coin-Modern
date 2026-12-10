/* Insert Coin - Switch Edition: PSBTs. See psbt.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include "psbt.h"
#include "sha256.h"
#include "ripemd160.h"
#include "encode.h"
#include "secp256k1.h"
#include "secp256k1_extrakeys.h"
#include "secp256k1_schnorrsig.h"
#include "plat.h"

#define H HARD
#define MAX_ACCOUNT 999

/* input keys */
#define IN_NON_WITNESS_UTXO 0x00
#define IN_WITNESS_UTXO     0x01
#define IN_PARTIAL_SIG      0x02
#define IN_SIGHASH          0x03
#define IN_REDEEM_SCRIPT    0x04
#define IN_WITNESS_SCRIPT   0x05
#define IN_BIP32            0x06
#define IN_FINAL_SCRIPTSIG  0x07
#define IN_FINAL_WITNESS    0x08
#define IN_TAP_KEY_SIG      0x13
#define IN_TAP_SCRIPT_SIG   0x14
#define IN_TAP_LEAF_SCRIPT  0x15
#define IN_TAP_BIP32        0x16
#define IN_TAP_MERKLE_ROOT  0x18
/* output keys */
#define OUT_BIP32           0x02
#define OUT_TAP_BIP32       0x07
#define OUT_SP_INFO         0x09

typedef struct { uint8_t *key, *val; size_t klen, vlen; } kv;
typedef struct { kv *e; int n, cap; } kvmap;

typedef struct {
    uint8_t txid[32];
    uint32_t vout, seq;
    kvmap m;
    int64_t value;               /* the coin it spends (after describe) */
    uint8_t spk[64];
    size_t spk_len;
    int kind;                    /* KIND_WPKH / KIND_TR */
    uint32_t path[5];
    int sighash;                 /* -1: none given */
} pin;

typedef struct {
    int64_t value;
    uint8_t *spk;
    size_t spk_len;
    kvmap m;
} pout;

struct psbt {
    kvmap g;
    const uint8_t *tx;           /* the unsigned transaction, inside g */
    size_t txlen;
    uint32_t version, locktime;
    pin *in;
    pout *out;
    int nin, nout;
    psbt_summary sum;
    int described;
};

/* ------------------------------------------------------------ helpers */

static void zero(void *p, size_t n) { volatile uint8_t *v = p; while (n--) *v++ = 0; }

static void err_set(char *err, size_t cap, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#include <stdarg.h>
static void err_set(char *err, size_t cap, const char *fmt, ...)
{
    va_list a;
    if (!err || !cap) return;
    va_start(a, fmt);
    vsnprintf(err, cap, fmt, a);
    va_end(a);
}

static void sha_long(sha256_ctx *c, const uint8_t *d, size_t n)
{
    while (n) {
        uint16_t k = n > 32768 ? 32768 : (uint16_t)n;
        sha256_update(c, d, k);
        d += k; n -= k;
    }
}

static void sha(const uint8_t *d, size_t n, uint8_t out[32])
{
    sha256_ctx c;
    sha256_init(&c);
    sha_long(&c, d, n);
    sha256_final(&c, out);
}

static void dsha(const uint8_t *d, size_t n, uint8_t out[32])
{
    sha(d, n, out);
    sha256(out, 32, out);
}

static void tagged_init(sha256_ctx *c, const char *tag)
{
    uint8_t t[32];
    sha256((const uint8_t *)tag, (uint16_t)strlen(tag), t);
    sha256_init(c);
    sha256_update(c, t, 32);
    sha256_update(c, t, 32);
}

static void h160(const uint8_t *in, size_t len, uint8_t out[20])
{
    uint8_t h[32];
    sha(in, len, h);
    ripemd160(h, 32, out);
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static int64_t le64(const uint8_t *p)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = v << 8 | p[i];
    return (int64_t)v;
}

/* a growing byte buffer */
typedef struct { uint8_t *b; size_t n, cap; int oom; } buf;

static void put(buf *o, const void *d, size_t n)
{
    if (o->oom) return;
    if (o->n + n > o->cap) {
        size_t c = o->cap ? o->cap : 256;
        while (c < o->n + n) c *= 2;
        uint8_t *nb = realloc(o->b, c);
        if (!nb) { o->oom = 1; return; }
        o->b = nb; o->cap = c;
    }
    memcpy(o->b + o->n, d, n);
    o->n += n;
}
static void put8(buf *o, uint8_t v) { put(o, &v, 1); }
static void put32(buf *o, uint32_t v) { uint8_t b[4] = { v, v >> 8, v >> 16, v >> 24 }; put(o, b, 4); }
static void put64(buf *o, int64_t v)
{
    uint8_t b[8];
    for (int i = 0; i < 8; i++) b[i] = (uint8_t)((uint64_t)v >> (8 * i));
    put(o, b, 8);
}
static void putcs(buf *o, uint64_t v)
{
    if (v < 0xfd) put8(o, (uint8_t)v);
    else if (v <= 0xffff) { put8(o, 0xfd); put8(o, v & 0xff); put8(o, v >> 8); }
    else if (v <= 0xffffffffu) { put8(o, 0xfe); put32(o, (uint32_t)v); }
    else { put8(o, 0xff); put64(o, (int64_t)v); }
}

/* a reader */
typedef struct { const uint8_t *p; size_t n, i; int bad; } rd;

static const uint8_t *take(rd *r, size_t n)
{
    const uint8_t *q;
    if (r->bad || n > r->n - r->i) { r->bad = 1; return NULL; }
    q = r->p + r->i;
    r->i += n;
    return q;
}
static uint8_t get8(rd *r) { const uint8_t *q = take(r, 1); return q ? q[0] : 0; }
static uint32_t get32(rd *r) { const uint8_t *q = take(r, 4); return q ? le32(q) : 0; }
static int64_t get64(rd *r) { const uint8_t *q = take(r, 8); return q ? le64(q) : 0; }
static uint64_t getcs(rd *r)
{
    uint8_t b = get8(r);
    if (b < 0xfd) return b;
    if (b == 0xfd) { const uint8_t *q = take(r, 2); return q ? (uint64_t)(q[0] | q[1] << 8) : 0; }
    if (b == 0xfe) return get32(r);
    return (uint64_t)get64(r);
}

/* ------------------------------------------------------------ maps */

static int map_add(kvmap *m, const uint8_t *k, size_t kl, const uint8_t *v, size_t vl)
{
    kv *e;
    if (m->n == m->cap) {
        int c = m->cap ? m->cap * 2 : 8;
        kv *ne = realloc(m->e, sizeof(kv) * c);
        if (!ne) return 0;
        m->e = ne; m->cap = c;
    }
    e = &m->e[m->n];
    e->key = malloc(kl ? kl : 1);
    e->val = malloc(vl ? vl : 1);
    if (!e->key || !e->val) { free(e->key); free(e->val); return 0; }
    memcpy(e->key, k, kl); memcpy(e->val, v, vl);
    e->klen = kl; e->vlen = vl;
    m->n++;
    return 1;
}

static kv *map_get(const kvmap *m, const uint8_t *k, size_t kl)
{
    for (int i = 0; i < m->n; i++)
        if (m->e[i].klen == kl && !memcmp(m->e[i].key, k, kl)) return &m->e[i];
    return NULL;
}

static kv *map_type(const kvmap *m, uint8_t type, size_t kl)
{
    for (int i = 0; i < m->n; i++)
        if (m->e[i].klen == kl && m->e[i].key[0] == type) return &m->e[i];
    return NULL;
}

static int map_has_type(const kvmap *m, uint8_t type)
{
    for (int i = 0; i < m->n; i++) if (m->e[i].klen && m->e[i].key[0] == type) return 1;
    return 0;
}

static int map_set(kvmap *m, const uint8_t *k, size_t kl, const uint8_t *v, size_t vl)
{
    kv *e = map_get(m, k, kl);
    if (e) {
        uint8_t *nv = malloc(vl ? vl : 1);
        if (!nv) return 0;
        memcpy(nv, v, vl);
        free(e->val);
        e->val = nv; e->vlen = vl;
        return 1;
    }
    return map_add(m, k, kl, v, vl);
}

static void map_free(kvmap *m)
{
    for (int i = 0; i < m->n; i++) {
        zero(m->e[i].val, m->e[i].vlen);
        free(m->e[i].key); free(m->e[i].val);
    }
    free(m->e);
    memset(m, 0, sizeof(*m));
}

static int read_map(rd *r, kvmap *m)
{
    for (;;) {
        uint64_t kl = getcs(r), vl;
        const uint8_t *k, *v;
        if (r->bad) return 0;
        if (kl == 0) return 1;              /* the separator */
        k = take(r, (size_t)kl);
        vl = getcs(r);
        v = take(r, (size_t)vl);
        if (r->bad) return 0;
        if (map_get(m, k, (size_t)kl)) return 0;   /* the same key twice */
        if (!map_add(m, k, (size_t)kl, v, (size_t)vl)) return 0;
    }
}

static void write_map(buf *o, const kvmap *m)
{
    for (int i = 0; i < m->n; i++) {
        putcs(o, m->e[i].klen); put(o, m->e[i].key, m->e[i].klen);
        putcs(o, m->e[i].vlen); put(o, m->e[i].val, m->e[i].vlen);
    }
    put8(o, 0);
}

/* ------------------------------------------------------------ text forms */

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

char *psbt_base64(const uint8_t *d, size_t n)
{
    char *o = malloc((n + 2) / 3 * 4 + 1), *q = o;
    if (!o) return NULL;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = d[i] << 16 | (i + 1 < n ? d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
        *q++ = B64[v >> 18 & 63];
        *q++ = B64[v >> 12 & 63];
        *q++ = i + 1 < n ? B64[v >> 6 & 63] : '=';
        *q++ = i + 2 < n ? B64[v & 63] : '=';
    }
    *q = 0;
    return o;
}

static uint8_t *unbase64(const uint8_t *s, size_t n, size_t *out)
{
    uint8_t *o = malloc(n / 4 * 3 + 3);
    uint32_t acc = 0;
    int bits = 0, pad = 0;
    size_t k = 0;
    if (!o) return NULL;
    for (size_t i = 0; i < n; i++) {
        const char *p;
        if (isspace(s[i])) continue;
        if (s[i] == '=') { pad++; continue; }
        if (pad || !s[i] || !(p = strchr(B64, s[i]))) { free(o); return NULL; }
        acc = acc << 6 | (uint32_t)(p - B64);
        bits += 6;
        if (bits >= 8) { bits -= 8; o[k++] = (uint8_t)(acc >> bits); }
    }
    *out = k;
    return o;
}

static uint8_t *unhex(const uint8_t *s, size_t n, size_t *out)
{
    uint8_t *o = malloc(n / 2 + 1);
    size_t k = 0;
    int hi = -1;
    if (!o) return NULL;
    for (size_t i = 0; i < n; i++) {
        int v;
        if (isspace(s[i])) continue;
        if (s[i] >= '0' && s[i] <= '9') v = s[i] - '0';
        else if (tolower(s[i]) >= 'a' && tolower(s[i]) <= 'f') v = tolower(s[i]) - 'a' + 10;
        else { free(o); return NULL; }
        if (hi < 0) hi = v; else { o[k++] = (uint8_t)(hi << 4 | v); hi = -1; }
    }
    if (hi >= 0) { free(o); return NULL; }
    *out = k;
    return o;
}

/* ------------------------------------------------------------ transactions */

/* read a transaction (with or without witness). txid: its id; for the
 * unsigned one, no witness and empty scriptSigs are required */
typedef struct {
    uint32_t version, locktime;
    int nin, nout;
    size_t in_at, out_at;        /* offsets of the first input and output */
} txinfo;

static int read_tx(const uint8_t *d, size_t n, int unsigned_tx, txinfo *t, uint8_t txid[32])
{
    rd r = { d, n, 0, 0 };
    int seg = 0;
    size_t body0, body1;
    uint64_t c;
    memset(t, 0, sizeof(*t));
    t->version = get32(&r);
    if (r.i + 2 <= n && d[r.i] == 0 && d[r.i + 1] == 1) {
        if (unsigned_tx) return 0;
        seg = 1;
        r.i += 2;
    }
    body0 = r.i;
    c = getcs(&r);
    if (c == 0 || c > 100000) return 0;
    t->nin = (int)c;
    t->in_at = r.i;
    for (int i = 0; i < t->nin; i++) {
        uint64_t sl;
        take(&r, 36);
        sl = getcs(&r);
        if (unsigned_tx && sl) return 0;
        take(&r, (size_t)sl);
        get32(&r);
        if (r.bad) return 0;
    }
    c = getcs(&r);
    if (c > 100000) return 0;
    t->nout = (int)c;
    t->out_at = r.i;
    for (int i = 0; i < t->nout; i++) {
        get64(&r);
        take(&r, (size_t)getcs(&r));
        if (r.bad) return 0;
    }
    body1 = r.i;
    if (seg) {
        for (int i = 0; i < t->nin; i++) {
            uint64_t items = getcs(&r);
            for (uint64_t j = 0; j < items && !r.bad; j++) take(&r, (size_t)getcs(&r));
        }
    }
    t->locktime = get32(&r);
    if (r.bad || r.i != n) return 0;
    if (txid) {
        sha256_ctx h;
        uint8_t v[4] = { t->version, t->version >> 8, t->version >> 16, t->version >> 24 };
        uint8_t l[4] = { t->locktime, t->locktime >> 8, t->locktime >> 16, t->locktime >> 24 };
        sha256_init(&h);
        sha256_update(&h, v, 4);
        sha_long(&h, d + body0, body1 - body0);
        sha256_update(&h, l, 4);
        sha256_final(&h, txid);
        sha256(txid, 32, txid);
    }
    return 1;
}

/* output i of a transaction already read */
static int tx_output(const uint8_t *d, size_t n, const txinfo *t, int i, int64_t *value,
                     const uint8_t **spk, size_t *spk_len)
{
    rd r = { d, n, t->out_at, 0 };
    for (int k = 0; k <= i; k++) {
        int64_t v = get64(&r);
        uint64_t l = getcs(&r);
        const uint8_t *s = take(&r, (size_t)l);
        if (r.bad) return 0;
        if (k == i) { *value = v; *spk = s; *spk_len = (size_t)l; }
    }
    return 1;
}

/* ------------------------------------------------------------ parse */

void psbt_free(psbt *p)
{
    if (!p) return;
    map_free(&p->g);
    for (int i = 0; i < p->nin; i++) map_free(&p->in[i].m);
    for (int i = 0; i < p->nout; i++) { map_free(&p->out[i].m); free(p->out[i].spk); }
    free(p->in); free(p->out); free(p->sum.outs);
    zero(p, sizeof(*p));
    free(p);
}

psbt *psbt_parse(const uint8_t *data, size_t len, char *err, size_t errcap)
{
    static const uint8_t MAGIC[5] = { 'p', 's', 'b', 't', 0xff };
    uint8_t *own = NULL;
    psbt *p = NULL;
    rd r;
    txinfo t;
    kv *e;
    size_t s = 0;
    if (len > PSBT_MAX_BYTES) { err_set(err, errcap, "too big for a PSBT"); return NULL; }
    while (s < len && isspace(data[s])) s++;
    if (len - s >= 5 && !memcmp(data + s, MAGIC, 5)) {
        /* binary */
    } else if (len - s >= 6 && !memcmp(data + s, "cHNidP", 6)) {
        own = unbase64(data + s, len - s, &len);
        data = own;
    } else if (len - s >= 10 && !strncasecmp((const char *)data + s, "70736274ff", 10)) {
        own = unhex(data + s, len - s, &len);
        data = own;
    } else {
        err_set(err, errcap, "not a PSBT");
        return NULL;
    }
    if (!data) { err_set(err, errcap, "not a PSBT (damaged text)"); return NULL; }
    if (data == own) s = 0;
    r.p = data + s; r.n = len - s; r.i = 0; r.bad = 0;
    if (!take(&r, 5) || memcmp(r.p, MAGIC, 5)) { err_set(err, errcap, "not a PSBT"); goto fail; }
    p = calloc(1, sizeof(*p));
    if (!p) goto oom;
    if (!read_map(&r, &p->g)) { err_set(err, errcap, "unreadable PSBT"); goto fail; }
    if ((e = map_type(&p->g, 0xfb, 1)) && (e->vlen != 4 || le32(e->val) != 0)) {
        err_set(err, errcap, "PSBT version 2 isn't supported yet");
        goto fail;
    }
    e = map_type(&p->g, 0x00, 1);
    if (!e) { err_set(err, errcap, "unreadable PSBT: no transaction"); goto fail; }
    if (!read_tx(e->val, e->vlen, 1, &t, NULL)) {
        err_set(err, errcap, "unreadable PSBT: bad transaction");
        goto fail;
    }
    if (t.nin > PSBT_MAX_IO || t.nout > PSBT_MAX_IO) {
        err_set(err, errcap, "too big: at most %d inputs and %d outputs", PSBT_MAX_IO, PSBT_MAX_IO);
        goto fail;
    }
    p->tx = e->val; p->txlen = e->vlen;
    p->version = t.version; p->locktime = t.locktime;
    p->nin = t.nin; p->nout = t.nout;
    p->in = calloc(p->nin, sizeof(pin));
    p->out = calloc(p->nout ? p->nout : 1, sizeof(pout));
    if (!p->in || !p->out) goto oom;
    {
        rd tr = { p->tx, p->txlen, t.in_at, 0 };
        for (int i = 0; i < p->nin; i++) {
            memcpy(p->in[i].txid, take(&tr, 32), 32);
            p->in[i].vout = get32(&tr);
            getcs(&tr);
            p->in[i].seq = get32(&tr);
            p->in[i].sighash = -1;
        }
        getcs(&tr);                         /* the output count, read above */
        for (int i = 0; i < p->nout; i++) {
            const uint8_t *sp;
            p->out[i].value = get64(&tr);
            p->out[i].spk_len = (size_t)getcs(&tr);
            sp = take(&tr, p->out[i].spk_len);
            if (tr.bad) { err_set(err, errcap, "unreadable PSBT: bad transaction"); goto fail; }
            p->out[i].spk = malloc(p->out[i].spk_len + 1);
            if (!p->out[i].spk) goto oom;
            memcpy(p->out[i].spk, sp, p->out[i].spk_len);
        }
    }
    for (int i = 0; i < p->nin; i++)
        if (!read_map(&r, &p->in[i].m)) { err_set(err, errcap, "unreadable PSBT: input %d", i); goto fail; }
    for (int i = 0; i < p->nout; i++)
        if (!read_map(&r, &p->out[i].m)) { err_set(err, errcap, "unreadable PSBT: output %d", i); goto fail; }
    if (r.i != r.n) { err_set(err, errcap, "unreadable PSBT: extra bytes at the end"); goto fail; }
    if (own) { zero(own, len); free(own); }
    return p;
oom:
    err_set(err, errcap, "out of memory");
fail:
    if (own) { zero(own, len); free(own); }
    psbt_free(p);
    return NULL;
}

uint8_t *psbt_serialize(const psbt *p, size_t *len)
{
    buf o = { 0 };
    put(&o, "psbt\xff", 5);
    write_map(&o, &p->g);
    for (int i = 0; i < p->nin; i++) write_map(&o, &p->in[i].m);
    for (int i = 0; i < p->nout; i++) write_map(&o, &p->out[i].m);
    if (o.oom) { free(o.b); return NULL; }
    *len = o.n;
    return o.b;
}

/* ------------------------------------------------------------ addresses */

void script_address(const uint8_t *spk, size_t n, int mainnet, char *out)
{
    const char *hrp = mainnet ? "bc" : "tb";
    out[0] = 0;
    if (n >= 4 && n <= 42 && (spk[0] == 0 || (spk[0] >= 0x51 && spk[0] <= 0x60)) &&
        spk[1] == n - 2 && spk[1] >= 2) {
        int v = spk[0] ? spk[0] - 0x50 : 0;
        if (v == 0 && n != 22 && n != 34) return;
        segwit_encode(hrp, v, spk + 2, (int)n - 2, out);
    } else if (n == 25 && spk[0] == 0x76 && spk[1] == 0xa9 && spk[2] == 20 && spk[23] == 0x88 &&
               spk[24] == 0xac) {
        uint8_t d[21];
        d[0] = mainnet ? 0x00 : 0x6f;
        memcpy(d + 1, spk + 3, 20);
        base58check(d, 21, out);
    } else if (n == 23 && spk[0] == 0xa9 && spk[1] == 20 && spk[22] == 0x87) {
        uint8_t d[21];
        d[0] = mainnet ? 0x05 : 0xc4;
        memcpy(d + 1, spk + 2, 20);
        base58check(d, 21, out);
    }
}

/* ------------------------------------------------------------ our keys */

static void wpkh_script(const uint8_t pub[33], uint8_t spk[22])
{
    spk[0] = 0; spk[1] = 20;
    h160(pub, 33, spk + 2);
}

static void tap_tweak(const uint8_t x[32], uint8_t t[32])
{
    sha256_ctx h;
    tagged_init(&h, "TapTweak");
    sha256_update(&h, x, 32);
    sha256_final(&h, t);
}

/* BIP86 output key from a compressed key: x-only Q */
static int tr_output(const uint8_t pub[33], uint8_t q[32], uint8_t px[32])
{
    secp256k1_context *ctx = keys_ctx();
    secp256k1_pubkey p, tq;
    secp256k1_xonly_pubkey x, xq;
    uint8_t t[32];
    int parity;
    if (!secp256k1_ec_pubkey_parse(ctx, &p, pub, 33)) return 0;
    if (!secp256k1_xonly_pubkey_from_pubkey(ctx, &x, &parity, &p)) return 0;
    secp256k1_xonly_pubkey_serialize(ctx, px, &x);
    tap_tweak(px, t);
    if (!secp256k1_xonly_pubkey_tweak_add(ctx, &tq, &x, t)) return 0;
    if (!secp256k1_xonly_pubkey_from_pubkey(ctx, &xq, &parity, &tq)) return 0;
    secp256k1_xonly_pubkey_serialize(ctx, q, &xq);
    return 1;
}

static int path_ok(const uint32_t *path, int n, uint32_t purpose, uint32_t coin)
{
    return n == 5 && path[0] == purpose + H && path[1] == coin + H && path[2] >= H &&
           path[2] <= H + MAX_ACCOUNT && (path[3] == 0 || path[3] == 1) && path[4] < H;
}

/* (kind, account, branch, index) if spk is one of this seed's own account
 * scripts, the whole path re-derived (core/signer.py own_branch) */
typedef struct { int kind, acct, branch; uint32_t index; uint32_t path[5]; } owner;

static int own_branch(const kvmap *m, uint8_t bip32_type, uint8_t tap_type, const uint8_t *spk,
                      size_t spk_len, const hdkey *root, uint32_t coin, owner *o)
{
    uint8_t fp[4], pub[33], q[32], px[32], s[22];
    hdkey k;
    hd_fingerprint(root, fp);
    for (int i = 0; i < m->n; i++) {
        const kv *e = &m->e[i];
        uint32_t path[5];
        int n, tap;
        const uint8_t *v = e->val;
        size_t vl = e->vlen;
        if (e->key[0] == bip32_type && e->klen == 34) {
            tap = 0;
        } else if (e->key[0] == tap_type && e->klen == 33) {
            rd r = { e->val, e->vlen, 0, 0 };
            uint64_t leaves = getcs(&r);
            if (r.bad || leaves) continue;            /* script-path keys aren't ours */
            tap = 1;
            v += r.i; vl -= r.i;
        } else {
            continue;
        }
        if (vl < 4 || (vl - 4) % 4 || memcmp(v, fp, 4)) continue;
        n = (int)((vl - 4) / 4);
        if (n != 5) continue;
        for (int j = 0; j < 5; j++) path[j] = le32(v + 4 + 4 * j);
        if (!path_ok(path, n, tap ? 86 : 84, coin)) continue;
        if (!hd_path(root, path, 5, &k)) continue;
        hd_pub33(&k, pub);
        hd_wipe(&k);
        if (!tap) {
            if (memcmp(pub, e->key + 1, 33)) continue;
            wpkh_script(pub, s);
            if (spk_len != 22 || memcmp(spk, s, 22)) continue;
        } else {
            if (!tr_output(pub, q, px) || memcmp(px, e->key + 1, 32)) continue;
            if (spk_len != 34 || spk[0] != 0x51 || spk[1] != 32 || memcmp(spk + 2, q, 32)) continue;
        }
        o->kind = tap ? KIND_TR : KIND_WPKH;
        o->acct = (int)(path[2] - H);
        o->branch = (int)path[3];
        o->index = path[4];
        memcpy(o->path, path, sizeof(path));
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ describe */

int psbt_describe(psbt *p, const hdkey *root, int mainnet, psbt_summary **out, char *err, size_t errcap)
{
    uint32_t coin = mainnet ? 0 : 1;
    psbt_summary *S = &p->sum;
    double vbytes = 10.5;
    int wkind = -1, wacct = -1;
    p->described = 0;
    free(S->outs);
    memset(S, 0, sizeof(*S));
    S->nin = p->nin; S->nout = p->nout;
    for (int i = 0; i < p->nin; i++) {
        pin *in = &p->in[i];
        kv *nwu = map_type(&in->m, IN_NON_WITNESS_UTXO, 1), *wu = map_type(&in->m, IN_WITNESS_UTXO, 1),
           *sh = map_type(&in->m, IN_SIGHASH, 1);
        owner o;
        /* the coin it spends, checked (core/signer.py _spent_coin) */
        if (nwu) {
            txinfo t;
            uint8_t id[32];
            const uint8_t *s = NULL;
            if (!read_tx(nwu->val, nwu->vlen, 0, &t, id) || memcmp(id, in->txid, 32)) {
                err_set(err, errcap, "input %d: its previous transaction doesn't match", i);
                return 0;
            }
            if (in->vout >= (uint32_t)t.nout) {
                err_set(err, errcap, "input %d spends an output that doesn't exist", i);
                return 0;
            }
            if (!tx_output(nwu->val, nwu->vlen, &t, (int)in->vout, &in->value, &s, &in->spk_len) ||
                in->spk_len > sizeof(in->spk)) {
                err_set(err, errcap, "input %d is not from this wallet", i);
                return 0;
            }
            memcpy(in->spk, s, in->spk_len);
            if (wu) {
                rd r = { wu->val, wu->vlen, 0, 0 };
                int64_t v = get64(&r);
                uint64_t l = getcs(&r);
                const uint8_t *ws = take(&r, (size_t)l);
                if (r.bad || v != in->value || l != in->spk_len || memcmp(ws, in->spk, in->spk_len)) {
                    err_set(err, errcap, "input %d: the coin's amount doesn't match its transaction", i);
                    return 0;
                }
            }
        } else if (wu) {
            rd r = { wu->val, wu->vlen, 0, 0 };
            uint64_t l;
            const uint8_t *ws;
            in->value = get64(&r);
            l = getcs(&r);
            ws = take(&r, (size_t)l);
            if (r.bad || r.i != r.n || l > sizeof(in->spk)) {
                err_set(err, errcap, "input %d: damaged coin", i);
                return 0;
            }
            memcpy(in->spk, ws, (size_t)l);
            in->spk_len = (size_t)l;
            if (!(l == 34 && ws[0] == 0x51 && ws[1] == 32)) {
                err_set(err, errcap, "input %d is missing its previous transaction, needed to "
                        "check the fee", i);
                return 0;
            }
        } else {
            err_set(err, errcap, "input %d is missing the coin it spends", i);
            return 0;
        }
        if (in->value < 0 || in->value > 2100000000000000LL) {
            err_set(err, errcap, "input %d: impossible amount", i);
            return 0;
        }
        in->sighash = -1;
        if (sh) {
            uint32_t v = sh->vlen == 4 ? le32(sh->val) : 0xffffffffu;
            if (v != 0 && v != 1) {
                err_set(err, errcap, "input %d asks for an unusual signature type; refusing", i);
                return 0;
            }
            in->sighash = (int)v;
        }
        if (!own_branch(&in->m, IN_BIP32, IN_TAP_BIP32, in->spk, in->spk_len, root, coin, &o)) {
            err_set(err, errcap, "input %d is not from this wallet", i);
            return 0;
        }
        if (map_has_type(&in->m, IN_TAP_MERKLE_ROOT) || map_has_type(&in->m, IN_TAP_LEAF_SCRIPT) ||
            map_has_type(&in->m, IN_REDEEM_SCRIPT) || map_has_type(&in->m, IN_WITNESS_SCRIPT)) {
            err_set(err, errcap, "input %d has scripts this wallet didn't make", i);
            return 0;
        }
        if (map_has_type(&in->m, IN_FINAL_SCRIPTSIG) || map_has_type(&in->m, IN_FINAL_WITNESS)) {
            err_set(err, errcap, "input %d is already signed and finished", i);
            return 0;
        }
        if (o.kind == KIND_WPKH && in->sighash == 0) {
            err_set(err, errcap, "input %d asks for an unusual signature type; refusing", i);
            return 0;
        }
        if (wkind < 0) { wkind = o.kind; wacct = o.acct; }
        else if (wkind != o.kind || wacct != o.acct) {
            err_set(err, errcap, "inputs come from different wallets");
            return 0;
        }
        in->kind = o.kind;
        memcpy(in->path, o.path, sizeof(o.path));
        S->total_in += in->value;
        vbytes += o.kind == KIND_TR ? 57.5 : 68.0;
    }
    S->acct_kind = wkind; S->acct_n = wacct;
    S->outs = calloc(p->nout ? p->nout : 1, sizeof(psbt_outsum));
    if (!S->outs) { err_set(err, errcap, "out of memory"); return 0; }
    {
        int64_t total_out = 0;
        for (int i = 0; i < p->nout; i++) {
            pout *po = &p->out[i];
            psbt_outsum *os = &S->outs[i];
            owner o;
            if (map_has_type(&po->m, OUT_SP_INFO)) {
                err_set(err, errcap, "silent payments aren't supported on the " DEVICE_NAME " yet");
                return 0;
            }
            if (po->value < 0 || po->value > 2100000000000000LL) {
                err_set(err, errcap, "output %d: impossible amount", i);
                return 0;
            }
            os->kind = OUT_SEND;
            /* change only counts as change inside the same account */
            if (own_branch(&po->m, OUT_BIP32, OUT_TAP_BIP32, po->spk, po->spk_len, root, coin, &o) &&
                o.kind == wkind && o.acct == wacct) {
                os->kind = o.branch == 1 ? OUT_CHANGE : OUT_SELF;
                if (o.index > PSBT_FAR_INDEX && S->nwarn < 4)
                    snprintf(S->warnings[S->nwarn++], sizeof(S->warnings[0]),
                             "%s goes to address #%u: your wallet may not show it",
                             o.branch == 1 ? "Change" : "Self", (unsigned)o.index);
            }
            script_address(po->spk, po->spk_len, mainnet, os->addr);
            if (!os->addr[0]) strcpy(os->addr, "(non-standard)");
            os->sats = po->value;
            total_out += po->value;
            vbytes += 9 + (double)po->spk_len;
            if (os->kind == OUT_SEND) S->spend += po->value;
        }
        S->fee = S->total_in - total_out;
    }
    if (S->fee <= 0) { err_set(err, errcap, "fee is zero or negative"); return 0; }
    {
        double rate = S->fee / vbytes;
        if (rate > PSBT_HARD_RATE) {
            err_set(err, errcap, "fee rate %.0f sat/vB is absurd; refusing", rate);
            return 0;
        }
        /* Python's round(x, 1): half to even on the decimal value */
        S->fee_rate = nearbyint(rate * 10) / 10;
        if (rate > PSBT_WARN_RATE && S->nwarn < 4)
            snprintf(S->warnings[S->nwarn++], sizeof(S->warnings[0]), "High fee: %.0f sat/vB", rate);
    }
    if (S->spend && S->fee > S->spend * 0.1 && S->nwarn < 4)
        snprintf(S->warnings[S->nwarn++], sizeof(S->warnings[0]), "Fee is over 10%% of the amount sent");
    sha(p->tx, p->txlen, S->digest);
    p->described = 1;
    *out = S;
    return 1;
}

/* ------------------------------------------------------------ sign */

static void bip143(const psbt *p, int i, const uint8_t pub[33], uint8_t msg[32])
{
    buf a = { 0 }, b = { 0 }, c = { 0 }, pre = { 0 };
    uint8_t hp[32], hs[32], ho[32], pkh[20];
    for (int k = 0; k < p->nin; k++) {
        put(&a, p->in[k].txid, 32); put32(&a, p->in[k].vout);
        put32(&b, p->in[k].seq);
    }
    for (int k = 0; k < p->nout; k++) {
        put64(&c, p->out[k].value); putcs(&c, p->out[k].spk_len); put(&c, p->out[k].spk, p->out[k].spk_len);
    }
    dsha(a.b, a.n, hp); dsha(b.b, b.n, hs); dsha(c.b, c.n, ho);
    h160(pub, 33, pkh);
    put32(&pre, p->version);
    put(&pre, hp, 32); put(&pre, hs, 32);
    put(&pre, p->in[i].txid, 32); put32(&pre, p->in[i].vout);
    put(&pre, "\x19\x76\xa9\x14", 4); put(&pre, pkh, 20); put(&pre, "\x88\xac", 2);
    put64(&pre, p->in[i].value);
    put32(&pre, p->in[i].seq);
    put(&pre, ho, 32);
    put32(&pre, p->locktime);
    put32(&pre, 1);                       /* SIGHASH_ALL */
    dsha(pre.b, pre.n, msg);
    free(a.b); free(b.b); free(c.b); free(pre.b);
}

static void bip341(const psbt *p, int i, uint8_t hash_type, uint8_t msg[32])
{
    buf a = { 0 }, am = { 0 }, sp = { 0 }, sq = { 0 }, o = { 0 };
    uint8_t sha_p[32], sha_a[32], sha_s[32], sha_q[32], sha_o[32], v[4];
    sha256_ctx h;
    for (int k = 0; k < p->nin; k++) {
        put(&a, p->in[k].txid, 32); put32(&a, p->in[k].vout);
        put64(&am, p->in[k].value);
        putcs(&sp, p->in[k].spk_len); put(&sp, p->in[k].spk, p->in[k].spk_len);
        put32(&sq, p->in[k].seq);
    }
    for (int k = 0; k < p->nout; k++) {
        put64(&o, p->out[k].value); putcs(&o, p->out[k].spk_len); put(&o, p->out[k].spk, p->out[k].spk_len);
    }
    sha(a.b, a.n, sha_p); sha(am.b, am.n, sha_a); sha(sp.b, sp.n, sha_s);
    sha(sq.b, sq.n, sha_q); sha(o.b, o.n, sha_o);
    tagged_init(&h, "TapSighash");
    sha256_update(&h, (const uint8_t *)"\x00", 1);       /* epoch */
    sha256_update(&h, &hash_type, 1);
    v[0] = p->version; v[1] = p->version >> 8; v[2] = p->version >> 16; v[3] = p->version >> 24;
    sha256_update(&h, v, 4);
    v[0] = p->locktime; v[1] = p->locktime >> 8; v[2] = p->locktime >> 16; v[3] = p->locktime >> 24;
    sha256_update(&h, v, 4);
    sha256_update(&h, sha_p, 32); sha256_update(&h, sha_a, 32); sha256_update(&h, sha_s, 32);
    sha256_update(&h, sha_q, 32); sha256_update(&h, sha_o, 32);
    sha256_update(&h, (const uint8_t *)"\x00", 1);       /* key path, no annex */
    v[0] = i; v[1] = i >> 8; v[2] = i >> 16; v[3] = i >> 24;
    sha256_update(&h, v, 4);
    sha256_final(&h, msg);
    free(a.b); free(am.b); free(sp.b); free(sq.b); free(o.b);
}

int psbt_sign(psbt *p, const hdkey *root, char *err, size_t errcap)
{
    secp256k1_context *ctx = keys_ctx();
    uint8_t digest[32];
    int signed_n = 0;
    if (!p->described) { err_set(err, errcap, "confirm the transaction first"); return 0; }
    sha(p->tx, p->txlen, digest);
    if (memcmp(digest, p->sum.digest, 32)) {
        err_set(err, errcap, "transaction changed after confirmation");
        return 0;
    }
    for (int i = 0; i < p->nin; i++) {
        pin *in = &p->in[i];
        hdkey k;
        uint8_t pub[33], msg[32];
        if (!hd_path(root, in->path, 5, &k)) continue;
        hd_pub33(&k, pub);
        if (in->kind == KIND_WPKH) {
            secp256k1_ecdsa_signature sig;
            secp256k1_pubkey P;
            uint8_t der[80], key[34];
            size_t dl = sizeof(der) - 1;
            bip143(p, i, pub, msg);
            /* low R, as Bitcoin Core and embit grind for (71-byte signatures) */
            int ok = 0;
            for (uint32_t c = 0; c < 256; c++) {
                uint8_t extra[32] = { 0 }, compact[64];
                extra[0] = c; extra[1] = c >> 8; extra[2] = c >> 16; extra[3] = c >> 24;
                ok = secp256k1_ecdsa_sign(ctx, &sig, msg, k.key + 1, NULL, c ? extra : NULL);
                if (!ok) break;
                secp256k1_ecdsa_signature_serialize_compact(ctx, compact, &sig);
                if (compact[0] < 0x80) break;
            }
            if (ok &&
                secp256k1_ec_pubkey_parse(ctx, &P, pub, 33) &&
                secp256k1_ecdsa_verify(ctx, &sig, msg, &P) &&
                secp256k1_ecdsa_signature_serialize_der(ctx, der, &dl, &sig)) {
                der[dl++] = 1;
                key[0] = IN_PARTIAL_SIG;
                memcpy(key + 1, pub, 33);
                if (map_set(&in->m, key, 34, der, dl)) signed_n++;
            }
        } else {
            secp256k1_keypair kp;
            secp256k1_xonly_pubkey xp;
            uint8_t px[32], t[32], aux[32], sig[65];
            int parity;
            uint8_t ht = in->sighash == 1 ? 1 : 0;
            plat_random(aux, 32);
            bip341(p, i, ht, msg);
            if (secp256k1_keypair_create(ctx, &kp, k.key + 1) &&
                secp256k1_keypair_xonly_pub(ctx, &xp, &parity, &kp) &&
                secp256k1_xonly_pubkey_serialize(ctx, px, &xp) &&
                (tap_tweak(px, t), secp256k1_keypair_xonly_tweak_add(ctx, &kp, t)) &&
                secp256k1_keypair_xonly_pub(ctx, &xp, &parity, &kp) &&
                secp256k1_schnorrsig_sign32(ctx, sig, msg, &kp, aux) &&
                secp256k1_schnorrsig_verify(ctx, sig, msg, 32, &xp)) {
                uint8_t key = IN_TAP_KEY_SIG;
                if (ht) sig[64] = ht;
                if (map_set(&in->m, &key, 1, sig, ht ? 65 : 64)) signed_n++;
            }
            zero(&kp, sizeof(kp));
        }
        hd_wipe(&k);
    }
    if (signed_n < p->nin) err_set(err, errcap, "could not sign every input");
    return signed_n;
}

/* ------------------------------------------------------------ transactions */

int psbt_inputs(const psbt *p) { return p->nin; }

void psbt_outpoint(const psbt *p, int i, uint8_t txid[32], uint32_t *vout)
{
    memcpy(txid, p->in[i].txid, 32);
    *vout = p->in[i].vout;
}

uint8_t *psbt_finalize(const psbt *p, size_t *len, uint8_t txid[32], char *err, size_t errcap)
{
    buf o = { 0 };
    put32(&o, p->version);
    put8(&o, 0); put8(&o, 1);                      /* segwit marker and flag */
    put(&o, p->tx + 4, p->txlen - 8);               /* inputs and outputs */
    for (int i = 0; i < p->nin; i++) {
        const pin *in = &p->in[i];
        kv *ts = map_type(&in->m, IN_TAP_KEY_SIG, 1), *ps = NULL;
        int nps = 0;
        for (int k = 0; k < in->m.n; k++)
            if (in->m.e[k].klen == 34 && in->m.e[k].key[0] == IN_PARTIAL_SIG) { ps = &in->m.e[k]; nps++; }
        if (ts && (ts->vlen == 64 || ts->vlen == 65)) {
            put8(&o, 1); putcs(&o, ts->vlen); put(&o, ts->val, ts->vlen);
        } else if (nps == 1) {
            put8(&o, 2);
            putcs(&o, ps->vlen); put(&o, ps->val, ps->vlen);
            putcs(&o, 33); put(&o, ps->key + 1, 33);
        } else {
            err_set(err, errcap, "signatures missing; couldn't finalize");
            free(o.b);
            return NULL;
        }
    }
    put32(&o, p->locktime);
    if (o.oom) { free(o.b); err_set(err, errcap, "out of memory"); return NULL; }
    dsha(p->tx, p->txlen, txid);
    *len = o.n;
    return o.b;
}

int tx_view_parse(const uint8_t *raw, size_t len, tx_view *v)
{
    txinfo t;
    rd r;
    memset(v, 0, sizeof(*v));
    if (!read_tx(raw, len, 0, &t, v->txid)) return 0;
    v->version = t.version; v->locktime = t.locktime;
    v->nin = t.nin; v->nout = t.nout;
    v->in = calloc((size_t)t.nin, sizeof(tx_in));
    v->out = calloc(t.nout ? (size_t)t.nout : 1, sizeof(tx_out));
    if (!v->in || !v->out) { tx_view_free(v); return 0; }
    r.p = raw; r.n = len; r.i = t.in_at; r.bad = 0;
    for (int i = 0; i < t.nin; i++) {
        memcpy(v->in[i].txid, take(&r, 32), 32);
        v->in[i].vout = get32(&r);
        take(&r, (size_t)getcs(&r));
        v->in[i].seq = get32(&r);
    }
    getcs(&r);
    for (int i = 0; i < t.nout; i++) {
        v->out[i].value = get64(&r);
        v->out[i].spk_len = (size_t)getcs(&r);
        v->out[i].spk = take(&r, v->out[i].spk_len);
    }
    if (r.bad) { tx_view_free(v); return 0; }
    return 1;
}

void tx_view_free(tx_view *v)
{
    free(v->in); free(v->out);
    memset(v, 0, sizeof(*v));
}

void txid_hex(const uint8_t txid[32], char out[65])
{
    static const char HX[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out[2 * i] = HX[txid[31 - i] >> 4];
        out[2 * i + 1] = HX[txid[31 - i] & 15];
    }
    out[64] = 0;
}

int txid_from_hex(const char *hex, uint8_t txid[32])
{
    if (strlen(hex) != 64) return 0;
    for (int i = 0; i < 32; i++) {
        int v = 0;
        for (int k = 0; k < 2; k++) {
            char ch = (char)tolower((unsigned char)hex[2 * i + k]);
            v <<= 4;
            if (ch >= '0' && ch <= '9') v |= ch - '0';
            else if (ch >= 'a' && ch <= 'f') v |= ch - 'a' + 10;
            else return 0;
        }
        txid[31 - i] = (uint8_t)v;
    }
    return 1;
}
