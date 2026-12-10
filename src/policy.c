/* Insert Coin - Switch Edition: the spending policy. See policy.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "policy.h"
#include "signer.h"
#include "watch.h"
#include "theme.h"
#include "plat.h"
#include "cJSON.h"
#include "vault.h"
#include "argon2.h"
#include "mbedtls/md.h"

#define DAY_TICKS (20ull * 3600 * PLAT_HZ)

static void path(char *out, size_t n) { snprintf(out, n, "%s/policy-%s.dat", plat_data_dir(), signer_fingerprint()); }

static void defaults(policy_t *p)
{
    memset(p, 0, sizeof(*p));
    p->max_fee = POLICY_MAX_FEE_DEFAULT;
}

void policy_load(policy_t *p)
{
    char f[300], *js;
    cJSON *j, *x;
    FILE *t;
    defaults(p);
    path(f, sizeof(f));
    if (!(t = fopen(f, "rb"))) {
        char tmp[320];
        snprintf(tmp, sizeof(tmp), "%s.tmp", f);
        if (!(t = fopen(tmp, "rb"))) return;          /* no policy */
    }
    fclose(t);
    js = appdata_unseal(f, 1 << 20);
    j = js ? cJSON_Parse(js) : NULL;
    free(js);
    if (!j) { p->damaged = 1; return; }               /* fail closed */
#define NUM(name, field) if (cJSON_IsNumber(x = cJSON_GetObjectItem(j, name))) p->field = (int64_t)x->valuedouble
    NUM("per_tx", per_tx);
    NUM("per_day", per_day);
    NUM("totp_above", totp_above);
    NUM("spent", spent);
    NUM("last_sign", last_sign);
    NUM("last_step", last_step);
    if (cJSON_IsNumber(x = cJSON_GetObjectItem(j, "cooldown_s"))) p->cooldown_s = x->valueint;
    if (cJSON_IsNumber(x = cJSON_GetObjectItem(j, "max_fee"))) p->max_fee = x->valueint;
    if (cJSON_IsNumber(x = cJSON_GetObjectItem(j, "reset_at"))) p->reset_at = (uint64_t)x->valuedouble;
    p->allow_on = cJSON_IsTrue(cJSON_GetObjectItem(j, "allow_on"));
    if (cJSON_IsString(x = cJSON_GetObjectItem(j, "totp"))) snprintf(p->totp, sizeof(p->totp), "%s", x->valuestring);
    if (cJSON_IsString(x = cJSON_GetObjectItem(j, "day"))) snprintf(p->day, sizeof(p->day), "%s", x->valuestring);
    x = cJSON_GetObjectItem(j, "allow");
    for (cJSON *o = x ? x->child : NULL; o && p->nallow < POLICY_MAX_ALLOW; o = o->next)
        if (cJSON_IsString(o)) snprintf(p->allow[p->nallow++], 96, "%s", o->valuestring);
    if ((x = cJSON_GetObjectItem(j, "bypass")) && cJSON_IsObject(x)) {
        cJSON *s = cJSON_GetObjectItem(x, "salt"), *h = cJSON_GetObjectItem(x, "hash"),
              *tt = cJSON_GetObjectItem(x, "t"), *m = cJSON_GetObjectItem(x, "m");
        if (cJSON_IsString(s) && cJSON_IsString(h) && cJSON_IsNumber(tt) && cJSON_IsNumber(m) &&
            b64_decode(s->valuestring, p->bp_salt, 16) == 16 && b64_decode(h->valuestring, p->bp_hash, 32) == 32) {
            p->has_bypass = 1;
            p->bp_t = (uint32_t)tt->valueint;
            p->bp_m = (uint32_t)m->valueint;
        } else {
            p->damaged = 1;
        }
    }
    x = cJSON_GetObjectItem(j, "signed");
    for (cJSON *e = x ? x->child : NULL; e && p->nsigned < 32; e = e->next) {
        cJSON *in = cJSON_GetObjectItem(e, "in"), *c = cJSON_GetObjectItem(e, "cost");
        int k = 0;
        for (cJSON *o = in ? in->child : NULL; o && k < 8; o = o->next)
            if (cJSON_IsString(o)) snprintf(p->signed_[p->nsigned].in[k++], 72, "%s", o->valuestring);
        p->signed_[p->nsigned].nin = k;
        p->signed_[p->nsigned].cost = cJSON_IsNumber(c) ? (int64_t)c->valuedouble : 0;
        p->nsigned++;
    }
    cJSON_Delete(j);
}

