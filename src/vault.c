/* Insert Coin - Switch Edition: the encrypted seed. See vault.h.
 *
 * Follows core/vault.py line for line, including the byte-exact JSON it
 * authenticates (the AES-GCM associated data is json.dumps(head,
 * sort_keys=True) in Python), so vault files move between the Cardputer
 * and the Switch. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "vault.h"
#include "plat.h"
#include "sha256.h"
#include "../third_party/argon2/argon2.h"
#include "../third_party/cjson/cJSON.h"
#include "mbedtls/gcm.h"

#define VERSION 2
#define PAYLOAD_SIZE 512
#define SLOT_SIZE (PAYLOAD_SIZE + 16)
#define B64_SLOT 708                       /* base64 of 528 bytes, + NUL */

static char dir[256];
static uint32_t cost_t = VAULT_T, cost_m = VAULT_M_KIB;
static const uint32_t COST_P = 4;

void vault_set_cost(uint32_t t, uint32_t m_kib) { cost_t = t; cost_m = m_kib; }
void vault_set_dir(const char *d) { snprintf(dir, sizeof(dir), "%s", d); }
const char *vault_dir(void) { return dir[0] ? dir : plat_data_dir(); }

static void path(char *out, size_t n, const char *name) { snprintf(out, n, "%s/%s", vault_dir(), name); }

static void wipe(void *p, size_t n)
{
    volatile uint8_t *v = p;
    while (n--) *v++ = 0;
}

static void rnd(void *out, uint32_t n)
{
    if (!plat_random(out, n)) {
        /* no hardware RNG: refuse to make anything predictable */
        fprintf(stderr, "insert coin: no random numbers\n");
        abort();
    }
}

/* ---------------------------------------------------------------- helpers */

void hmac_sha256(const uint8_t *key, uint32_t klen, const uint8_t *msg, uint32_t mlen, uint8_t out[32])
{
    uint8_t k[64], pad[64], inner[32];
    sha256_ctx c;
    memset(k, 0, sizeof(k));
    if (klen > 64) sha256(key, (uint16_t)klen, k);
    else memcpy(k, key, klen);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    sha256_init(&c);
    sha256_update(&c, pad, 64);
    while (mlen) { uint16_t n = mlen > 32768 ? 32768 : (uint16_t)mlen; sha256_update(&c, msg, n); msg += n; mlen -= n; }
    sha256_final(&c, inner);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    sha256_init(&c);
    sha256_update(&c, pad, 64);
    sha256_update(&c, inner, 32);
    sha256_final(&c, out);
    wipe(k, sizeof(k)); wipe(pad, sizeof(pad)); wipe(inner, sizeof(inner)); wipe(&c, sizeof(c));
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int b64_encode(const uint8_t *in, int n, char *out)
{
    int o = 0;
    for (int i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? (uint32_t)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = B64[v >> 18 & 63];
        out[o++] = B64[v >> 12 & 63];
        out[o++] = i + 1 < n ? B64[v >> 6 & 63] : '=';
        out[o++] = i + 2 < n ? B64[v & 63] : '=';
    }
    out[o] = 0;
    return o;
}

int b64_decode(const char *in, uint8_t *out, int max)
{
    int n = 0, bits = 0;
    uint32_t acc = 0;
    for (; *in && *in != '='; in++) {
        const char *p = strchr(B64, *in);
        if (!p || !*in) return -1;
        acc = acc << 6 | (uint32_t)(p - B64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= max) return -1;
            out[n++] = (uint8_t)(acc >> bits);
        }
    }
    return n;
}

/* a JSON string as Python's json.dumps writes it (ASCII text only) */
static int json_str(char *out, size_t cap, const char *s)
{
    size_t o = 0;
    if (cap < 3) return -1;
    out[o++] = '"';
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (o + 7 >= cap) return -1;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c == '\n') { out[o++] = '\\'; out[o++] = 'n'; }
        else if (c == '\t') { out[o++] = '\\'; out[o++] = 't'; }
        else if (c < 0x20 || c >= 0x7f) o += (size_t)snprintf(out + o, cap - o, "\\u%04x", c);
        else out[o++] = (char)c;
    }
    out[o++] = '"';
    out[o] = 0;
    return (int)o;
}

/* write via a temporary file. FAT can't rename over a file, so the old one is
 * removed first; a .tmp left by a power cut is picked up by read_file(). */
static int write_file(const char *p, const char *data, size_t n)
{
    char tmp[320];
    FILE *f;
    mkdir(vault_dir(), 0700);
    snprintf(tmp, sizeof(tmp), "%s.tmp", p);
    f = fopen(tmp, "wb");
    if (!f) return -1;
    if (fwrite(data, 1, n, f) != n) { fclose(f); return -1; }
    fflush(f);
    fsync(fileno(f));
    fclose(f);
    remove(p);
    return rename(tmp, p);
}

