/* Insert Coin - Switch Edition: the online wallet. See wallet.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#include "wallet.h"
#include "watch.h"
#include "signer.h"
#include "keys.h"
#include "psbt.h"
#include "net.h"
#include "plat.h"
#include "settings.h"
#include "sha256.h"
#include "cJSON.h"

typedef struct {
    uint8_t txid[32];
    uint8_t *raw;
    size_t len;
    int height;
    int64_t seen;
    int local;
    tx_view v;
} wtx;

typedef struct { uint8_t spk[34]; uint8_t pub[33]; } wscript;

static struct {
    int open, kind, n, mainnet;
    char file[300];
    wtx *tx;
    int ntx, cap;
    struct { int h; int64_t ts; } *times;
    int ntimes;
    int tip;
    int64_t synced;
    hdkey branch[2];
    wscript *sc[2];
    int derived[2], sccap[2];
    int fees[3];
    int64_t fees_at;
} W;

static void zero(void *p, size_t n) { volatile uint8_t *v = p; while (n--) *v++ = 0; }

static void hex(const uint8_t *d, size_t n, char *out)
{
    static const char HX[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) { out[2 * i] = HX[d[i] >> 4]; out[2 * i + 1] = HX[d[i] & 15]; }
    out[2 * n] = 0;
}

static uint8_t *unhex(const char *s, size_t *n)
{
    size_t l = strlen(s);
    uint8_t *o;
    if (l % 2) return NULL;
    o = malloc(l / 2 + 1);
    if (!o) return NULL;
    for (size_t i = 0; i < l / 2; i++) {
        int v = 0;
        for (int k = 0; k < 2; k++) {
            char c = (char)tolower((unsigned char)s[2 * i + k]);
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else { free(o); return NULL; }
        }
        o[i] = (uint8_t)v;
    }
    *n = l / 2;
    return o;
}

static void set_err(char *err, size_t cap, const char *m) { if (err && cap) snprintf(err, cap, "%s", m); }

/* ---------------------------------------------------------------- scripts */

static int spk_len(void) { return W.kind == KIND_TR ? 34 : 22; }

static int derive_to(int b, int n)
{
    while (W.derived[b] < n) {
        int i = W.derived[b];
        hdkey k;
        wscript *s;
        if (i >= W.sccap[b]) {
            int c = W.sccap[b] ? W.sccap[b] * 2 : 64;
            wscript *ns = realloc(W.sc[b], sizeof(wscript) * (size_t)c);
            if (!ns) return 0;
            W.sc[b] = ns; W.sccap[b] = c;
        }
        s = &W.sc[b][i];
        if (!hd_child(&W.branch[b], (uint32_t)i, &k) || !hd_pub33(&k, s->pub)) return 0;
        if (W.kind == KIND_TR) {                   /* BIP86: the tweaked output key */
            s->spk[0] = 0x51; s->spk[1] = 32;
            if (!keys_tr_output(s->pub, s->spk + 2)) return 0;
        } else {
            s->spk[0] = 0; s->spk[1] = 20;
            keys_h160(s->pub, 33, s->spk + 2);
        }
        W.derived[b]++;
    }
    return 1;
}

static const uint8_t *script_at(int b, int i)
{
    if (!derive_to(b, i + 1)) return NULL;
    return W.sc[b][i].spk;
}

/* (branch, index) of one of our scripts; 0 if it isn't ours. Looks as far
 * as derived (sync derives the gap past the last used). */
static int ours(const uint8_t *spk, size_t len, int *b, uint32_t *i)
{
    if ((int)len != spk_len()) return 0;
    for (int bb = 0; bb < 2; bb++)
        for (int k = 0; k < W.derived[bb]; k++)
            if (!memcmp(W.sc[bb][k].spk, spk, len)) { if (b) *b = bb; if (i) *i = (uint32_t)k; return 1; }
    return 0;
}

static void addr_of(int b, uint32_t i, char *out)
{
    derive_to(b, (int)i + 1);
    address_of(W.kind, W.sc[b][i].pub, W.mainnet, out);
}

/* ---------------------------------------------------------------- the cache */

static wtx *find_tx(const uint8_t txid[32])
{
    for (int i = 0; i < W.ntx; i++) if (!memcmp(W.tx[i].txid, txid, 32)) return &W.tx[i];
    return NULL;
}

static void drop_tx(int i)
{
    tx_view_free(&W.tx[i].v);
    free(W.tx[i].raw);
    W.tx[i] = W.tx[--W.ntx];
}

static wtx *add_tx(const uint8_t *raw, size_t len, int height, int64_t seen, int local)
{
    tx_view v;
    wtx *t;
    if (!tx_view_parse(raw, len, &v)) return NULL;
    if ((t = find_tx(v.txid))) { tx_view_free(&v); return t; }
    if (W.ntx == W.cap) {
        int c = W.cap ? W.cap * 2 : 32;
        wtx *n = realloc(W.tx, sizeof(wtx) * (size_t)c);
        if (!n) { tx_view_free(&v); return NULL; }
        W.tx = n; W.cap = c;
    }
    t = &W.tx[W.ntx];
    memset(t, 0, sizeof(*t));
    t->raw = malloc(len);
    if (!t->raw) { tx_view_free(&v); return NULL; }
    memcpy(t->raw, raw, len);
    /* the view points into the copy */
    tx_view_free(&v);
    tx_view_parse(t->raw, len, &t->v);
    memcpy(t->txid, t->v.txid, 32);
    t->len = len; t->height = height; t->seen = seen; t->local = local;
    W.ntx++;
    return t;
}

static int64_t block_time(int h)
{
    for (int i = 0; i < W.ntimes; i++) if (W.times[i].h == h) return W.times[i].ts;
    return 0;
}

static void add_time(int h, int64_t ts)
{
    void *n;
    if (block_time(h)) return;
    n = realloc(W.times, sizeof(*W.times) * (size_t)(W.ntimes + 1));
    if (!n) return;
    W.times = n;
    W.times[W.ntimes].h = h; W.times[W.ntimes].ts = ts;
    W.ntimes++;
}

static void keys_to_cache(cJSON *j);
static void save(void)
{
    cJSON *j = cJSON_CreateObject(), *txs = cJSON_CreateObject(), *tm = cJSON_CreateObject();
    char *js;
    for (int i = 0; i < W.ntx; i++) {
        cJSON *o = cJSON_CreateObject();
        char id[65], *h = malloc(W.tx[i].len * 2 + 1);
        if (!h) continue;
        hex(W.tx[i].raw, W.tx[i].len, h);
        txid_hex(W.tx[i].txid, id);
        cJSON_AddStringToObject(o, "hex", h);
        cJSON_AddNumberToObject(o, "height", W.tx[i].height);
        cJSON_AddNumberToObject(o, "seen", (double)W.tx[i].seen);
        if (W.tx[i].local) cJSON_AddBoolToObject(o, "local", 1);
        cJSON_AddItemToObject(txs, id, o);
        free(h);
    }
    for (int i = 0; i < W.ntimes; i++) {
        char k[16];
        snprintf(k, sizeof(k), "%d", W.times[i].h);
        cJSON_AddNumberToObject(tm, k, (double)W.times[i].ts);
    }
    cJSON_AddItemToObject(j, "txs", txs);
    cJSON_AddItemToObject(j, "times", tm);
    cJSON_AddNumberToObject(j, "tip", W.tip);
    cJSON_AddNumberToObject(j, "synced", (double)W.synced);
    keys_to_cache(j);
    js = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (js) { appdata_seal(W.file, js); free(js); }
}

void wallet_close(void)
{
    for (int i = 0; i < W.ntx; i++) { tx_view_free(&W.tx[i].v); free(W.tx[i].raw); }
    free(W.tx); free(W.times); free(W.sc[0]); free(W.sc[1]);
    zero(&W, sizeof(W));
}