int policy_save(const policy_t *p)
{
    char f[300], *js;
    cJSON *j = cJSON_CreateObject(), *a = cJSON_CreateArray(), *sg = cJSON_CreateArray();
    int ok;
    cJSON_AddNumberToObject(j, "per_tx", (double)p->per_tx);
    cJSON_AddNumberToObject(j, "per_day", (double)p->per_day);
    cJSON_AddNumberToObject(j, "cooldown_s", p->cooldown_s);
    cJSON_AddNumberToObject(j, "max_fee", p->max_fee);
    cJSON_AddNumberToObject(j, "totp_above", (double)p->totp_above);
    cJSON_AddBoolToObject(j, "allow_on", p->allow_on);
    for (int i = 0; i < p->nallow; i++) cJSON_AddItemToArray(a, cJSON_CreateString(p->allow[i]));
    cJSON_AddItemToObject(j, "allow", a);
    if (p->totp[0]) cJSON_AddStringToObject(j, "totp", p->totp); else cJSON_AddNullToObject(j, "totp");
    if (p->has_bypass) {
        cJSON *b = cJSON_CreateObject();
        char s[32], h[64];
        b64_encode(p->bp_salt, 16, s);
        b64_encode(p->bp_hash, 32, h);
        cJSON_AddStringToObject(b, "salt", s);
        cJSON_AddStringToObject(b, "hash", h);
        cJSON_AddNumberToObject(b, "t", p->bp_t);
        cJSON_AddNumberToObject(b, "m", p->bp_m);
        cJSON_AddItemToObject(j, "bypass", b);
    } else {
        cJSON_AddNullToObject(j, "bypass");
    }
    cJSON_AddStringToObject(j, "day", p->day);
    cJSON_AddNumberToObject(j, "spent", (double)p->spent);
    cJSON_AddNumberToObject(j, "last_sign", (double)p->last_sign);
    cJSON_AddNumberToObject(j, "last_step", (double)p->last_step);
    cJSON_AddNumberToObject(j, "reset_at", (double)p->reset_at);
    for (int i = 0; i < p->nsigned; i++) {
        cJSON *e = cJSON_CreateObject(), *in = cJSON_CreateArray();
        for (int k = 0; k < p->signed_[i].nin; k++) cJSON_AddItemToArray(in, cJSON_CreateString(p->signed_[i].in[k]));
        cJSON_AddItemToObject(e, "in", in);
        cJSON_AddNumberToObject(e, "cost", (double)p->signed_[i].cost);
        cJSON_AddItemToArray(sg, e);
    }
    cJSON_AddItemToObject(j, "signed", sg);
    js = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!js) return 0;
    path(f, sizeof(f));
    ok = appdata_seal(f, js);
    memset(js, 0, strlen(js));
    free(js);
    return ok;
}

int policy_active(const policy_t *p)
{
    return p->per_tx || p->per_day || p->cooldown_s || p->allow_on || p->totp[0] ||
           p->max_fee != POLICY_MAX_FEE_DEFAULT;
}

int policy_locked(const policy_t *p) { return p->has_bypass || p->damaged; }

void policy_day(policy_t *p)
{
    char today[11];
    time_t t = time(NULL);
    struct tm tm;
    uint64_t now = plat_ticks();
    localtime_r(&t, &tm);
    strftime(today, sizeof(today), "%Y-%m-%d", &tm);
    if (strcmp(p->day, today)) {
        int same_boot = p->reset_at && p->reset_at <= now;
        if (!same_boot || now - p->reset_at >= DAY_TICKS || !p->day[0]) {
            snprintf(p->day, sizeof(p->day), "%s", today);
            p->spent = 0;
            p->nsigned = 0;
            p->reset_at = now;
        }
    }
}