static char *read_file(const char *p, size_t *len)
{
    char tmp[320];
    FILE *f = fopen(p, "rb");
    char *buf;
    long n;
    if (!f) {
        snprintf(tmp, sizeof(tmp), "%s.tmp", p);
        if (!(f = fopen(tmp, "rb"))) return NULL;
        fclose(f);
        rename(tmp, p);                       /* finish an interrupted write */
        if (!(f = fopen(p, "rb"))) return NULL;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 65536) { fclose(f); return NULL; }
    buf = malloc((size_t)n + 1);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(buf); return NULL; }
    fclose(f);
    buf[n] = 0;
    if (len) *len = (size_t)n;
    return buf;
}

static int file_exists(const char *p)
{
    char tmp[320];
    struct stat st;
    snprintf(tmp, sizeof(tmp), "%s.tmp", p);
    return stat(p, &st) == 0 || stat(tmp, &st) == 0;
}

/* ---------------------------------------------------------------- the body */

typedef struct {
    int v, max_tries, pp_stored, se;
    /* tied to a console: "se": {"kind": "3ds" or "switch", "parts": ..., "serial": kind, "tag": ..}
     * (the Cardputer reads any "se" as a secure chip it doesn't have, and
     * stops before counting a try: it can't open these, and won't wipe them) */
    int bound;
    char kind[8], parts[32], tag[8];    /* kind: "3ds" or "switch" */
    char network[16];
    uint32_t t, m, p;
    char salt[32];                         /* base64 */
    char nonce[2][24], ct[2][B64_SLOT];
    char w[48], g[48];
    int has_g;
} body_t;

static int read_body(body_t *b)
{
    char p[300];
    char *raw;
    cJSON *j, *kdf, *slots, *x;
    int ok = 0;
    path(p, sizeof(p), "seed.vault");
    if (!(raw = read_file(p, NULL))) return 0;
    j = cJSON_Parse(raw);
    free(raw);
    if (!j) return 0;
    memset(b, 0, sizeof(*b));
    kdf = cJSON_GetObjectItem(j, "kdf");
    slots = cJSON_GetObjectItem(j, "slots");
    if (!cJSON_IsObject(kdf) || cJSON_GetArraySize(slots) != 2) goto out;
    if (!cJSON_IsNumber(x = cJSON_GetObjectItem(j, "v"))) goto out;
    b->v = x->valueint;
    if (!cJSON_IsNumber(x = cJSON_GetObjectItem(j, "max_tries"))) goto out;
    b->max_tries = x->valueint;
    if (!cJSON_IsString(x = cJSON_GetObjectItem(j, "network"))) goto out;
    snprintf(b->network, sizeof(b->network), "%s", x->valuestring);
    b->pp_stored = cJSON_IsTrue(cJSON_GetObjectItem(j, "pp_stored"));
    b->se = cJSON_GetObjectItem(j, "se") != NULL && !cJSON_IsNull(cJSON_GetObjectItem(j, "se"));
    if (b->se) {
        cJSON *se = cJSON_GetObjectItem(j, "se"), *k = cJSON_GetObjectItem(se, "kind");
        if (cJSON_IsString(k) && (!strcmp(k->valuestring, "3ds") || !strcmp(k->valuestring, "switch"))) {
            cJSON *pa = cJSON_GetObjectItem(se, "parts"), *tg = cJSON_GetObjectItem(se, "tag");
            if (!cJSON_IsString(pa) || !cJSON_IsString(tg)) goto out;
            b->bound = 1;
            b->se = 0;
            snprintf(b->kind, sizeof(b->kind), "%s", k->valuestring);
            snprintf(b->parts, sizeof(b->parts), "%s", pa->valuestring);
            snprintf(b->tag, sizeof(b->tag), "%s", tg->valuestring);
        }
    }
    if (!cJSON_IsString(x = cJSON_GetObjectItem(kdf, "alg")) || strcmp(x->valuestring, "argon2id")) goto out;
    b->t = (uint32_t)cJSON_GetObjectItem(kdf, "t")->valueint;
    b->m = (uint32_t)cJSON_GetObjectItem(kdf, "m")->valueint;
    b->p = (uint32_t)cJSON_GetObjectItem(kdf, "p")->valueint;
    if (!cJSON_IsString(x = cJSON_GetObjectItem(kdf, "salt"))) goto out;
    snprintf(b->salt, sizeof(b->salt), "%s", x->valuestring);
    for (int i = 0; i < 2; i++) {
        cJSON *s = cJSON_GetArrayItem(slots, i), *n = cJSON_GetObjectItem(s, "nonce"), *c = cJSON_GetObjectItem(s, "ct");
        if (!cJSON_IsString(n) || !cJSON_IsString(c) || strlen(c->valuestring) >= B64_SLOT) goto out;
        snprintf(b->nonce[i], sizeof(b->nonce[i]), "%s", n->valuestring);
        snprintf(b->ct[i], sizeof(b->ct[i]), "%s", c->valuestring);
    }
    if (cJSON_IsString(x = cJSON_GetObjectItem(j, "w"))) snprintf(b->w, sizeof(b->w), "%s", x->valuestring);
    if (cJSON_IsString(x = cJSON_GetObjectItem(j, "g"))) { snprintf(b->g, sizeof(b->g), "%s", x->valuestring); b->has_g = 1; }
    ok = 1;
out:
    cJSON_Delete(j);
    return ok;
}