static int used_receive(uint32_t i);

static void derive_gap(void)
{
    /* far enough to recognise every coin: the last used + the gap, each branch */
    for (int b = 0; b < 2; b++) {
        int last = -1;
        derive_to(b, STOP_GAP);
        for (int k = 0; k < W.ntx; k++)
            for (int o = 0; o < W.tx[k].v.nout; o++) {
                int bb; uint32_t ii;
                if (ours(W.tx[k].v.out[o].spk, W.tx[k].v.out[o].spk_len, &bb, &ii) && bb == b && (int)ii > last)
                    last = (int)ii;
            }
        derive_to(b, last + 1 + STOP_GAP);
    }
}

/* The addresses' keys, kept in the (sealed) cache: working each one out
 * takes an elliptic-curve sum, and an unlock needs the gap's worth on both
 * branches (40 or more) before the first screen: a good part of a second on
 * a 3DS. Index 0 is always worked out again and must match, or the cache's
 * keys aren't used. */
static int keys_cached[2];

static void keys_from_cache(cJSON *j)
{
    cJSON *x = cJSON_GetObjectItem(j, "keys");
    int es = 33 + spk_len();
    for (int b = 0; b < 2; b++) {
        cJSON *h = x ? cJSON_GetArrayItem(x, b) : NULL;
        uint8_t *raw;
        size_t n;
        int cnt;
        keys_cached[b] = 0;
        if (!cJSON_IsString(h) || !(raw = unhex(h->valuestring, &n))) continue;
        cnt = (int)(n / (size_t)es);
        if (cnt > 1 && derive_to(b, 1) && !memcmp(W.sc[b][0].pub, raw, 33) &&
            !memcmp(W.sc[b][0].spk, raw + 33, (size_t)spk_len())) {
            if (cnt > W.sccap[b]) {
                wscript *ns = realloc(W.sc[b], sizeof(wscript) * (size_t)cnt);
                if (!ns) { free(raw); continue; }
                W.sc[b] = ns; W.sccap[b] = cnt;
            }
            for (int i = 1; i < cnt; i++) {
                memcpy(W.sc[b][i].pub, raw + (size_t)i * (size_t)es, 33);
                memcpy(W.sc[b][i].spk, raw + (size_t)i * (size_t)es + 33, (size_t)spk_len());
            }
            W.derived[b] = cnt;
            keys_cached[b] = cnt;
        }
        free(raw);
    }
}

static void keys_to_cache(cJSON *j)
{
    cJSON *x = cJSON_CreateArray();
    int es = 33 + spk_len();
    for (int b = 0; b < 2; b++) {
        uint8_t *raw = malloc((size_t)es * (size_t)(W.derived[b] + 1));
        char *h = malloc((size_t)es * (size_t)(W.derived[b] + 1) * 2 + 1);
        if (raw && h) {
            for (int i = 0; i < W.derived[b]; i++) {
                memcpy(raw + (size_t)i * (size_t)es, W.sc[b][i].pub, 33);
                memcpy(raw + (size_t)i * (size_t)es + 33, W.sc[b][i].spk, (size_t)spk_len());
            }
            hex(raw, (size_t)es * (size_t)W.derived[b], h);
            cJSON_AddItemToArray(x, cJSON_CreateString(h));
        } else {
            cJSON_AddItemToArray(x, cJSON_CreateString(""));
        }
        free(raw);
        free(h);
        keys_cached[b] = W.derived[b];
    }
    cJSON_AddItemToObject(j, "keys", x);
}

int wallet_load(void)
{
    const hdkey *acct = watch_account_pub();
    const account_t *a = watch_account(watch_active());
    char *js;
    cJSON *j = NULL, *x;
    if (!acct || !a) return 0;
    if (W.open && W.kind == a->kind && W.n == a->n) return 1;
    wallet_close();
    W.kind = a->kind; W.n = a->n;
    W.mainnet = network_mainnet(signer_network());
    if (!hd_child(acct, 0, &W.branch[0]) || !hd_child(acct, 1, &W.branch[1])) return 0;
    snprintf(W.file, sizeof(W.file), "%s/cache-%s-%s-%s-%d.dat", plat_data_dir(), signer_fingerprint(),
             signer_network(), W.kind == KIND_TR ? "tr" : "wpkh", W.n);
    W.fees[0] = 10; W.fees[1] = 5; W.fees[2] = 2;
    W.open = 1;
    if ((js = appdata_unseal(W.file, 64u << 20))) { j = cJSON_Parse(js); free(js); }
    if (j) {
        x = cJSON_GetObjectItem(j, "txs");
        for (cJSON *o = x ? x->child : NULL; o; o = o->next) {
            cJSON *h = cJSON_GetObjectItem(o, "hex"), *ht = cJSON_GetObjectItem(o, "height"),
                  *se = cJSON_GetObjectItem(o, "seen"), *lo = cJSON_GetObjectItem(o, "local");
            uint8_t *raw;
            size_t n;
            if (!cJSON_IsString(h) || !(raw = unhex(h->valuestring, &n))) continue;
            add_tx(raw, n, cJSON_IsNumber(ht) ? ht->valueint : 0, cJSON_IsNumber(se) ? (int64_t)se->valuedouble : 0,
                   cJSON_IsTrue(lo));
            free(raw);
        }
        x = cJSON_GetObjectItem(j, "times");
        for (cJSON *o = x ? x->child : NULL; o; o = o->next)
            if (cJSON_IsNumber(o)) add_time(atoi(o->string), (int64_t)o->valuedouble);
        if (cJSON_IsNumber(x = cJSON_GetObjectItem(j, "tip"))) W.tip = x->valueint;
        keys_from_cache(j);
        cJSON_Delete(j);
    } else {
        keys_cached[0] = keys_cached[1] = 0;
    }
    derive_gap();
    if (W.derived[0] > keys_cached[0] || W.derived[1] > keys_cached[1]) save();    /* quicker next time */
    watch_skip_used(used_receive);
    return 1;
}

int wallet_tip(void) { return W.tip; }
int64_t wallet_last_sync(void) { return W.synced; }

/* ---------------------------------------------------------------- reads */

static int is_used(int b, uint32_t i)
{
    const uint8_t *s = script_at(b, (int)i);
    if (!s) return 0;
    for (int k = 0; k < W.ntx; k++)
        for (int o = 0; o < W.tx[k].v.nout; o++)
            if (W.tx[k].v.out[o].spk_len == (size_t)spk_len() && !memcmp(W.tx[k].v.out[o].spk, s, (size_t)spk_len()))
                return 1;
    return 0;
}

static int used_receive(uint32_t i) { return W.open && is_used(0, i); }

static uint32_t first_unused(int b, const uint8_t *skip_txid)
{
    uint32_t i = 0;
    for (;; i++) {
        const uint8_t *s = script_at(b, (int)i);
        int used = 0;
        if (!s) return i;
        for (int k = 0; k < W.ntx && !used; k++) {
            if (skip_txid && !memcmp(W.tx[k].txid, skip_txid, 32)) continue;
            for (int o = 0; o < W.tx[k].v.nout && !used; o++)
                used = W.tx[k].v.out[o].spk_len == (size_t)spk_len() && !memcmp(W.tx[k].v.out[o].spk, s, (size_t)spk_len());
        }
        if (!used) return i;
    }
}

static int spent(const uint8_t txid[32], uint32_t vout)
{
    for (int k = 0; k < W.ntx; k++)
        for (int i = 0; i < W.tx[k].v.nin; i++)
            if (W.tx[k].v.in[i].vout == vout && !memcmp(W.tx[k].v.in[i].txid, txid, 32)) return 1;
    return 0;
}

typedef struct { wtx *t; int vout; int64_t value; int b; uint32_t i; } utxo;

