/* Insert Coin - Switch Edition: the watch-only wallet. See watch.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "watch.h"
#include "keys.h"
#include "signer.h"
#include "vault.h"
#include "plat.h"
#include "../third_party/cjson/cJSON.h"
#include "mbedtls/gcm.h"

#define MAX_LABELS 256
static const char MAGIC[5] = { 'I', 'C', 'A', 'D', '1' };
static const char AAD[] = "insert-coin-switch-appdata-v1";

static struct {
    int open, n, active;
    account_t acc[MAX_ACCOUNTS];
    uint32_t current[MAX_ACCOUNTS];
    hdkey pub[MAX_ACCOUNTS];          /* m/purpose'/coin'/n' (public) */
    int mainnet;
    struct { char addr[96]; char text[61]; } label[MAX_LABELS];
    int nlabels;
} w;

static void zero(void *p, size_t n)
{
    volatile uint8_t *v = p;
    while (n--) *v++ = 0;
}

static void path(char *out, size_t cap)
{
    snprintf(out, cap, "%s/app-%s-%s.dat", plat_data_dir(), signer_fingerprint(), signer_network());
}

static const char *kind_id(int kind) { return kind == KIND_TR ? "tr" : "wpkh"; }

/* ---------------------------------------------------------------- sealed files */

int appdata_seal(const char *p, const char *js)
{
    char tmp[320];
    uint8_t key[32], iv[12], *buf;
    size_t n = strlen(js);
    FILE *f;
    mbedtls_gcm_context g;
    int ok;
    buf = malloc(5 + 12 + n + 16);
    if (!buf) return 0;
    signer_appdata_key(key);
    plat_random(iv, 12);
    memcpy(buf, MAGIC, 5);
    memcpy(buf + 5, iv, 12);
    mbedtls_gcm_init(&g);
    ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
         mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, n, iv, 12, (const uint8_t *)AAD, sizeof(AAD) - 1,
                                   (const uint8_t *)js, buf + 17, 16, buf + 17 + n) == 0;
    mbedtls_gcm_free(&g);
    zero(key, 32);
    if (ok) {
        mkdir(plat_data_dir(), 0700);
        snprintf(tmp, sizeof(tmp), "%s.tmp", p);
        ok = 0;
        if ((f = fopen(tmp, "wb"))) {
            ok = fwrite(buf, 1, 17 + n + 16, f) == 17 + n + 16;
            fclose(f);
            if (ok) { remove(p); ok = !rename(tmp, p); }
            else remove(tmp);
        }
    }
    free(buf);
    return ok;
}

char *appdata_unseal(const char *p, size_t limit)
{
    FILE *f;
    long n;
    uint8_t key[32], *buf = NULL;
    char *js = NULL;
    mbedtls_gcm_context g;
    int ok;
    if (!(f = fopen(p, "rb"))) {
        char tmp[320];
        snprintf(tmp, sizeof(tmp), "%s.tmp", p);
        if (!(f = fopen(tmp, "rb"))) return NULL;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 33 || (size_t)n > limit || !(buf = malloc((size_t)n)) || fread(buf, 1, (size_t)n, f) != (size_t)n ||
        memcmp(buf, MAGIC, 5)) { fclose(f); free(buf); return NULL; }
    fclose(f);
    js = calloc(1, (size_t)n);
    signer_appdata_key(key);
    mbedtls_gcm_init(&g);
    ok = js && mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
         mbedtls_gcm_auth_decrypt(&g, (size_t)n - 33, buf + 5, 12, (const uint8_t *)AAD, sizeof(AAD) - 1,
                                  buf + n - 16, 16, buf + 17, (uint8_t *)js) == 0;
    mbedtls_gcm_free(&g);
    zero(key, 32);
    free(buf);
    if (!ok) { if (js) { zero(js, (size_t)n); free(js); } return NULL; }
    return js;
}

/* ---------------------------------------------------------------- saving */