/* the "se" member for a vault tied to a 3DS, sorted as json.dumps does */
static const char *se_json(const body_t *b)
{
    static char s[128];
    if (!b->bound) return "";
    snprintf(s, sizeof(s), ", \"se\": {\"kind\": \"%s\", \"parts\": \"%s\", \"serial\": \"%s\", \"tag\": \"%s\"}",
             b->kind, b->parts, b->kind, b->tag);
    return s;
}

static int write_body(const body_t *b)
{
    char out[4096], p[300];
    int n = snprintf(out, sizeof(out),
        "{\"v\": %d, \"network\": \"%s\", \"max_tries\": %d, \"pp_stored\": %s, "
        "\"kdf\": {\"alg\": \"argon2id\", \"t\": %u, \"m\": %u, \"p\": %u, \"salt\": \"%s\"}, "
        "\"slots\": [{\"nonce\": \"%s\", \"ct\": \"%s\"}, {\"nonce\": \"%s\", \"ct\": \"%s\"}], "
        "\"w\": \"%s\", \"g\": \"%s\"%s}",
        b->v, b->network, b->max_tries, b->pp_stored ? "true" : "false",
        (unsigned)b->t, (unsigned)b->m, (unsigned)b->p, b->salt,
        b->nonce[0], b->ct[0], b->nonce[1], b->ct[1], b->w, b->g, se_json(b));
    path(p, sizeof(p), "seed.vault");
    return n > 0 && n < (int)sizeof(out) && write_file(p, out, (size_t)n) == 0;
}

static void random_slot(body_t *b, int i)
{
    uint8_t buf[SLOT_SIZE];
    rnd(buf, 12);
    b64_encode(buf, 12, b->nonce[i]);
    rnd(buf, SLOT_SIZE);
    b64_encode(buf, SLOT_SIZE, b->ct[i]);
}

static void random_tag(char *out)
{
    uint8_t t[32];
    rnd(t, 32);
    b64_encode(t, 32, out);
}

/* ---------------------------------------------------------------- tries */

static int tries(void)
{
    char p[300], *raw;
    cJSON *j;
    int n = 0;
    path(p, sizeof(p), "tries.json");
    if (!(raw = read_file(p, NULL))) return 0;
    if ((j = cJSON_Parse(raw))) {
        cJSON *f = cJSON_GetObjectItem(j, "failed");
        if (cJSON_IsNumber(f)) n = f->valueint;
        cJSON_Delete(j);
    }
    free(raw);
    return n;
}

static void set_tries(int n)
{
    char p[300], s[32];
    int len = snprintf(s, sizeof(s), "{\"failed\": %d}", n);
    path(p, sizeof(p), "tries.json");
    write_file(p, s, (size_t)len);
}

/* ---------------------------------------------------------------- crypto */

/* Tied to the console (3DS or Switch): the PIN's Argon2 key is mixed with the console's own
 * secret, so a copy of the SD card can't be guessed at on a PC (every guess
 * needs the console's secret too), and it opens only on that 3DS. The
 * vault keeps one byte of a check on the secret ("tag"): enough to tell
 * "another 3DS" from a wrong PIN without counting a try, too little to
 * help guess the secret. */
uint32_t vault_last_kdf_ms, vault_last_kdf_kib, vault_last_kdf_t;     /* how long the last Argon2 took (SETUP › ABOUT) */

static const char BIND_LABEL[] = "insert-coin-3ds-bind-v1";

static void console_tag(const uint8_t ck[32], char out[8])
{
    uint8_t t[32];
    hmac_sha256(ck, 32, (const uint8_t *)"insert-coin-3ds-console-check", 29, t);
    snprintf(out, 8, "%02x", t[0]);
    wipe(t, sizeof(t));
}

/* 1: the secret is readable here and its tag matches */
static int console_ok(const body_t *b)
{
    uint8_t ck[32];
    char tag[8];
    int ok;
    if (strcmp(b->kind, CONSOLE_KIND) || !plat_console_key(b->parts, ck, NULL, 0)) return 0;
    console_tag(ck, tag);
    wipe(ck, sizeof(ck));
    ok = !strcmp(tag, b->tag);
    return ok;
}