static int utxos(utxo *out, int max)
{
    int n = 0;
    for (int k = 0; k < W.ntx; k++)
        for (int o = 0; o < W.tx[k].v.nout; o++) {
            int b; uint32_t i;
            if (ours(W.tx[k].v.out[o].spk, W.tx[k].v.out[o].spk_len, &b, &i) && !spent(W.tx[k].txid, (uint32_t)o)) {
                if (n < max) {
                    out[n].t = &W.tx[k]; out[n].vout = o; out[n].value = W.tx[k].v.out[o].value;
                    out[n].b = b; out[n].i = i;
                }
                n++;
            }
        }
    return n < max ? n : max;
}

#define MAX_UTXO 1000

void wallet_balance(int64_t *conf, int64_t *pend)
{
    utxo *u = malloc(sizeof(utxo) * MAX_UTXO);
    int n = u ? utxos(u, MAX_UTXO) : 0;
    *conf = *pend = 0;
    for (int i = 0; i < n; i++) {
        if (u[i].t->height > 0) *conf += u[i].value;
        else *pend += u[i].value;
    }
    free(u);
}

int wallet_coins(wallet_coin *out, int max)
{
    utxo *u = malloc(sizeof(utxo) * MAX_UTXO);
    int n = u ? utxos(u, MAX_UTXO) : 0, k = 0;
    for (int i = 0; i < n && k < max; i++, k++) {
        memcpy(out[k].txid, u[i].t->txid, 32);
        out[k].vout = (uint32_t)u[i].vout;
        out[k].sats = u[i].value;
        out[k].confirmed = u[i].t->height > 0;
        out[k].change = u[i].b == 1;
        out[k].index = u[i].i;
        addr_of(u[i].b, u[i].i, out[k].addr);
    }
    free(u);
    /* biggest first */
    for (int i = 1; i < k; i++)
        for (int j = i; j > 0 && out[j].sats > out[j - 1].sats; j--) {
            wallet_coin t = out[j]; out[j] = out[j - 1]; out[j - 1] = t;
        }
    return k;
}

int64_t wallet_available(const wallet_coin *coins, int n)
{
    int64_t c, p;
    if (!coins) { wallet_balance(&c, &p); return c + p; }
    c = 0;
    for (int i = 0; i < n; i++) c += coins[i].sats;
    return c;
}

int wallet_history(wallet_tx *out, int max)
{
    int k = 0;
    for (int t = 0; t < W.ntx && k < max; t++) {
        wtx *x = &W.tx[t];
        int64_t received = 0, sent = 0, ins_known = 0, outs = 0;
        int all_ours = 1;
        for (int o = 0; o < x->v.nout; o++) {
            outs += x->v.out[o].value;
            if (ours(x->v.out[o].spk, x->v.out[o].spk_len, NULL, NULL)) received += x->v.out[o].value;
        }
        for (int i = 0; i < x->v.nin; i++) {
            wtx *p = find_tx(x->v.in[i].txid);
            if (p && x->v.in[i].vout < (uint32_t)p->v.nout) {
                const tx_out *po = &p->v.out[x->v.in[i].vout];
                ins_known += po->value;
                if (ours(po->spk, po->spk_len, NULL, NULL)) sent += po->value;
                else all_ours = 0;
            } else {
                all_ours = 0;
            }
        }
        memcpy(out[k].txid, x->txid, 32);
        out[k].delta = received - sent;
        out[k].fee = all_ours ? ins_known - outs : -1;
        out[k].confirmed = x->height > 0;
        out[k].height = x->height > 0 ? x->height : 0;
        out[k].ts = x->height > 0 ? block_time(x->height) : x->seen;
        k++;
    }
    /* pending first, then newest */
    for (int i = 1; i < k; i++)
        for (int j = i; j > 0; j--) {
            wallet_tx *a = &out[j - 1], *b = &out[j];
            int swap = (a->confirmed > b->confirmed) ||
                       (a->confirmed == b->confirmed && (a->height < b->height ||
                        (a->height == b->height && a->ts < b->ts)));
            if (!swap) break;
            wallet_tx t = *a; *a = *b; *b = t;
        }
    return k;
}

/* ---------------------------------------------------------------- labels */

const char *wallet_tx_label(const uint8_t txid[32])
{
    char k[80], h[65];
    txid_hex(txid, h);
    snprintf(k, sizeof(k), "tx:%s", h);
    return watch_label(k);
}

void wallet_set_tx_label(const uint8_t txid[32], const char *text)
{
    char k[80], h[65];
    txid_hex(txid, h);
    snprintf(k, sizeof(k), "tx:%s", h);
    watch_set_label(k, text);
}

/* ---------------------------------------------------------------- sync */

static void scripthash(const uint8_t *spk, size_t len, char out[65])
{
    uint8_t h[32], r[32];
    sha256(spk, (uint16_t)len, h);
    for (int i = 0; i < 32; i++) r[i] = h[31 - i];
    hex(r, 32, out);
}

static void outbox_dir(char *out, size_t n) { snprintf(out, n, "%s/outbox", plat_data_dir()); }

static int connect_if_needed(char *err, size_t cap)
{
    cJSON *r;
    if (el_connected()) return 1;
    if (!el_connect(settings.server[0] ? settings.server : default_server(signer_network()), err, cap)) return 0;
    if ((r = el_call("blockchain.headers.subscribe", NULL, err, cap))) {
        cJSON *h = cJSON_GetObjectItem(r, "height");
        if (cJSON_IsNumber(h)) W.tip = h->valueint;
        cJSON_Delete(r);
    }
    return 1;
}