const char *policy_change(policy_t *p, int field, int64_t v, const char *addr)
{
    switch (field) {
    case POL_PER_TX: case POL_PER_DAY: case POL_TOTP_ABOVE:
        if (v < 0 || v > 2100000000000000LL) return "amount out of range";
        if (field == POL_PER_TX) p->per_tx = v;
        else if (field == POL_PER_DAY) p->per_day = v;
        else p->totp_above = v;
        return NULL;
    case POL_COOLDOWN:
        if (v < 0 || v > 7 * 86400) return "cooldown must be 0 to 7 days";
        p->cooldown_s = (int)v;
        return NULL;
    case POL_MAX_FEE:
        if (v < 2 || v > 5000) return "max fee must be 2 to 5000 sat/vB";
        p->max_fee = (int)v;
        return NULL;
    case POL_ALLOW_ON:
        if (v && !p->nallow) return "add an address first";
        p->allow_on = v ? 1 : 0;
        return NULL;
    case POL_ALLOW_ADD:
        for (int i = 0; i < p->nallow; i++) if (!strcmp(p->allow[i], addr)) return "already on the list";
        if (p->nallow >= POLICY_MAX_ALLOW) return "at most 50 addresses";
        snprintf(p->allow[p->nallow++], 96, "%s", addr);
        return NULL;
    case POL_ALLOW_REMOVE: {
        int i;
        for (i = 0; i < p->nallow; i++) if (!strcmp(p->allow[i], addr)) break;
        if (i == p->nallow) return "not on the list";
        memmove(p->allow[i], p->allow[i + 1], (size_t)(p->nallow - i - 1) * 96);
        p->nallow--;
        if (!p->nallow) p->allow_on = 0;
        return NULL;
    }
    }
    return "unknown policy setting";
}

static void sats(int64_t v, char *out)
{
    if (!v) strcpy(out, "no limit");
    else { fmt_sats(v, 0, out); strcat(out, " sats"); }
}

void policy_describe(int field, int64_t v, const char *addr, char *out, size_t cap)
{
    char s[40];
    size_t l = addr ? strlen(addr) : 0;
    switch (field) {
    case POL_PER_TX: sats(v, s); snprintf(out, cap, "Per payment: %s", s); break;
    case POL_PER_DAY: sats(v, s); snprintf(out, cap, "Per day: %s", s); break;
    case POL_COOLDOWN:
        if (!v) snprintf(out, cap, "Cooldown: off"); else snprintf(out, cap, "Cooldown: %d min", (int)(v / 60));
        break;
    case POL_MAX_FEE: snprintf(out, cap, "Max fee: %d sat/vB", (int)v); break;
    case POL_ALLOW_ON: snprintf(out, cap, "Allow-list: %s", v ? "ON" : "OFF"); break;
    case POL_ALLOW_ADD: snprintf(out, cap, "Allow %.14s...%s", addr, l > 6 ? addr + l - 6 : addr); break;
    case POL_ALLOW_REMOVE: snprintf(out, cap, "Remove %.14s...%s", addr, l > 6 ? addr + l - 6 : addr); break;
    case POL_TOTP_ABOVE:
        if (!v) snprintf(out, cap, "2FA: every payment");
        else { fmt_sats(v, 0, s); snprintf(out, cap, "2FA above %s sats", s); }
        break;
    default: snprintf(out, cap, "?");
    }
}

void policy_check(const policy_t *p, const policy_send *sends, int nsends, int64_t spend, int64_t fee,
                  double fee_rate, int64_t now, int64_t day_cost, int replaces,
                  char *why, size_t cap, int *needs)
{
    char s[40];
    why[0] = 0;
    *needs = 0;
    if (p->damaged) { snprintf(why, cap, "SPENDING POLICY FILE DAMAGED"); return; }
    if (day_cost < 0) day_cost = spend + fee;
    if (fee_rate > p->max_fee) snprintf(why, cap, "FEE OVER YOUR MAX (%d SAT/VB)", p->max_fee);
    else if (p->per_tx && spend > p->per_tx) {
        fmt_sats(p->per_tx, 0, s);
        snprintf(why, cap, "OVER YOUR PER-PAYMENT LIMIT (%s SATS)", s);
    } else if (p->per_day && spend && p->spent + day_cost > p->per_day) {
        fmt_sats(p->per_day - p->spent > 0 ? p->per_day - p->spent : 0, 0, s);
        snprintf(why, cap, "OVER TODAY'S LIMIT (%s SATS LEFT)", s);
    } else if (p->cooldown_s && spend && !replaces && p->last_sign && now - p->last_sign < p->cooldown_s) {
        snprintf(why, cap, "COOLDOWN: WAIT %d MIN", (int)((p->cooldown_s - (now - p->last_sign)) / 60 + 1));
    } else if (p->allow_on) {
        for (int i = 0; i < nsends; i++) {
            int ok = 0;
            for (int k = 0; k < p->nallow; k++) if (!strcmp(p->allow[k], sends[i].addr)) ok = 1;
            if (!ok) { snprintf(why, cap, "ADDRESS NOT ON YOUR ALLOW-LIST"); break; }
        }
    }
    *needs = p->totp[0] && spend > 0 && spend > p->totp_above;
}