static int derive(const char *pin, const body_t *b, uint8_t key[32])
{
    uint8_t salt[32];
    int sl = b64_decode(b->salt, salt, sizeof(salt));
    int r;
    if (sl <= 0) return 0;
    {
        uint64_t t0 = plat_real_ticks();
        r = argon2id_hash_raw(b->t, b->m, b->p, pin, strlen(pin), salt, (size_t)sl, key, 32);
        vault_last_kdf_ms = (uint32_t)((plat_real_ticks() - t0) / (PLAT_HZ / 1000));
        vault_last_kdf_kib = b->m;
        vault_last_kdf_t = b->t;
    }
    if (r != ARGON2_OK) return 0;
    if (b->bound) {
        uint8_t ck[32], msg[sizeof(BIND_LABEL) - 1 + 32];
        if (!plat_console_key(b->parts, ck, NULL, 0)) { wipe(key, 32); return 0; }
        memcpy(msg, BIND_LABEL, sizeof(BIND_LABEL) - 1);
        memcpy(msg + sizeof(BIND_LABEL) - 1, ck, 32);
        hmac_sha256(key, 32, msg, sizeof(msg), key);
        wipe(ck, sizeof(ck));
        wipe(msg, sizeof(msg));
    }
    return 1;
}

static int kdf_fits(uint32_t m_kib)
{
    uint32_t lim = plat_kdf_max_kib();
    void *probe;
    if (lim && m_kib > lim) return 0;
    probe = malloc((size_t)m_kib * 1024u);       /* what Argon2 will ask for */
    if (!probe) return 0;
    free(probe);
    return 1;
}

/* the console a vault is tied to ("3ds", "switch"), "" if none */
const char *vault_bound_kind(void)
{
    static body_t b;
    if (!read_body(&b) || !b.bound) return "";
    return b.kind;
}

uint32_t vault_needs_kib(void)
{
    body_t b;
    return read_body(&b) ? b.m : 0;
}

static int aad(const body_t *b, int slot, char *out, size_t cap)
{
    /* json.dumps({...}, sort_keys=True); "se" in it when there is one, so
     * the tie can't be taken off the file */
    return snprintf(out, cap, "{\"max_tries\": %d, \"network\": \"%s\", \"pp_stored\": %s, "
                    "\"salt\": \"%s\"%s, \"slot\": %d, \"v\": %d}",
                    b->max_tries, b->network, b->pp_stored ? "true" : "false", b->salt, se_json(b), slot, b->v);
}

typedef struct {
    char m[VAULT_SECRET_MAX + 1], pp[VAULT_PP_MAX + 1];
    int pp_null, decoy, erase_real, has_erase, duress, wipe;
    char game[12];
} payload_t;

static int pack(const payload_t *p, uint8_t out[PAYLOAD_SIZE])
{
    char js[PAYLOAD_SIZE], m[VAULT_SECRET_MAX * 2 + 8], pp[VAULT_PP_MAX * 6 + 8];
    int n;
    if (json_str(m, sizeof(m), p->m) < 0) return 0;
    if (p->pp_null) strcpy(pp, "null");
    else if (json_str(pp, sizeof(pp), p->pp) < 0) return 0;
    n = snprintf(js, sizeof(js), "{\"m\": %s, \"pp\": %s, \"kind\": \"%s\"%s%s%s%s%s%s}",
                 m, pp, p->decoy ? "decoy" : "real",
                 p->has_erase ? (p->erase_real ? ", \"erase_real\": true" : ", \"erase_real\": false") : "",
                 p->duress ? ", \"duress\": true" : "", p->wipe ? ", \"wipe\": true" : "",
                 p->game[0] ? ", \"game\": \"" : "", p->game[0] ? p->game : "", p->game[0] ? "\"" : "");
    wipe(m, sizeof(m));
    wipe(pp, sizeof(pp));
    if (n < 0 || n > PAYLOAD_SIZE - 2) { wipe(js, sizeof(js)); return 0; }
    out[0] = (uint8_t)(n >> 8);
    out[1] = (uint8_t)n;
    memcpy(out + 2, js, (size_t)n);
    rnd(out + 2 + n, (uint32_t)(PAYLOAD_SIZE - 2 - n));
    wipe(js, sizeof(js));
    return 1;
}