static void save(void)
{
    cJSON *j = cJSON_CreateObject(), *a = cJSON_CreateArray(), *cur = cJSON_CreateObject(), *lb = cJSON_CreateObject();
    char *js, id[16], p[300];
    for (int i = 0; i < w.n; i++) {
        snprintf(id, sizeof(id), "%s:%d", kind_id(w.acc[i].kind), w.acc[i].n);
        if (i) {                                   /* MAIN isn't stored */
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "id", id);
            cJSON_AddStringToObject(o, "name", w.acc[i].name);
            cJSON_AddItemToArray(a, o);
        }
        cJSON_AddNumberToObject(cur, id, w.current[i]);
        if (i == w.active) cJSON_AddStringToObject(j, "active", id);
    }
    cJSON_AddItemToObject(j, "accounts", a);
    cJSON_AddItemToObject(j, "current", cur);
    for (int i = 0; i < w.nlabels; i++) cJSON_AddStringToObject(lb, w.label[i].addr, w.label[i].text);
    cJSON_AddItemToObject(j, "labels", lb);
    js = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!js) return;
    path(p, sizeof(p));
    appdata_seal(p, js);
    zero(js, strlen(js));
    free(js);
}

static int parse_id(const char *id, int *kind, int *n)
{
    if (!strncmp(id, "wpkh:", 5)) { *kind = KIND_WPKH; *n = atoi(id + 5); }
    else if (!strncmp(id, "tr:", 3)) { *kind = KIND_TR; *n = atoi(id + 3); }
    else return 0;
    return *n >= 0 && *n <= 999;
}

static int find(int kind, int n)
{
    for (int i = 0; i < w.n; i++) if (w.acc[i].kind == kind && w.acc[i].n == n) return i;
    return -1;
}

static int add_account(int kind, int n, const char *name)
{
    if (w.n >= MAX_ACCOUNTS) return -1;
    if (!signer_account_key(kind, n, &w.pub[w.n])) return -1;
    w.acc[w.n].kind = kind;
    w.acc[w.n].n = n;
    snprintf(w.acc[w.n].name, sizeof(w.acc[w.n].name), "%s", name);
    w.current[w.n] = 0;
    return w.n++;
}

static void load(void)
{
    char p[300], *js;
    cJSON *j = NULL, *x;
    path(p, sizeof(p));
    js = appdata_unseal(p, 1 << 20);
    if (js) { j = cJSON_Parse(js); zero(js, strlen(js)); free(js); }
    if (!j) return;
    x = cJSON_GetObjectItem(j, "accounts");
    for (cJSON *o = x ? x->child : NULL; o; o = o->next) {
        cJSON *id = cJSON_GetObjectItem(o, "id"), *nm = cJSON_GetObjectItem(o, "name");
        int kind, num;
        if (cJSON_IsString(id) && cJSON_IsString(nm) && parse_id(id->valuestring, &kind, &num) && find(kind, num) < 0)
            add_account(kind, num, nm->valuestring);
    }
    x = cJSON_GetObjectItem(j, "current");
    for (cJSON *o = x ? x->child : NULL; o; o = o->next) {
        int kind, num, i;
        if (cJSON_IsNumber(o) && o->valuedouble >= 0 && o->valuedouble < 2147483648.0 &&
            parse_id(o->string, &kind, &num) && (i = find(kind, num)) >= 0)
            w.current[i] = (uint32_t)o->valuedouble;
    }
    x = cJSON_GetObjectItem(j, "active");
    if (cJSON_IsString(x)) {
        int kind, num, i;
        if (parse_id(x->valuestring, &kind, &num) && (i = find(kind, num)) >= 0) w.active = i;
    }
    x = cJSON_GetObjectItem(j, "labels");
    for (cJSON *o = x ? x->child : NULL; o && w.nlabels < MAX_LABELS; o = o->next)
        if (cJSON_IsString(o) && strlen(o->string) < sizeof(w.label[0].addr)) {
            snprintf(w.label[w.nlabels].addr, sizeof(w.label[0].addr), "%s", o->string);
            snprintf(w.label[w.nlabels].text, sizeof(w.label[0].text), "%s", o->valuestring);
            w.nlabels++;
        }
    cJSON_Delete(j);
}

/* ---------------------------------------------------------------- public */

int watch_open(void)
{
    watch_close();
    w.mainnet = network_mainnet(signer_network());
    if (add_account(KIND_WPKH, 0, "Main") != 0) return 0;
    load();
    w.open = 1;
    return 1;
}

void watch_close(void) { zero(&w, sizeof(w)); }

int watch_count(void) { return w.n; }
const account_t *watch_account(int i) { return i >= 0 && i < w.n ? &w.acc[i] : NULL; }
int watch_active(void) { return w.active; }

int watch_switch(int i)
{
    if (i < 0 || i >= w.n) return 0;
    w.active = i;
    save();
    return 1;
}