/* ---------------------------------------------------------------- TOTP */

static const char B32[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

void totp_new_secret(char out[33])
{
    uint8_t r[20];
    uint32_t acc = 0;
    int bits = 0, k = 0;
    plat_random(r, 20);
    for (int i = 0; i < 20; i++) {
        acc = acc << 8 | r[i];
        bits += 8;
        while (bits >= 5) { bits -= 5; out[k++] = B32[acc >> bits & 31]; }
    }
    out[k] = 0;
    memset(r, 0, sizeof(r));
}

static int b32_decode(const char *s, uint8_t *out, int max)
{
    uint32_t acc = 0;
    int bits = 0, n = 0;
    for (; *s; s++) {
        const char *q = strchr(B32, *s >= 'a' && *s <= 'z' ? *s - 32 : *s);
        if (*s == '=') break;
        if (!q || !*s) return -1;
        acc = acc << 5 | (uint32_t)(q - B32);
        bits += 5;
        if (bits >= 8) { bits -= 8; if (n >= max) return -1; out[n++] = (uint8_t)(acc >> bits); }
    }
    return n;
}

void totp_code(const char *secret, int64_t step, char out[7])
{
    uint8_t key[64], msg[8], mac[20];
    int kl = b32_decode(secret, key, sizeof(key)), o;
    uint32_t code;
    for (int i = 0; i < 8; i++) msg[i] = (uint8_t)((uint64_t)step >> (56 - 8 * i));
    mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), key, kl < 0 ? 0 : (size_t)kl, msg, 8, mac);
    o = mac[19] & 0x0f;
    code = ((uint32_t)(mac[o] & 0x7f) << 24 | (uint32_t)mac[o + 1] << 16 | (uint32_t)mac[o + 2] << 8 | mac[o + 3]) % 1000000u;
    snprintf(out, 7, "%06u", (unsigned)code);
    memset(key, 0, sizeof(key));
}

int totp_uri(const char *secret, char *out, size_t cap)
{
    return snprintf(out, cap, "otpauth://totp/Insert%%20Coin?secret=%s&issuer=Insert%%20Coin", secret);
}

int clock_ok(void) { return (int64_t)time(NULL) >= CLOCK_FLOOR; }

int64_t totp_verify(const char *secret, const char *code, int64_t last_step, const char **why)
{
    int64_t here = (int64_t)time(NULL) / TOTP_STEP;
    const int64_t steps[3] = { here, here - 1, here + 1 };
    if (!clock_ok()) { *why = "the clock isn't set: go Online once to set it"; return -1; }
    if (strlen(code) != 6 || strspn(code, "0123456789") != 6) { *why = "type the 6-digit code from your phone"; return -1; }
    for (int i = 0; i < 3; i++) {
        char c[7];
        int diff = 0;
        if (steps[i] <= last_step) continue;
        totp_code(secret, steps[i], c);
        for (int k = 0; k < 6; k++) diff |= c[k] ^ code[k];
        if (!diff) return steps[i];
    }
    *why = "wrong 2FA code";
    return -1;
}

/* ---------------------------------------------------------------- bypass PIN */

int policy_set_bypass(policy_t *p, const char *pin)
{
    uint32_t t, m;
    vault_cost(&t, &m);
    plat_random(p->bp_salt, 16);
    if (argon2id_hash_raw(t, m, 4, pin, strlen(pin), p->bp_salt, 16, p->bp_hash, 32) != ARGON2_OK) return 0;
    p->bp_t = t;
    p->bp_m = m;
    p->has_bypass = 1;
    return 1;
}

int policy_check_bypass(const policy_t *p, const char *pin)
{
    uint8_t h[32];
    int diff = 0;
    if (!p->has_bypass) return 0;
    if (argon2id_hash_raw(p->bp_t, p->bp_m, 4, pin, strlen(pin), p->bp_salt, 16, h, 32) != ARGON2_OK) return 0;
    for (int i = 0; i < 32; i++) diff |= h[i] ^ p->bp_hash[i];
    memset(h, 0, sizeof(h));
    return !diff;
}