static int unpack(const uint8_t *blob, payload_t *p)
{
    char js[PAYLOAD_SIZE];
    int n = blob[0] << 8 | blob[1], ok = 0;
    cJSON *j, *x;
    if (n > PAYLOAD_SIZE - 2) return 0;
    memcpy(js, blob + 2, (size_t)n);
    js[n] = 0;
    memset(p, 0, sizeof(*p));
    if ((j = cJSON_Parse(js))) {
        if (cJSON_IsString(x = cJSON_GetObjectItem(j, "m"))) {
            snprintf(p->m, sizeof(p->m), "%s", x->valuestring);
            x = cJSON_GetObjectItem(j, "pp");
            if (cJSON_IsString(x)) snprintf(p->pp, sizeof(p->pp), "%s", x->valuestring);
            else p->pp_null = 1;
            x = cJSON_GetObjectItem(j, "kind");
            p->decoy = cJSON_IsString(x) && !strcmp(x->valuestring, "decoy");
            x = cJSON_GetObjectItem(j, "erase_real");
            p->has_erase = x != NULL;
            p->erase_real = cJSON_IsTrue(x);
            p->duress = cJSON_IsTrue(cJSON_GetObjectItem(j, "duress"));
            p->wipe = cJSON_IsTrue(cJSON_GetObjectItem(j, "wipe"));
            x = cJSON_GetObjectItem(j, "game");
            if (cJSON_IsString(x) && (!strcmp(x->valuestring, "game") || !strcmp(x->valuestring, "game+wipe")))
                snprintf(p->game, sizeof(p->game), "%s", x->valuestring);
            ok = 1;
        }
        /* cJSON keeps copies of the strings: overwrite them before freeing */
        for (cJSON *c = j->child; c; c = c->next)
            if (cJSON_IsString(c) && c->valuestring) wipe(c->valuestring, strlen(c->valuestring));
        cJSON_Delete(j);
    }
    wipe(js, sizeof(js));
    return ok;
}

static int seal(const uint8_t key[32], body_t *b, int slot, const payload_t *p)
{
    uint8_t iv[12], plain[PAYLOAD_SIZE], ct[SLOT_SIZE];
    char a[256];
    int alen = aad(b, slot, a, sizeof(a)), ok;
    mbedtls_gcm_context g;
    if (!pack(p, plain)) return 0;
    rnd(iv, 12);
    mbedtls_gcm_init(&g);
    ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
         mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, PAYLOAD_SIZE, iv, 12, (const uint8_t *)a, (size_t)alen,
                                   plain, ct, 16, ct + PAYLOAD_SIZE) == 0;
    mbedtls_gcm_free(&g);
    wipe(plain, sizeof(plain));
    if (!ok) return 0;
    b64_encode(iv, 12, b->nonce[slot]);
    b64_encode(ct, SLOT_SIZE, b->ct[slot]);
    return 1;
}

static int open_slot(const uint8_t key[32], const body_t *b, int slot, payload_t *p)
{
    uint8_t iv[16], ct[SLOT_SIZE + 4], plain[PAYLOAD_SIZE];
    char a[256];
    int alen = aad(b, slot, a, sizeof(a)), ok;
    mbedtls_gcm_context g;
    if (b64_decode(b->nonce[slot], iv, sizeof(iv)) != 12) return 0;
    if (b64_decode(b->ct[slot], ct, sizeof(ct)) != SLOT_SIZE) return 0;
    mbedtls_gcm_init(&g);
    ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
         mbedtls_gcm_auth_decrypt(&g, PAYLOAD_SIZE, iv, 12, (const uint8_t *)a, (size_t)alen,
                                  ct + PAYLOAD_SIZE, 16, ct, plain) == 0;
    mbedtls_gcm_free(&g);
    ok = ok && unpack(plain, p);
    wipe(plain, sizeof(plain));
    return ok;
}

static void wipe_tag(const uint8_t key[32], uint8_t out[32])
{
    static const char M[] = "insert-coin-wipe-pin-v1";
    hmac_sha256(key, 32, (const uint8_t *)M, sizeof(M) - 1, out);
}

static void game_tag(const uint8_t key[32], const char *mode, uint8_t out[32])
{
    char m[64];
    int n = snprintf(m, sizeof(m), "insert-coin-game-pin-v1:%s", mode);
    hmac_sha256(key, 32, (const uint8_t *)m, (uint32_t)n, out);
}

static int ct_eq(const uint8_t *a, const uint8_t *b, int n)
{
    uint8_t d = 0;
    for (int i = 0; i < n; i++) d |= a[i] ^ b[i];
    return d == 0;
}

/* "game", "game+wipe" or NULL; both tags always computed (same time either way) */
static const char *game_mode(const uint8_t key[32], const body_t *b)
{
    static const char *const MODES[2] = { "game", "game+wipe" };
    uint8_t tag[32], t[32];
    const char *found = NULL;
    if (!b->has_g || b64_decode(b->g, tag, 32) != 32) rnd(tag, 32);
    for (int i = 0; i < 2; i++) {
        game_tag(key, MODES[i], t);
        if (ct_eq(t, tag, 32) && !found) found = MODES[i];
    }
    return b->has_g ? found : NULL;
}