static void send_outbox(void)
{
    char d[300];
    DIR *h;
    struct dirent *e;
    outbox_dir(d, sizeof(d));
    if (!(h = opendir(d))) return;
    while ((e = readdir(h))) {
        char p[600], *txt;
        FILE *f;
        long n;
        size_t len;
        uint8_t *raw;
        cJSON *r, *params;
        char err[160];
        if (strlen(e->d_name) != 68 || strcmp(e->d_name + 64, ".hex")) continue;
        snprintf(p, sizeof(p), "%s/%s", d, e->d_name);
        if (!(f = fopen(p, "rb"))) continue;
        fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
        txt = calloc(1, (size_t)n + 1);
        if (!txt || fread(txt, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(txt); continue; }
        fclose(f);
        while (n && isspace((unsigned char)txt[n - 1])) txt[--n] = 0;
        params = cJSON_CreateArray();
        cJSON_AddItemToArray(params, cJSON_CreateString(txt));
        r = el_call("blockchain.transaction.broadcast", params, err, sizeof(err));
        if (r || strstr(err, "already") || strstr(err, "conflict") || strstr(err, "missing") ||
            strstr(err, "spent")) {
            /* sent (or it never can be: a conflict); it stays in the history
             * as a pending payment until the server says otherwise */
            remove(p);
            wallet_outbox_changed();
        }
        cJSON_Delete(r);
        if ((raw = unhex(txt, &len))) free(raw);
        free(txt);
    }
    closedir(h);
}

/* the home screen asks every frame: the folder is read again only after a
 * change made here, or after 5 s (reading a folder on a 3DS's SD card takes
 * long enough to make the cursor lag) */
static int outbox_n = -1;
static uint64_t outbox_at;
void wallet_outbox_changed(void) { outbox_n = -1; }

int wallet_outbox_count(void)
{
    char d[300];
    DIR *h;
    struct dirent *e;
    int n = 0;
    if (outbox_n >= 0 && plat_ticks() - outbox_at < 5 * (uint64_t)PLAT_HZ) return outbox_n;
    outbox_dir(d, sizeof(d));
    outbox_at = plat_ticks();
    if (!(h = opendir(d))) return outbox_n = 0;
    while ((e = readdir(h))) if (strlen(e->d_name) == 68 && !strcmp(e->d_name + 64, ".hex")) n++;
    closedir(h);
    return outbox_n = n;
}

typedef struct { uint8_t txid[32]; int height; } found_t;

int wallet_sync(char *err, size_t cap)
{
    found_t *found = NULL;
    int nfound = 0, capf = 0, ok = 0;
    if (!W.open && !wallet_load()) { set_err(err, cap, "no wallet open"); return 0; }
    if (!connect_if_needed(err, cap)) return 0;
    send_outbox();
    for (int b = 0; b < 2; b++) {
        int i = 0, unused = 0, must = 0;
        if (b == 0) { uint32_t cur; char a[100]; watch_receive(&cur, a); must = (int)cur + 1; }
        while (unused < STOP_GAP || i < must) {
            cJSON *params[10], *res[10];
            for (int k = 0; k < 10; k++) {
                char sh[65];
                const uint8_t *s = script_at(b, i + k);
                if (!s) { set_err(err, cap, "out of memory"); goto out; }
                scripthash(s, (size_t)spk_len(), sh);
                params[k] = cJSON_CreateArray();
                cJSON_AddItemToArray(params[k], cJSON_CreateString(sh));
            }
            if (!el_call_many("blockchain.scripthash.get_history", params, 10, res, err, cap)) goto out;
            for (int k = 0; k < 10; k++) {
                int sz = cJSON_IsArray(res[k]) ? cJSON_GetArraySize(res[k]) : 0;
                if (sz) {
                    unused = 0;
                    for (cJSON *it = res[k]->child; it; it = it->next) {
                        cJSON *th = cJSON_GetObjectItem(it, "tx_hash"), *ht = cJSON_GetObjectItem(it, "height");
                        uint8_t id[32];
                        int seen = 0;
                        if (!cJSON_IsString(th) || !txid_from_hex(th->valuestring, id)) continue;
                        for (int f = 0; f < nfound; f++) if (!memcmp(found[f].txid, id, 32)) { seen = 1; found[f].height = cJSON_IsNumber(ht) ? ht->valueint : 0; }
                        if (seen) continue;
                        if (nfound == capf) {
                            int c = capf ? capf * 2 : 64;
                            found_t *nf = realloc(found, sizeof(found_t) * (size_t)c);
                            if (!nf) { for (int q = 0; q < 10; q++) cJSON_Delete(res[q]); set_err(err, cap, "out of memory"); goto out; }
                            found = nf; capf = c;
                        }
                        memcpy(found[nfound].txid, id, 32);
                        found[nfound].height = cJSON_IsNumber(ht) ? ht->valueint : 0;
                        nfound++;
                    }
                } else {
                    unused++;
                }
                cJSON_Delete(res[k]);
            }
            i += 10;
        }
        derive_to(b, i);
    }
    /* the transactions not known yet, checked against their ids */
    {
        int nmiss = 0;
        for (int f = 0; f < nfound; f++) if (!find_tx(found[f].txid)) nmiss++;
        for (int f = 0; f < nfound && nmiss; ) {
            cJSON *params[20], *res[20];
            int idx[20], k = 0;
            for (; f < nfound && k < 20; f++) {
                char h[65];
                if (find_tx(found[f].txid)) continue;
                txid_hex(found[f].txid, h);
                params[k] = cJSON_CreateArray();
                cJSON_AddItemToArray(params[k], cJSON_CreateString(h));
                idx[k++] = f;
            }
            if (!k) break;
            if (!el_call_many("blockchain.transaction.get", params, k, res, err, cap)) goto out;
            for (int q = 0; q < k; q++) {
                uint8_t *raw;
                size_t len;
                wtx *t = NULL;
                if (cJSON_IsString(res[q]) && (raw = unhex(res[q]->valuestring, &len))) {
                    tx_view v;
                    if (tx_view_parse(raw, len, &v)) {
                        if (!memcmp(v.txid, found[idx[q]].txid, 32))
                            t = add_tx(raw, len, found[idx[q]].height, (int64_t)time(NULL), 0);
                        tx_view_free(&v);
                    }
                    free(raw);
                }
                cJSON_Delete(res[q]);
                if (!t) {
                    for (int r = q + 1; r < k; r++) cJSON_Delete(res[r]);
                    set_err(err, cap, "the server sent a transaction that doesn't match its id");
                    goto out;
                }
            }
        }
    }
    /* heights now; drop what the server no longer knows (replaced, evicted,
     * reorged), but keep our own not-yet-seen ones unless something the
     * server knows spends the same coins */
    for (int t = 0; t < W.ntx; ) {
        int known = 0;
        for (int f = 0; f < nfound; f++)
            if (!memcmp(found[f].txid, W.tx[t].txid, 32)) { known = 1; W.tx[t].height = found[f].height; W.tx[t].local = 0; }
        if (!known) {
            int conflict = 0;
            if (W.tx[t].local) {
                for (int i = 0; i < W.tx[t].v.nin && !conflict; i++)
                    for (int f = 0; f < nfound && !conflict; f++) {
                        wtx *o = find_tx(found[f].txid);
                        for (int j = 0; o && j < o->v.nin && !conflict; j++)
                            conflict = o->v.in[j].vout == W.tx[t].v.in[i].vout &&
                                       !memcmp(o->v.in[j].txid, W.tx[t].v.in[i].txid, 32);
                    }
            }
            if (!W.tx[t].local || conflict) { drop_tx(t); continue; }
        }
        t++;
    }
    /* block times */
    {
        int hs[50], k = 0;
        for (int f = 0; f < nfound; f++) {
            int h = found[f].height, dup = 0;
            if (h <= 0 || block_time(h)) continue;
            for (int q = 0; q < k; q++) if (hs[q] == h) dup = 1;
            if (!dup && k < 50) hs[k++] = h;
            if (k == 50) {
                cJSON *params[50], *res[50];
                for (int q = 0; q < k; q++) { params[q] = cJSON_CreateArray(); cJSON_AddItemToArray(params[q], cJSON_CreateNumber(hs[q])); }
                if (!el_call_many("blockchain.block.header", params, k, res, err, cap)) goto out;
                for (int q = 0; q < k; q++) {
                    uint8_t *hd; size_t l;
                    if (cJSON_IsString(res[q]) && (hd = unhex(res[q]->valuestring, &l))) {
                        if (l >= 80) add_time(hs[q], hd[68] | hd[69] << 8 | hd[70] << 16 | (int64_t)hd[71] << 24);
                        free(hd);
                    }
                    cJSON_Delete(res[q]);
                }
                k = 0;
            }
        }
        if (k) {
            cJSON *params[50], *res[50];
            for (int q = 0; q < k; q++) { params[q] = cJSON_CreateArray(); cJSON_AddItemToArray(params[q], cJSON_CreateNumber(hs[q])); }
            if (!el_call_many("blockchain.block.header", params, k, res, err, cap)) goto out;
            for (int q = 0; q < k; q++) {
                uint8_t *hd; size_t l;
                if (cJSON_IsString(res[q]) && (hd = unhex(res[q]->valuestring, &l))) {
                    if (l >= 80) add_time(hs[q], hd[68] | hd[69] << 8 | hd[70] << 16 | (int64_t)hd[71] << 24);
                    free(hd);
                }
                cJSON_Delete(res[q]);
            }
        }
    }
    {
        cJSON *r = el_call("blockchain.headers.subscribe", NULL, err, cap);
        if (!r) goto out;
        if (cJSON_IsNumber(cJSON_GetObjectItem(r, "height"))) W.tip = cJSON_GetObjectItem(r, "height")->valueint;
        cJSON_Delete(r);
    }
    W.synced = (int64_t)time(NULL);
    derive_gap();
    save();
    watch_skip_used(used_receive);
    ok = 1;
out:
    free(found);
    if (!ok) el_close();
    return ok;
}

void wallet_fees(int out[3])
{
    static const int N[3] = { 1, 3, 6 };
    if (el_connected() && (!W.fees_at || time(NULL) - W.fees_at > 300)) {
        cJSON *params[3], *res[3];
        char err[100];
        for (int i = 0; i < 3; i++) { params[i] = cJSON_CreateArray(); cJSON_AddItemToArray(params[i], cJSON_CreateNumber(N[i])); }
        if (el_call_many("blockchain.estimatefee", params, 3, res, err, sizeof(err))) {
            for (int i = 0; i < 3; i++) {
                if (cJSON_IsNumber(res[i]) && res[i]->valuedouble > 0) {
                    int r = (int)ceil(res[i]->valuedouble * 1e8 / 1000 - 1e-9);
                    W.fees[i] = r < 1 ? 1 : r;
                }
                cJSON_Delete(res[i]);
            }
            W.fees_at = (int64_t)time(NULL);
        }
    }
    if (!W.fees[0]) { W.fees[0] = 10; W.fees[1] = 5; W.fees[2] = 2; }
    memcpy(out, W.fees, sizeof(int) * 3);
}

/* ---------------------------------------------------------------- addresses */

static const char B32C[] = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";
static const char B58[] = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";

static uint32_t polymod(const uint8_t *v, int n)
{
    uint32_t c = 1;
    static const uint32_t G[5] = { 0x3b6a57b2, 0x26508e6d, 0x1ea119fa, 0x3d4233dd, 0x2a1462b3 };
    for (int i = 0; i < n; i++) {
        uint8_t top = (uint8_t)(c >> 25);
        c = (c & 0x1ffffff) << 5 ^ v[i];
        for (int k = 0; k < 5; k++) if (top >> k & 1) c ^= G[k];
    }
    return c;
}

/* bech32/bech32m: hrp, witness version, program; 0 if not valid */
static int bech32_decode(const char *s, char *hrp, int *ver, uint8_t *prog, int *plen)
{
    int n = (int)strlen(s), sep = -1, hl, dl, k = 0;
    uint8_t v[200], d[100];
    uint32_t pm, acc = 0;
    int bits = 0;
    if (n < 8 || n > 90) return 0;
    for (int i = 0; i < n; i++) if (s[i] == '1') sep = i;
    if (sep < 1 || n - sep - 1 < 6) return 0;
    hl = sep;
    for (int i = 0; i < hl; i++) { hrp[i] = s[i]; v[k++] = (uint8_t)(s[i] >> 5); }
    hrp[hl] = 0;
    v[k++] = 0;
    for (int i = 0; i < hl; i++) v[k++] = s[i] & 31;
    dl = n - sep - 1;
    for (int i = 0; i < dl; i++) {
        const char *p = strchr(B32C, s[sep + 1 + i]);
        if (!p || !s[sep + 1 + i]) return 0;
        d[i] = (uint8_t)(p - B32C);
        v[k++] = d[i];
    }
    pm = polymod(v, k);
    *ver = d[0];
    if (!((pm == 1 && *ver == 0) || (pm == 0x2bc830a3 && *ver > 0))) return -1;   /* -1: bad checksum */
    *plen = 0;
    for (int i = 1; i < dl - 6; i++) {
        acc = acc << 5 | d[i];
        bits += 5;
        if (bits >= 8) { bits -= 8; prog[(*plen)++] = (uint8_t)(acc >> bits); }
    }
    if (bits >= 5 || (acc & ((1u << bits) - 1))) return 0;
    if (*ver > 16 || *plen < 2 || *plen > 40 || (*ver == 0 && *plen != 20 && *plen != 32)) return 0;
    return 1;
}

static int base58check_decode(const char *s, uint8_t *out, int *len)
{
    uint8_t b[40] = { 0 };
    int n = 0, zeros = 0;
    uint8_t h[32];
    for (; s[zeros] == '1'; zeros++) ;
    for (const char *p = s; *p; p++) {
        const char *q = strchr(B58, *p);
        int carry;
        if (!q || !*p) return 0;
        carry = (int)(q - B58);
        for (int i = 0; i < n; i++) { carry += b[i] * 58; b[i] = (uint8_t)carry; carry >>= 8; }
        while (carry) { if (n >= 40) return 0; b[n++] = (uint8_t)carry; carry >>= 8; }
    }
    *len = zeros + n;
    if (*len > 40) return 0;
    for (int i = 0; i < zeros; i++) out[i] = 0;
    for (int i = 0; i < n; i++) out[zeros + i] = b[n - 1 - i];
    if (*len < 5) return 0;
    sha256(out, (uint16_t)(*len - 4), h);
    sha256(h, 32, h);
    if (memcmp(h, out + *len - 4, 4)) return -1;
    *len -= 4;
    return 1;
}

/* the output script for an address (already validated) */
static int address_script(const char *a, uint8_t *spk, size_t *len)
{
    char hrp[100];
    int ver, plen, n;
    uint8_t prog[40], d[40];
    if (bech32_decode(a, hrp, &ver, prog, &plen) == 1) {
        spk[0] = ver ? (uint8_t)(0x50 + ver) : 0;
        spk[1] = (uint8_t)plen;
        memcpy(spk + 2, prog, (size_t)plen);
        *len = (size_t)plen + 2;
        return 1;
    }
    if (base58check_decode(a, d, &n) == 1 && n == 21) {
        if (d[0] == 0x00 || d[0] == 0x6f) {
            spk[0] = 0x76; spk[1] = 0xa9; spk[2] = 20; memcpy(spk + 3, d + 1, 20); spk[23] = 0x88; spk[24] = 0xac;
            *len = 25;
        } else {
            spk[0] = 0xa9; spk[1] = 20; memcpy(spk + 2, d + 1, 20); spk[22] = 0x87;
            *len = 23;
        }
        return 1;
    }
    return 0;
}

int wallet_validate(const char *text, char *out, size_t cap, char *why, size_t whycap)
{
    char t[200], low[200], hrp[100];
    int ver, plen, n, r;
    uint8_t prog[40], d[40];
    const char *here = W.mainnet ? "mainnet" : signer_network();
    size_t l;
    while (*text && isspace((unsigned char)*text)) text++;
    snprintf(t, sizeof(t), "%s", text);
    l = strlen(t);
    while (l && isspace((unsigned char)t[l - 1])) t[--l] = 0;
    if (!strncasecmp(t, "bitcoin:", 8)) { memmove(t, t + 8, strlen(t + 8) + 1); if (strchr(t, '?')) *strchr(t, '?') = 0; }
    for (size_t i = 0; i <= strlen(t); i++) low[i] = (char)tolower((unsigned char)t[i]);
    /* other coins, by their shapes (core/wallet.py why_not_bitcoin) */
    if (!strncmp(low, "0x", 2) && strlen(t) == 42) { set_err(why, whycap, "That's an Ethereum address, not bitcoin"); return 0; }
    if (!strncmp(low, "bitcoincash:", 12) || !strncmp(low, "bchtest:", 8)) { set_err(why, whycap, "That's a Bitcoin Cash address"); return 0; }
    if (!strncmp(low, "ltc1", 4) || !strncmp(low, "tltc1", 5)) { set_err(why, whycap, "That's a Litecoin address, not bitcoin"); return 0; }
    if (!strncmp(low, "addr1", 5)) { set_err(why, whycap, "That's a Cardano address, not bitcoin"); return 0; }
    if (!strncmp(low, "lnbc", 4) || !strncmp(low, "lntb", 4) || !strncmp(low, "lightning:", 10) || !strncmp(low, "lnurl", 5)) {
        set_err(why, whycap, "Lightning isn't supported yet");
        return 0;
    }
    if (!strncmp(low, "sp1", 3) || !strncmp(low, "tsp1", 4)) { set_err(why, whycap, "Silent payments aren't supported yet"); return 0; }
    if (!strncmp(low, "bc1", 3) || !strncmp(low, "tb1", 3) || !strncmp(low, "bcrt1", 5)) {
        int mixed = strcmp(low, t) && strcmp(t, low) && 0;
        (void)mixed;
        r = bech32_decode(low, hrp, &ver, prog, &plen);
        if (r == 1) {
            if (!strcmp(hrp, "bc") && !W.mainnet) { snprintf(why, whycap, "Mainnet address; wallet is on %s", here); return 0; }
            if (strcmp(hrp, "bc") && W.mainnet) { set_err(why, whycap, "Test-network address; wallet is mainnet"); return 0; }
            if (strcmp(hrp, W.mainnet ? "bc" : "tb")) { set_err(why, whycap, "Address is for another test network"); return 0; }
            /* mixed case isn't allowed in bech32 */
            {
                int up = 0, lo = 0;
                for (const char *c = t; *c; c++) { if (isupper((unsigned char)*c)) up = 1; if (islower((unsigned char)*c)) lo = 1; }
                if (up && lo) { set_err(why, whycap, "Typo? The address checksum is wrong"); return 0; }
            }
            snprintf(out, cap, "%s", low);
            return 1;
        }
        set_err(why, whycap, "Typo? The address checksum is wrong");
        return 0;
    }
    r = base58check_decode(t, d, &n);
    if (r == 1 && n == 21) {
        int v = d[0];
        if (v == 0x00 || v == 0x05) {
            if (!W.mainnet) { snprintf(why, whycap, "Mainnet address; wallet is on %s", here); return 0; }
        } else if (v == 0x6f || v == 0xc4) {
            if (W.mainnet) { set_err(why, whycap, "Test-network address; wallet is mainnet"); return 0; }
        } else if (v == 0x30 || v == 0x32) { set_err(why, whycap, "That's a Litecoin address, not bitcoin"); return 0; }
        else if (v == 0x1e || v == 0x16) { set_err(why, whycap, "That's a Dogecoin address, not bitcoin"); return 0; }
        else if (v == 0x41) { set_err(why, whycap, "That's a Tron address, not bitcoin"); return 0; }
        else if (v == 0x4c || v == 0x10) { set_err(why, whycap, "That's a Dash address, not bitcoin"); return 0; }
        else { set_err(why, whycap, "Not a bitcoin address"); return 0; }
        snprintf(out, cap, "%s", t);
        return 1;
    }
    if (r == -1 || (strchr("123mn", t[0]) && strlen(t) >= 25 && strlen(t) <= 35)) {
        set_err(why, whycap, "Typo? The address checksum is wrong");
        return 0;
    }
    set_err(why, whycap, "Not a bitcoin address");
    return 0;
}

/* ---------------------------------------------------------------- building */

typedef struct { uint8_t *b; size_t n, cap; int oom; } obuf;

static void put(obuf *o, const void *d, size_t n)
{
    if (o->oom) return;
    if (o->n + n > o->cap) {
        size_t c = o->cap ? o->cap : 512;
        uint8_t *nb;
        while (c < o->n + n) c *= 2;
        if (!(nb = realloc(o->b, c))) { o->oom = 1; return; }
        o->b = nb; o->cap = c;
    }
    memcpy(o->b + o->n, d, n);
    o->n += n;
}
static void put8(obuf *o, uint8_t v) { put(o, &v, 1); }
static void put32(obuf *o, uint32_t v) { uint8_t b[4] = { v, v >> 8, v >> 16, v >> 24 }; put(o, b, 4); }
static void put64(obuf *o, int64_t v) { for (int i = 0; i < 8; i++) put8(o, (uint8_t)((uint64_t)v >> (8 * i))); }
static void putcs(obuf *o, uint64_t v)
{
    if (v < 0xfd) put8(o, (uint8_t)v);
    else if (v <= 0xffff) { put8(o, 0xfd); put8(o, v & 0xff); put8(o, (uint8_t)(v >> 8)); }
    else { put8(o, 0xfe); put32(o, (uint32_t)v); }
}
static void kv(obuf *o, const uint8_t *k, size_t kl, const uint8_t *v, size_t vl)
{
    putcs(o, kl); put(o, k, kl);
    putcs(o, vl); put(o, v, vl);
}

typedef struct { int64_t value; uint8_t spk[42]; size_t len; int own_b; uint32_t own_i; } wout;

static void fingerprint(uint8_t fp[4])
{
    const char *h = signer_fingerprint();
    for (int i = 0; i < 4; i++) {
        unsigned v = 0;
        sscanf(h + 2 * i, "%2x", &v);
        fp[i] = (uint8_t)v;
    }
}

/* key origin fields for one of our scripts (core/wallet.py _add_keys) */
static void add_keys(obuf *o, int b, uint32_t i, int is_input)
{
    uint8_t fp[4], val[1 + 4 + 20], key[34];
    uint32_t path[5];
    const uint8_t *pub;
    derive_to(b, (int)i + 1);
    pub = W.sc[b][i].pub;
    fingerprint(fp);
    account_path(W.kind, W.n, W.mainnet, path);
    path[3] = (uint32_t)b; path[4] = i;
    if (W.kind == KIND_TR) {
        uint8_t *v = val;
        *v++ = 0;                                 /* no script leaves */
        memcpy(v, fp, 4); v += 4;
        for (int k = 0; k < 5; k++) { v[0] = path[k]; v[1] = path[k] >> 8; v[2] = path[k] >> 16; v[3] = path[k] >> 24; v += 4; }
        key[0] = is_input ? 0x16 : 0x07;
        memcpy(key + 1, pub + 1, 32);             /* x-only */
        kv(o, key, 33, val, 25);
        key[0] = is_input ? 0x17 : 0x05;          /* the internal key */
        kv(o, key, 1, pub + 1, 32);
    } else {
        uint8_t *v = val;
        memcpy(v, fp, 4); v += 4;
        for (int k = 0; k < 5; k++) { v[0] = path[k]; v[1] = path[k] >> 8; v[2] = path[k] >> 16; v[3] = path[k] >> 24; v += 4; }
        key[0] = is_input ? 0x06 : 0x02;
        memcpy(key + 1, pub, 33);
        kv(o, key, 34, val, 24);
    }
}

static int make_psbt(const utxo *in, int nin, const wout *out, int nout, wallet_built *res)
{
    obuf tx = { 0 }, o = { 0 };
    uint8_t k = 0;
    put32(&tx, 2);
    putcs(&tx, (uint64_t)nin);
    for (int i = 0; i < nin; i++) {
        put(&tx, in[i].t->txid, 32);
        put32(&tx, (uint32_t)in[i].vout);
        put8(&tx, 0);
        put32(&tx, RBF_SEQUENCE);
    }
    putcs(&tx, (uint64_t)nout);
    for (int i = 0; i < nout; i++) { put64(&tx, out[i].value); putcs(&tx, out[i].len); put(&tx, out[i].spk, out[i].len); }
    put32(&tx, (uint32_t)W.tip);                   /* anti fee-sniping */
    put(&o, "psbt\xff", 5);
    kv(&o, &k, 1, tx.b, tx.n);
    put8(&o, 0);
    for (int i = 0; i < nin; i++) {
        obuf wu = { 0 };
        const tx_out *p = &in[i].t->v.out[in[i].vout];
        uint8_t t0 = 0x00, t1 = 0x01;
        kv(&o, &t0, 1, in[i].t->raw, in[i].t->len);
        put64(&wu, p->value); putcs(&wu, p->spk_len); put(&wu, p->spk, p->spk_len);
        kv(&o, &t1, 1, wu.b, wu.n);
        free(wu.b);
        add_keys(&o, in[i].b, in[i].i, 1);
        put8(&o, 0);
    }
    for (int i = 0; i < nout; i++) {
        if (out[i].own_b >= 0) add_keys(&o, out[i].own_b, out[i].own_i, 0);
        put8(&o, 0);
    }
    free(tx.b);
    if (o.oom || tx.oom) { free(o.b); return 0; }
    res->psbt = o.b;
    res->len = o.n;
    return 1;
}

static double vsize(int nin, int nout)
{
    /* outputs counted at 43 vB (P2WSH/P2TR size) so the fee never falls short */
    return 10.5 + (W.kind == KIND_TR ? 57.5 : 68.0) * nin + 43.0 * nout;
}

static int64_t fee_for(int rate, int nin, int nout) { return (int64_t)ceil(rate * vsize(nin, nout) - 1e-9); }

static int by_conf_value(const void *a, const void *b)
{
    const utxo *x = a, *y = b;
    int cx = x->t->height <= 0, cy = y->t->height <= 0;
    if (cx != cy) return cx - cy;
    return x->value < y->value ? 1 : x->value > y->value ? -1 : 0;
}

static int pick(const wallet_coin *coins, int ncoins, utxo *u, char *err, size_t cap)
{
    int n = utxos(u, MAX_UTXO), k = 0;
    if (coins) {
        for (int c = 0; c < ncoins; c++)
            for (int i = 0; i < n; i++)
                if (u[i].vout == (int)coins[c].vout && !memcmp(u[i].t->txid, coins[c].txid, 32)) { utxo t = u[k]; u[k] = u[i]; u[i] = t; k++; break; }
        if (k != ncoins) { set_err(err, cap, "some chosen coins are already spent"); return -1; }
        n = k;
    }
    qsort(u, (size_t)n, sizeof(utxo), by_conf_value);   /* confirmed, biggest first */
    return n;
}

int wallet_build(const char *addr, int64_t sats, int rate, const wallet_coin *coins, int ncoins,
                 int fee_from_amount, wallet_built *res, char *err, size_t cap)
{
    utxo *u = malloc(sizeof(utxo) * MAX_UTXO);
    wout out[2];
    int n, nch = 0, nout;
    int64_t total = 0, fee;
    char clean[120], why[60];
    memset(res, 0, sizeof(*res));
    memset(out, 0, sizeof(out));
    if (!u) { set_err(err, cap, "out of memory"); return 0; }
    if (!wallet_validate(addr, clean, sizeof(clean), why, sizeof(why))) { set_err(err, cap, why); free(u); return 0; }
    if (rate < 1) { set_err(err, cap, "fee rate must be at least 1 sat/vB"); free(u); return 0; }
    if ((n = pick(coins, ncoins, u, err, cap)) < 0) { free(u); return 0; }
    if (!n) { set_err(err, cap, "not enough funds for amount + fee"); free(u); return 0; }
    address_script(clean, out[0].spk, &out[0].len);
    out[0].own_b = -1;
    out[1].own_b = 1;
    out[1].own_i = first_unused(1, NULL);
    memcpy(out[1].spk, script_at(1, (int)out[1].own_i), (size_t)spk_len());
    out[1].len = (size_t)spk_len();
    if (sats < 0) {                                /* everything */
        nch = n;
        for (int i = 0; i < n; i++) total += u[i].value;
        fee = fee_for(rate, nch, 1);
        if (total - fee < DUST) { set_err(err, cap, "not enough funds for amount + fee"); free(u); return 0; }
        out[0].value = total - fee;
        nout = 1;
    } else if (fee_from_amount) {
        if (coins) { nch = n; for (int i = 0; i < n; i++) total += u[i].value; }
        else for (; nch < n && total < sats; nch++) total += u[nch].value;
        if (total < sats) { set_err(err, cap, "not enough funds for that amount"); free(u); return 0; }
        if (total - sats >= DUST) {
            fee = fee_for(rate, nch, 2);
            out[0].value = sats - fee;
            out[1].value = total - sats;
            nout = 2;
        } else {
            out[0].value = sats - fee_for(rate, nch, 1);
            fee = total - out[0].value;
            nout = 1;
        }
        if (out[0].value < DUST) { set_err(err, cap, "the fee would eat the whole amount"); free(u); return 0; }
    } else {
        int64_t change;
        if (sats < 330) { set_err(err, cap, "amount below the dust limit (330 sats)"); free(u); return 0; }
        if (coins) { nch = n; for (int i = 0; i < n; i++) total += u[i].value; }
        else
            while (nch < n) {
                total += u[nch++].value;
                if (total >= sats + fee_for(rate, nch, 2)) break;
            }
        if (total < sats + fee_for(rate, nch, 1)) { set_err(err, cap, "not enough funds for amount + fee"); free(u); return 0; }
        change = total - sats - fee_for(rate, nch, 2);
        out[0].value = sats;
        if (change >= DUST) {
            out[1].value = change;
            fee = fee_for(rate, nch, 2);
            nout = 2;
        } else {
            fee = total - sats;                    /* tiny remainder goes to the fee */
            nout = 1;
        }
    }
    if (!make_psbt(u, nch, out, nout, res)) { set_err(err, cap, "out of memory"); free(u); return 0; }
    res->fee = fee;
    res->amount = out[0].value;
    free(u);
    return 1;
}

int wallet_consolidate(const wallet_coin *coins, int ncoins, int rate, wallet_built *res, char *err, size_t cap)
{
    utxo *u = malloc(sizeof(utxo) * MAX_UTXO);
    wout out;
    int n;
    int64_t total = 0, fee;
    memset(res, 0, sizeof(*res));
    if (!u) { set_err(err, cap, "out of memory"); return 0; }
    if (rate < 1) { set_err(err, cap, "fee rate must be at least 1 sat/vB"); free(u); return 0; }
    if ((n = pick(ncoins ? coins : NULL, ncoins, u, err, cap)) < 0) { free(u); return 0; }
    if (n < 2) { set_err(err, cap, "pick at least two coins to merge"); free(u); return 0; }
    for (int i = 0; i < n; i++) total += u[i].value;
    fee = fee_for(rate, n, 1);
    if (total - fee < DUST) { set_err(err, cap, "the fee would eat these coins"); free(u); return 0; }
    memset(&out, 0, sizeof(out));
    out.own_b = 1;
    out.own_i = first_unused(1, NULL);
    memcpy(out.spk, script_at(1, (int)out.own_i), (size_t)spk_len());
    out.len = (size_t)spk_len();
    out.value = total - fee;
    if (!make_psbt(u, n, &out, 1, res)) { set_err(err, cap, "out of memory"); free(u); return 0; }
    res->fee = fee;
    res->amount = out.value;
    free(u);
    return 1;
}

/* ---------------------------------------------------------------- RBF (BIP125) */

typedef struct { utxo in[64]; int nin; wout pay[16]; int npay; int64_t fee; double rate; } rbf_info;

static int replace_info(const uint8_t txid[32], rbf_info *r)
{
    wtx *t = find_tx(txid);
    int signals = 0;
    int64_t ins = 0, outs = 0;
    memset(r, 0, sizeof(*r));
    if (!t || t->height > 0 || t->v.nin > 64) return 0;
    for (int i = 0; i < t->v.nin; i++) if (t->v.in[i].seq < 0xFFFFFFFEu) signals = 1;
    if (!signals) return 0;
    /* something already spends its outputs: replacing would evict that too */
    for (int k = 0; k < W.ntx; k++)
        for (int i = 0; i < W.tx[k].v.nin; i++) if (!memcmp(W.tx[k].v.in[i].txid, txid, 32)) return 0;
    for (int i = 0; i < t->v.nin; i++) {
        wtx *p = find_tx(t->v.in[i].txid);
        int b; uint32_t ix;
        if (!p || t->v.in[i].vout >= (uint32_t)p->v.nout) return 0;
        if (!ours(p->v.out[t->v.in[i].vout].spk, p->v.out[t->v.in[i].vout].spk_len, &b, &ix)) return 0;
        r->in[r->nin].t = p; r->in[r->nin].vout = (int)t->v.in[i].vout;
        r->in[r->nin].value = p->v.out[t->v.in[i].vout].value;
        r->in[r->nin].b = b; r->in[r->nin].i = ix;
        ins += r->in[r->nin].value;
        r->nin++;
    }
    for (int o = 0; o < t->v.nout; o++) {
        int b; uint32_t ix;
        outs += t->v.out[o].value;
        if (ours(t->v.out[o].spk, t->v.out[o].spk_len, &b, &ix) && b == 1) continue;   /* change */
        if (r->npay >= 16 || t->v.out[o].spk_len > 42) return 0;
        r->pay[r->npay].value = t->v.out[o].value;
        memcpy(r->pay[r->npay].spk, t->v.out[o].spk, t->v.out[o].spk_len);
        r->pay[r->npay].len = t->v.out[o].spk_len;
        r->pay[r->npay].own_b = -1;
        if (ours(t->v.out[o].spk, t->v.out[o].spk_len, &b, &ix)) { r->pay[r->npay].own_b = b; r->pay[r->npay].own_i = ix; }
        r->npay++;
    }
    r->fee = ins - outs;
    r->rate = r->fee / vsize(t->v.nin, t->v.nout);
    return 1;
}

int wallet_replaceable(const uint8_t txid[32], double *rate)
{
    rbf_info *r = malloc(sizeof(rbf_info));
    int ok = r && replace_info(txid, r);
    if (ok && rate) *rate = r->rate;
    free(r);
    return ok;
}

int wallet_bump(const uint8_t txid[32], int rate, int cancel, wallet_built *res, char *err, size_t cap)
{
    rbf_info *r = malloc(sizeof(rbf_info));
    utxo *extra = malloc(sizeof(utxo) * MAX_UTXO), chosen[80];
    wout outs[18];
    int nextra, nch, nout = 0, ok = 0;
    int64_t fee = 0;
    uint32_t ci;
    memset(res, 0, sizeof(*res));
    if (!r || !extra) { set_err(err, cap, "out of memory"); goto done; }
    if (!replace_info(txid, r)) { set_err(err, cap, "that transaction can't be replaced"); goto done; }
    if (rate <= r->rate) {
        char m[60];
        snprintf(m, sizeof(m), "new fee must beat %.1f sat/vB", r->rate);
        set_err(err, cap, m);
        goto done;
    }
    /* coins we may add: unspent, not made by the one being replaced */
    nextra = utxos(extra, MAX_UTXO);
    for (int i = 0; i < nextra; ) {
        if (!memcmp(extra[i].t->txid, txid, 32)) extra[i] = extra[--nextra]; else i++;
    }
    qsort(extra, (size_t)nextra, sizeof(utxo), by_conf_value);
    memcpy(chosen, r->in, sizeof(utxo) * (size_t)r->nin);
    nch = r->nin;
    ci = first_unused(1, txid);
    for (int x = 0;;) {
        int64_t total = 0;
        double vs;
        int64_t need1, need2;
        for (int i = 0; i < nch; i++) total += chosen[i].value;
        if (cancel) {
            vs = vsize(nch, 1);
            need1 = (int64_t)ceil(rate * vs - 1e-9);
            if (r->fee + (int64_t)ceil(vs) > need1) need1 = r->fee + (int64_t)ceil(vs);
            if (total - need1 >= DUST) {
                memset(&outs[0], 0, sizeof(wout));
                outs[0].own_b = 1; outs[0].own_i = ci;
                memcpy(outs[0].spk, script_at(1, (int)ci), (size_t)spk_len());
                outs[0].len = (size_t)spk_len();
                outs[0].value = total - need1;
                nout = 1; fee = need1;
                break;
            }
        } else {
            int64_t pay = 0;
            for (int i = 0; i < r->npay; i++) pay += r->pay[i].value;
            /* BIP125: at least the old fee plus 1 sat/vB of the new size */
            vs = vsize(nch, r->npay + 1);
            need2 = (int64_t)ceil(rate * vs - 1e-9);
            if (r->fee + (int64_t)ceil(vs) > need2) need2 = r->fee + (int64_t)ceil(vs);
            if (total - pay - need2 >= DUST) {
                memcpy(outs, r->pay, sizeof(wout) * (size_t)r->npay);
                nout = r->npay;
                memset(&outs[nout], 0, sizeof(wout));
                outs[nout].own_b = 1; outs[nout].own_i = ci;
                memcpy(outs[nout].spk, script_at(1, (int)ci), (size_t)spk_len());
                outs[nout].len = (size_t)spk_len();
                outs[nout].value = total - pay - need2;
                nout++;
                fee = need2;
                break;
            }
            vs = vsize(nch, r->npay);
            need1 = (int64_t)ceil(rate * vs - 1e-9);
            if (r->fee + (int64_t)ceil(vs) > need1) need1 = r->fee + (int64_t)ceil(vs);
            if (total - pay >= need1) {
                memcpy(outs, r->pay, sizeof(wout) * (size_t)r->npay);
                nout = r->npay;
                fee = total - pay;                 /* small remainder goes to the fee */
                break;
            }
        }
        if (x >= nextra || nch >= 80) { set_err(err, cap, "not enough funds for that fee"); goto done; }
        chosen[nch++] = extra[x++];
    }
    if (!make_psbt(chosen, nch, outs, nout, res)) { set_err(err, cap, "out of memory"); goto done; }
    res->fee = fee;
    res->amount = outs[0].value;
    ok = 1;
done:
    free(r);
    free(extra);
    return ok;
}

/* ---------------------------------------------------------------- after signing */

static void record(const uint8_t *raw, size_t len, int local, const uint8_t *replaces)
{
    wtx *t;
    char *lab = NULL;
    if (replaces) {
        for (int i = 0; i < W.ntx; i++)
            if (!memcmp(W.tx[i].txid, replaces, 32)) {
                const char *l = wallet_tx_label(replaces);
                if (l[0]) lab = strdup(l);
                drop_tx(i);
                break;
            }
    }
    t = add_tx(raw, len, 0, (int64_t)time(NULL), local);
    if (t && lab) wallet_set_tx_label(t->txid, lab);
    free(lab);
    derive_gap();
    save();
    watch_skip_used(used_receive);
}

int wallet_broadcast(const uint8_t *raw, size_t len, const uint8_t *replaces, char *err, size_t cap)
{
    char *h = malloc(len * 2 + 1);
    cJSON *params, *r;
    if (!h) { set_err(err, cap, "out of memory"); return 0; }
    if (!connect_if_needed(err, cap)) { free(h); return 0; }
    hex(raw, len, h);
    params = cJSON_CreateArray();
    cJSON_AddItemToArray(params, cJSON_CreateString(h));
    free(h);
    r = el_call("blockchain.transaction.broadcast", params, err, cap);
    if (!r) {
        char m[200];
        snprintf(m, sizeof(m), "broadcast failed: %s", err);
        set_err(err, cap, m);
        return 0;
    }
    cJSON_Delete(r);
    record(raw, len, 0, replaces);
    return 1;
}

int wallet_outbox_save(const uint8_t *raw, size_t len, const uint8_t *replaces)
{
    char d[300], p[400], id[65], *h;
    FILE *f;
    tx_view v;
    if (!tx_view_parse(raw, len, &v)) return 0;
    txid_hex(v.txid, id);
    tx_view_free(&v);
    outbox_dir(d, sizeof(d));
    mkdir(plat_data_dir(), 0700);
    mkdir(d, 0700);
    if (replaces) {                                /* an unsent one that got bumped */
        char old[65];
        txid_hex(replaces, old);
        snprintf(p, sizeof(p), "%s/%s.hex", d, old);
        remove(p);
    }
    snprintf(p, sizeof(p), "%s/%s.hex", d, id);
    if (!(h = malloc(len * 2 + 1))) return 0;
    hex(raw, len, h);
    if (!(f = fopen(p, "wb"))) { free(h); return 0; }
    fputs(h, f);
    fclose(f);
    free(h);
    wallet_outbox_changed();
    record(raw, len, 1, replaces);
    return 1;
}