const char *watch_label_of(const account_t *a)
{
    static char s[24];
    if (a->kind == KIND_WPKH && a->n == 0) return "Main";
    snprintf(s, sizeof(s), "%s #%d", a->kind == KIND_TR ? "Taproot" : "Segwit", a->n);
    return s;
}

int watch_next_number(int kind)
{
    for (int n = kind == KIND_WPKH ? 1 : 0; n <= 999; n++) if (find(kind, n) < 0) return n;
    return -1;
}

int watch_add(int kind, const char *name)
{
    int n = watch_next_number(kind), i;
    if (n < 0) return -1;
    i = add_account(kind, n, name);
    if (i >= 0) { w.active = i; save(); }
    return i;
}

int watch_hide(int i)
{
    if (i <= 0 || i >= w.n) return 0;           /* MAIN stays */
    for (int k = i; k < w.n - 1; k++) {
        w.acc[k] = w.acc[k + 1];
        w.current[k] = w.current[k + 1];
        w.pub[k] = w.pub[k + 1];
    }
    w.n--;
    zero(&w.pub[w.n], sizeof(w.pub[0]));
    if (w.active == i) w.active = 0;
    else if (w.active > i) w.active--;
    save();
    return 1;
}

int watch_address(int branch, uint32_t i, char *addr)
{
    hdkey b, c;
    uint8_t pub[33];
    int ok;
    if (!w.open) return 0;
    ok = hd_child(&w.pub[w.active], (uint32_t)branch, &b) && hd_child(&b, i, &c) &&
         hd_pub33(&c, pub) && address_of(w.acc[w.active].kind, pub, w.mainnet, addr);
    hd_wipe(&b);
    hd_wipe(&c);
    return ok;
}

/* which receive addresses the wallet has seen used (wallet.c, after a sync) */
static int (*used_fn)(uint32_t i);

static int used(uint32_t i) { return used_fn && used_fn(i); }

void watch_skip_used(int (*fn)(uint32_t i))
{
    uint32_t i;
    used_fn = fn;
    if (!w.open) return;
    i = w.current[w.active];
    while (used(i)) i++;          /* keeps showing one until it receives coins */
    if (i != w.current[w.active]) { w.current[w.active] = i; save(); }
}

const hdkey *watch_account_pub(void) { return w.open ? &w.pub[w.active] : NULL; }

int watch_receive(uint32_t *index, char *addr)
{
    watch_skip_used(used_fn);
    *index = w.current[w.active];
    return watch_address(0, *index, addr);
}

int watch_new_receive(uint32_t *index, char *addr, const char **why)
{
    uint32_t i = w.current[w.active] + 1, first = 0;
    while (used(i)) i++;
    while (used(first)) first++;
    if (i - first >= STOP_GAP) { *why = "too many unused addresses; use one first"; return 0; }
    w.current[w.active] = i;
    save();
    *index = i;
    return watch_address(0, i, addr);
}

const char *watch_label(const char *addr)
{
    for (int i = 0; i < w.nlabels; i++) if (!strcmp(w.label[i].addr, addr)) return w.label[i].text;
    return "";
}

void watch_set_label(const char *addr, const char *text)
{
    int i;
    for (i = 0; i < w.nlabels; i++) if (!strcmp(w.label[i].addr, addr)) break;
    if (!text[0]) {                               /* empty: remove it */
        if (i < w.nlabels) { w.label[i] = w.label[--w.nlabels]; zero(&w.label[w.nlabels], sizeof(w.label[0])); }
    } else {
        if (i == w.nlabels) { if (w.nlabels >= MAX_LABELS) return; w.nlabels++; }
        snprintf(w.label[i].addr, sizeof(w.label[i].addr), "%s", addr);
        snprintf(w.label[i].text, sizeof(w.label[i].text), "%s", text);
    }
    save();
}

const char *watch_account_key(char *out)
{
    hd_serialize(&w.pub[w.active], w.mainnet, out);
    return out;
}

void watch_descriptor(char *desc, char *key, int cap)
{
    char xpub[120];
    const account_t *a = &w.acc[w.active];
    hd_serialize(&w.pub[w.active], w.mainnet, xpub);
    snprintf(key, (size_t)cap, "[%s/%d'/%d'/%d']%s", signer_fingerprint(), a->kind == KIND_TR ? 86 : 84,
             w.mainnet ? 0 : 1, a->n, xpub);
    snprintf(desc, (size_t)cap, "%s(%s/<0;1>/*)", a->kind == KIND_TR ? "tr" : "wpkh", key);
}