static int is_wipe(const uint8_t key[32], const body_t *b)
{
    uint8_t tag[32], t[32];
    if (!b->w[0] || b64_decode(b->w, tag, 32) != 32) return 0;
    wipe_tag(key, t);
    return ct_eq(t, tag, 32);
}

/* both slots, always: the same time whichever opens */
static int try_key(const uint8_t key[32], const body_t *b, payload_t *out)
{
    payload_t p;
    int found = -1;
    for (int s = 0; s < 2; s++)
        if (open_slot(key, b, s, &p) && found < 0) { *out = p; found = s; }
    wipe(&p, sizeof(p));
    return found;
}

/* ---------------------------------------------------------------- public */

int vault_exists(void)
{
    char p[300];
    path(p, sizeof(p), "seed.vault");
    return file_exists(p);
}

int vault_info(vault_info_t *out)
{
    body_t b;
    if (!read_body(&b)) return 0;
    snprintf(out->network, sizeof(out->network), "%s", b.network);
    out->max_tries = b.max_tries;
    out->tries_left = b.max_tries - tries();
    out->pp_stored = b.pp_stored;
    out->chip = b.se;
    out->bound = b.bound;
    return 1;
}

int vault_create(const char *pin, const char *mnemonic, const char *network,
                 const char *passphrase, int max_tries)
{
    body_t b;
    payload_t p;
    uint8_t salt[16], key[32], coin;
    int slot, ok;
    if (strlen(pin) < 4) return V_BAD_PIN;
    memset(&b, 0, sizeof(b));
    b.v = VERSION;
    snprintf(b.network, sizeof(b.network), "%s", network);
    b.max_tries = max_tries;
    b.pp_stored = passphrase != NULL;
    b.t = cost_t; b.m = cost_m; b.p = COST_P;
    rnd(salt, 16);
    b64_encode(salt, 16, b.salt);
    random_slot(&b, 0);
    random_slot(&b, 1);
    random_tag(b.w);
    random_tag(b.g);
    b.has_g = 1;
    {                                      /* a 3DS: tied to this console */
        uint8_t ck[32];
        if (plat_console_key(NULL, ck, b.parts, sizeof(b.parts))) {
            b.bound = 1;
            snprintf(b.kind, sizeof(b.kind), "%s", CONSOLE_KIND);
            console_tag(ck, b.tag);
            wipe(ck, sizeof(ck));
        }
    }
    rnd(&coin, 1);
    slot = coin & 1;                       /* the real seed's slot is random */
    memset(&p, 0, sizeof(p));
    snprintf(p.m, sizeof(p.m), "%s", mnemonic);
    if (passphrase) snprintf(p.pp, sizeof(p.pp), "%s", passphrase);
    else p.pp_null = 1;
    if (!derive(pin, &b, key)) return V_ERROR;
    ok = seal(key, &b, slot, &p) && write_body(&b);
    wipe(key, sizeof(key));
    wipe(&p, sizeof(p));
    if (!ok) return V_ERROR;
    set_tries(0);
    return V_OK;
}

static void to_unlocked(const payload_t *p, int slot, vault_unlocked *u)
{
    memset(u, 0, sizeof(*u));
    memcpy(u->mnemonic, p->m, sizeof(u->mnemonic));
    memcpy(u->passphrase, p->pp, sizeof(u->passphrase));
    u->pp_null = p->pp_null;
    u->decoy = p->decoy;
    u->duress_set = p->duress;
    u->wipe_set = p->wipe;
    memcpy(u->game, p->game, sizeof(u->game));
    u->slot = slot;
}

void vault_forget(vault_unlocked *u) { wipe(u, sizeof(*u)); }

int vault_unlock(const char *pin, int login, vault_unlocked *out, int *tries_left)
{
    body_t b;
    payload_t p;
    uint8_t key[32];
    int failed, slot;
    const char *game;
    if (!vault_exists()) return V_WIPED;
    if (!read_body(&b)) return V_ERROR;
    if (b.se) return V_CHIP;
    /* tied to a 3DS: not this one (or its secret can't be read): say so
     * before counting a try */
    if (b.bound && !console_ok(&b)) return V_BOUND;
    /* a vault made with more memory than this device has (a 64 MiB one from
     * the Switch or the Cardputer on an old 3DS) can't be opened here: say
     * so before counting a try, or every attempt would be a wrong PIN */
    if (!kdf_fits(b.m)) return V_NOMEM;
    failed = tries();
    if (failed >= b.max_tries) { vault_wipe(); return V_WIPED; }
    set_tries(failed + 1);                 /* count first: a power cut gives no free guess */
    if (!derive(pin, &b, key)) return V_ERROR;
    slot = try_key(key, &b, &p);
    if (slot < 0 && is_wipe(key, &b)) { wipe(key, 32); vault_wipe(); return V_WIPE_PIN; }
    game = slot < 0 ? game_mode(key, &b) : NULL;
    if (game && login) {
        wipe(key, 32);
        if (!strcmp(game, "game+wipe")) { vault_wipe(); return V_GAME_WIPED; }
        set_tries(failed);                 /* neither right nor wrong */
        return V_GAME;
    }
    if (slot < 0) {
        int left = b.max_tries - (failed + 1);
        wipe(key, 32);
        if (left <= 0) { vault_wipe(); return V_WIPED; }
        if (tries_left) *tries_left = left;
        return V_WRONG;
    }
    set_tries(0);
    if (p.decoy && p.erase_real) {
        /* duress with erase: destroy the real seed, quietly */
        random_slot(&b, 1 - slot);
        p.erase_real = 0;
        if (seal(key, &b, slot, &p)) write_body(&b);
    }
    wipe(key, 32);
    to_unlocked(&p, slot, out);
    wipe(&p, sizeof(p));
    return V_OK;
}

/* reseal the opened slot keeping or changing the flags */
static int reseal(const char *pin, body_t *b, const vault_unlocked *u, int duress, int wipe_set,
                  const char *game)
{
    payload_t p;
    uint8_t key[32];
    int ok;
    memset(&p, 0, sizeof(p));
    snprintf(p.m, sizeof(p.m), "%s", u->mnemonic);
    snprintf(p.pp, sizeof(p.pp), "%s", u->passphrase);
    p.pp_null = u->pp_null;
    p.decoy = u->decoy;
    p.duress = duress;
    p.wipe = wipe_set;
    snprintf(p.game, sizeof(p.game), "%s", game ? game : "");
    if (!b->has_g) { random_tag(b->g); b->has_g = 1; }
    if (!derive(pin, b, key)) return V_ERROR;
    ok = seal(key, b, u->slot, &p) && write_body(b);
    wipe(key, 32);
    wipe(&p, sizeof(p));
    return ok ? V_OK : V_ERROR;
}

#define OPEN_OR_RETURN(pin)                                         \
    vault_unlocked u;                                               \
    body_t b;                                                       \
    int r = vault_unlock(pin, 0, &u, tries_left);                   \
    if (r != V_OK) return r;                                        \
    if (!read_body(&b)) { vault_forget(&u); return V_ERROR; }

int vault_change_pin(const char *old_pin, const char *new_pin, int *tries_left)
{
    uint8_t key[32];
    payload_t other;
    int bad;
    if (strlen(new_pin) < 4) return V_BAD_PIN;
    {
        OPEN_OR_RETURN(old_pin);
        if (!derive(new_pin, &b, key)) { vault_forget(&u); return V_ERROR; }
        bad = open_slot(key, &b, 1 - u.slot, &other) || is_wipe(key, &b) || game_mode(key, &b);
        wipe(&other, sizeof(other));
        wipe(key, 32);
        if (bad) { vault_forget(&u); return V_IN_USE; }
        r = reseal(new_pin, &b, &u, u.duress_set, u.wipe_set, u.game);
        vault_forget(&u);
        return r;
    }
}

int vault_set_duress(const char *pin, const char *duress_pin, const char *decoy_mnemonic,
                     int erase_real, int *tries_left)
{
    uint8_t dkey[32];
    payload_t d;
    int other;
    if (!strcmp(duress_pin, pin) || strlen(duress_pin) < 4) return V_BAD_PIN;
    {
        OPEN_OR_RETURN(pin);
        if (u.decoy) {                     /* in the decoy: look like it worked */
            r = reseal(pin, &b, &u, 1, u.wipe_set, u.game);
            vault_forget(&u);
            return r;
        }
        other = 1 - u.slot;
        if (!derive(duress_pin, &b, dkey)) { vault_forget(&u); return V_ERROR; }
        if (is_wipe(dkey, &b) || game_mode(dkey, &b)) { wipe(dkey, 32); vault_forget(&u); return V_IN_USE; }
        memset(&d, 0, sizeof(d));
        snprintf(d.m, sizeof(d.m), "%s", decoy_mnemonic);
        d.decoy = 1;
        d.has_erase = 1;
        d.erase_real = erase_real;
        r = seal(dkey, &b, other, &d) ? V_OK : V_ERROR;
        wipe(dkey, 32);
        wipe(&d, sizeof(d));
        if (r == V_OK) r = reseal(pin, &b, &u, 1, u.wipe_set, u.game);
        vault_forget(&u);
        return r;
    }
}

int vault_clear_duress(const char *pin, int *tries_left)
{
    OPEN_OR_RETURN(pin);
    if (!u.decoy) random_slot(&b, 1 - u.slot);
    r = reseal(pin, &b, &u, 0, u.wipe_set, u.game);
    vault_forget(&u);
    return r;
}

int vault_set_wipe_pin(const char *pin, const char *wipe_pin, int *tries_left)
{
    uint8_t wkey[32], t[32];
    payload_t x;
    int used;
    if (strlen(wipe_pin) < 4 || !strcmp(wipe_pin, pin)) return V_BAD_PIN;
    {
        OPEN_OR_RETURN(pin);
        if (!derive(wipe_pin, &b, wkey)) { vault_forget(&u); return V_ERROR; }
        used = try_key(wkey, &b, &x) >= 0 || game_mode(wkey, &b);
        wipe(&x, sizeof(x));
        if (used) { wipe(wkey, 32); vault_forget(&u); return V_IN_USE; }
        wipe_tag(wkey, t);
        b64_encode(t, 32, b.w);
        wipe(wkey, 32);
        r = reseal(pin, &b, &u, u.duress_set, 1, u.game);
        vault_forget(&u);
        return r;
    }
}

int vault_clear_wipe_pin(const char *pin, int *tries_left)
{
    OPEN_OR_RETURN(pin);
    random_tag(b.w);
    r = reseal(pin, &b, &u, u.duress_set, 0, u.game);
    vault_forget(&u);
    return r;
}

int vault_set_game_pin(const char *pin, const char *game_pin, const char *mode, int *tries_left)
{
    uint8_t gkey[32], t[32];
    payload_t x;
    int used;
    if (strcmp(mode, "game") && strcmp(mode, "game+wipe")) return V_ERROR;
    if (strlen(game_pin) < 4 || !strcmp(game_pin, pin)) return V_BAD_PIN;
    {
        OPEN_OR_RETURN(pin);
        if (!derive(game_pin, &b, gkey)) { vault_forget(&u); return V_ERROR; }
        used = try_key(gkey, &b, &x) >= 0 || is_wipe(gkey, &b);
        wipe(&x, sizeof(x));
        if (used) { wipe(gkey, 32); vault_forget(&u); return V_IN_USE; }
        game_tag(gkey, mode, t);
        b64_encode(t, 32, b.g);
        b.has_g = 1;
        wipe(gkey, 32);
        r = reseal(pin, &b, &u, u.duress_set, u.wipe_set, mode);
        vault_forget(&u);
        return r;
    }
}

int vault_clear_game_pin(const char *pin, int *tries_left)
{
    OPEN_OR_RETURN(pin);
    random_tag(b.g);
    b.has_g = 1;
    r = reseal(pin, &b, &u, u.duress_set, u.wipe_set, NULL);
    vault_forget(&u);
    return r;
}

void vault_wipe(void)
{
    static const char *const NAMES[2] = { "seed.vault", "tries.json" };
    for (int i = 0; i < 2; i++) {
        char p[300];
        FILE *f;
        path(p, sizeof(p), NAMES[i]);
        if ((f = fopen(p, "r+b"))) {
            uint8_t junk[4096];
            long n;
            fseek(f, 0, SEEK_END);
            n = ftell(f);
            fseek(f, 0, SEEK_SET);
            while (n > 0) {
                size_t k = n > (long)sizeof(junk) ? sizeof(junk) : (size_t)n;
                rnd(junk, (uint32_t)k);
                fwrite(junk, 1, k, f);
                n -= (long)k;
            }
            fflush(f);
            fsync(fileno(f));
            fclose(f);
        }
        remove(p);
        strcat(p, ".tmp");
        remove(p);
    }
}

/* ---------------------------------------------------------------- for the spending policy */

void vault_cost(uint32_t *t, uint32_t *m) { *t = cost_t; *m = cost_m; }

/* is pin one of the vault's (either slot, the wipe or game PIN)? No try counted */
int vault_pin_in_use(const char *pin)
{
    body_t b;
    payload_t x;
    uint8_t key[32];
    int used;
    if (!read_body(&b) || !derive(pin, &b, key)) return 0;
    used = try_key(key, &b, &x) >= 0 || is_wipe(key, &b) || game_mode(key, &b);
    wipe(&x, sizeof(x));
    wipe(key, 32);
    return used;
}

/* a wrong PIN somewhere else (the bypass PIN): it counts like a wrong unlock */
int vault_count_wrong(int *tries_left)
{
    body_t b;
    int failed;
    if (!read_body(&b)) return V_ERROR;
    failed = tries() + 1;
    set_tries(failed);
    if (failed >= b.max_tries) { vault_wipe(); return V_WIPED; }
    if (tries_left) *tries_left = b.max_tries - failed;
    return V_WRONG;
}

void vault_reset_tries(void) { set_tries(0); }
