/* Insert Coin - Switch Edition: the signer. See signer.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include "signer.h"
#include "settings.h"
#include "plat.h"
#include "bip39.h"
#include "ic.h"
#include "keys.h"
#include "watch.h"
#include "cJSON.h"
#include "policy.h"
#include <unistd.h>

static struct {
    int unlocked, decoy;
    char mnemonic[VAULT_SECRET_MAX + 1];
    char passphrase[VAULT_PP_MAX + 1];
    char network[16];
    char fp[9];
    hdkey master;            /* the seed's master private key, while unlocked */
    int pending;             /* the PIN was right; the login countdown runs */
    uint64_t ready_at;       /* plat_ticks() when it may open */
    uint64_t bypass_at;      /* when the bypass PIN was given (good for one change, 5 min) */
    int duress_set, wipe_set;  /* the other PINs, as this unlock found them (core/signer.py) */
    char game[12];           /* "", "game" or "game+wipe" */
} st;

static void forget(void)
{
    volatile char *p = (volatile char *)&st;
    for (size_t i = 0; i < sizeof(st); i++) p[i] = 0;
}

int signer_has_seed(void) { return vault_exists(); }
int signer_unlocked(void) { return st.unlocked; }
const char *signer_fingerprint(void) { return st.fp; }
const char *signer_network(void) { return st.unlocked ? st.network : settings.network; }
int signer_decoy(void) { return st.decoy; }
int signer_duress_set(void) { return st.duress_set; }
int signer_wipe_set(void) { return st.wipe_set; }
const char *signer_game_pin(void) { return st.game; }
void signer_note_pins(int duress, int wipe, const char *game)
{
    if (duress >= 0) st.duress_set = duress;
    if (wipe >= 0) st.wipe_set = wipe;
    if (game) snprintf(st.game, sizeof(st.game), "%s", game);
}

int signer_passphrase_stored(void)
{
    vault_info_t i;
    return vault_info(&i) ? i.pp_stored : 1;
}

/* words -> BIP39 indices; 0 if a word isn't in the list */
static int to_indices(const char *m, uint16_t *idx, int *n)
{
    char w[16], cand[9];
    int k = 0;
    while (*m) {
        int l = 0;
        uint16_t lo, hi;
        while (*m == ' ') m++;
        if (!*m) break;
        while (*m && *m != ' ' && l < 15) w[l++] = *m++;
        w[l] = 0;
        if (k >= 24) return 0;
        bip39_range(w, (uint8_t)l, &lo, &hi);
        if (hi - lo < 1) return 0;
        bip39_word(lo, cand);
        if (strcmp(cand, w)) return 0;
        idx[k++] = lo;
    }
    *n = k;
    ic_wipe(w, sizeof(w));
    ic_wipe(cand, sizeof(cand));
    return k == 12 || k == 18 || k == 24;
}

static void open_keys(void)
{
    uint16_t idx[24];
    uint8_t seed[64], f[4];
    int n;
    st.fp[0] = 0;
    if (!to_indices(st.mnemonic, idx, &n)) return;
    ic_wipe(idx, sizeof(idx));
    bip39_seed(st.mnemonic, st.passphrase, seed);
    if (hd_from_seed(seed, &st.master)) {
        hd_fingerprint(&st.master, f);
        snprintf(st.fp, sizeof(st.fp), "%02x%02x%02x%02x", f[0], f[1], f[2], f[3]);
    }
    ic_wipe(seed, sizeof(seed));
}

static int mainnet(void) { return network_mainnet(st.network); }

int signer_account_key(int kind, int n, hdkey *pub)
{
    uint32_t path[3];
    hdkey acct;
    int ok;
    if (!st.unlocked || !st.fp[0]) return 0;
    account_path(kind, n, mainnet(), path);
    ok = hd_path(&st.master, path, 3, &acct) && hd_public(&acct, pub);
    hd_wipe(&acct);
    return ok;
}

int signer_address(int kind, int n, int branch, uint32_t i, char *out)
{
    uint32_t path[5];
    hdkey k;
    uint8_t pub[33];
    int ok;
    if (!st.unlocked || !st.fp[0]) return 0;
    account_path(kind, n, mainnet(), path);
    path[3] = (uint32_t)branch;
    path[4] = i;
    ok = hd_path(&st.master, path, 5, &k) && hd_pub33(&k, pub) && address_of(kind, pub, mainnet(), out);
    hd_wipe(&k);
    return ok;
}

void signer_appdata_key(uint8_t out[32])
{
    char m[64];
    int n = snprintf(m, sizeof(m), "insert-coin-switch-appdata-v1:%s", st.network);
    hmac_sha256(st.master.key + 1, 32, (const uint8_t *)m, (uint32_t)n, out);
}

int signer_setup(const char *pin, const char *mnemonic, const char *network,
                 const char *passphrase, int store_passphrase)
{
    int r = vault_create(pin, mnemonic, network, store_passphrase ? passphrase : NULL, VAULT_DEFAULT_TRIES);
    if (r != V_OK) return r;
    forget();
    snprintf(st.mnemonic, sizeof(st.mnemonic), "%s", mnemonic);
    snprintf(st.passphrase, sizeof(st.passphrase), "%s", passphrase ? passphrase : "");
    snprintf(st.network, sizeof(st.network), "%s", network);
    open_keys();
    st.unlocked = 1;
    return V_OK;
}

int signer_unlock(const char *pin, const char *pp, int *tries_left)
{
    vault_unlocked u;
    vault_info_t info;
    int r = vault_unlock(pin, 1, &u, tries_left);
    if (r != V_OK) return r;
    forget();
    vault_info(&info);
    snprintf(st.mnemonic, sizeof(st.mnemonic), "%s", u.mnemonic);
    snprintf(st.passphrase, sizeof(st.passphrase), "%s", u.pp_null ? (pp ? pp : "") : u.passphrase);
    snprintf(st.network, sizeof(st.network), "%s", info.network);
    st.decoy = u.decoy;
    st.duress_set = u.duress_set;
    st.wipe_set = u.wipe_set;
    snprintf(st.game, sizeof(st.game), "%s", u.game);
    vault_forget(&u);
    {
        int wait = signer_countdown_s();
        if (wait) {               /* the wallet doesn't open yet */
            st.pending = 1;
            st.ready_at = plat_ticks() + (uint64_t)wait * PLAT_HZ;
            return V_WAIT;
        }
    }
    open_keys();
    st.unlocked = 1;
    return V_OK;
}

/* ---------------------------------------------------------------- login countdown */

int signer_countdown_s(void)
{
    char p[300], buf[64];
    FILE *f;
    size_t n;
    int v = 0;
    snprintf(p, sizeof(p), "%s/countdown.json", plat_data_dir());
    if (!(f = fopen(p, "rb"))) return 0;
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    if (strstr(buf, "\"seconds\"")) sscanf(strstr(buf, "\"seconds\"") + 9, " : %d", &v);
    return v >= 0 && v <= 24 * 3600 ? v : 0;
}

int signer_set_countdown(int seconds)
{
    char p[300], tmp[310];
    FILE *f;
    if (!(seconds == 0 || (seconds >= 60 && seconds <= 24 * 3600))) return 0;
    snprintf(p, sizeof(p), "%s/countdown.json", plat_data_dir());
    snprintf(tmp, sizeof(tmp), "%s.tmp", p);
    if (!(f = fopen(tmp, "wb"))) return 0;
    fprintf(f, "{\"seconds\": %d}\n", seconds);
    fclose(f);
    remove(p);
    return !rename(tmp, p);
}

int signer_login_wait(void)
{
    uint64_t now = plat_ticks();
    if (!st.pending) return -1;
    if (now >= st.ready_at) return 0;
    return (int)((st.ready_at - now + (PLAT_HZ - 1)) / PLAT_HZ);
}

int signer_finish_login(void)
{
    if (signer_login_wait() != 0) return 0;
    st.pending = 0;
    open_keys();
    st.unlocked = 1;
    return 1;
}

void signer_cancel_login(void) { forget(); }

int signer_check_pin(const char *pin, int *tries_left)
{
    vault_unlocked u;
    int r = vault_unlock(pin, 0, &u, tries_left);
    vault_forget(&u);
    return r;
}

#include "wallet.h"
#include "net.h"
void signer_lock(void) { el_close(); wallet_close(); watch_close(); forget(); }

void signer_wipe_device(void)
{
    char p[300];
    /* the app's encrypted data (accounts, labels) goes too, for every seed:
     * a wipe from the PIN screen happens locked, without the fingerprint */
    DIR *d = opendir(plat_data_dir());
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            size_t n = strlen(e->d_name);
            if ((!strncmp(e->d_name, "app-", 4) || !strncmp(e->d_name, "cache-", 6) ||
                 !strncmp(e->d_name, "cap-", 4)) && (n > 4 && (!strcmp(e->d_name + n - 4, ".dat") ||
                                                             (n > 8 && !strcmp(e->d_name + n - 8, ".dat.tmp"))))) {
                char f[600];
                snprintf(f, sizeof(f), "%s/%s", plat_data_dir(), e->d_name);
                remove(f);
            }
        }
        closedir(d);
    }
    snprintf(p, sizeof(p), "%s/outbox", plat_data_dir());   /* signed, not yet sent */
    if ((d = opendir(p))) {
        struct dirent *e;
        while ((e = readdir(d))) {
            char f[600];
            if (e->d_name[0] == '.') continue;
            snprintf(f, sizeof(f), "%s/%s", p, e->d_name);
            remove(f);
        }
        closedir(d);
        wallet_outbox_changed();
        rmdir(p);
    }
    watch_close();
    forget();
    vault_wipe();
    snprintf(p, sizeof(p), "%s/settings.json", plat_data_dir());
    remove(p);
}

int signer_words(char out[][9], int *n)
{
    uint16_t idx[24];
    if (!st.unlocked || signer_policy_locked() || !to_indices(st.mnemonic, idx, n)) return 0;
    for (int i = 0; i < *n; i++) bip39_word(idx[i], out[i]);
    ic_wipe(idx, sizeof(idx));
    return 1;
}

/* the seed as SeedSigner's Standard SeedQR digits (4 a word); 0 if it can't */
int signer_seedqr_digits(char out[97], int *n)
{
    uint16_t idx[24];
    if (!st.unlocked || signer_policy_locked() || !to_indices(st.mnemonic, idx, n)) return 0;
    for (int i = 0; i < *n; i++) snprintf(out + 4 * i, 5, "%04u", (unsigned)idx[i]);
    ic_wipe(idx, sizeof(idx));
    return 1;
}

/* ---------------------------------------------------------------- the online cap */
/* core/signer.py _cap_state: today's cap, what's been signed against it.
 * A new day starts the count again, but within one boot of the console only
 * after 20 hours on its tick counter too (the clock can be changed by anyone
 * holding the Switch; the counter can't). Kept sealed with the seed's key, so
 * editing the SD card can't raise it. */
#define CAP_DAY_TICKS (20ull * 3600 * PLAT_HZ)
#define CAP_SIGNED 64

typedef struct {
    int64_t cap, spent;
    char day[11];
    uint64_t reset_at;           /* plat_ticks() when the count restarted */
    int n;
    struct { char in[8][72]; int nin; int64_t cost; } signed_[CAP_SIGNED];
} cap_state;

static void cap_path(char *out, size_t n) { snprintf(out, n, "%s/cap-%s.dat", plat_data_dir(), st.fp); }

static void today(char out[11])
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(out, 11, "%Y-%m-%d", &tm);
}

static void cap_load(cap_state *c)
{
    char p[300], *js, day[11];
    cJSON *j = NULL, *x;
    uint64_t now = plat_ticks();
    memset(c, 0, sizeof(*c));
    cap_path(p, sizeof(p));
    if ((js = appdata_unseal(p, 1 << 20))) { j = cJSON_Parse(js); free(js); }
    if (j) {
        if (cJSON_IsNumber(x = cJSON_GetObjectItem(j, "cap"))) c->cap = (int64_t)x->valuedouble;
        if (cJSON_IsNumber(x = cJSON_GetObjectItem(j, "spent"))) c->spent = (int64_t)x->valuedouble;
        if (cJSON_IsString(x = cJSON_GetObjectItem(j, "day"))) snprintf(c->day, sizeof(c->day), "%s", x->valuestring);
        if (cJSON_IsNumber(x = cJSON_GetObjectItem(j, "reset_at"))) c->reset_at = (uint64_t)x->valuedouble;
        x = cJSON_GetObjectItem(j, "signed");
        for (cJSON *e = x ? x->child : NULL; e && c->n < CAP_SIGNED; e = e->next) {
            cJSON *in = cJSON_GetObjectItem(e, "in"), *cost = cJSON_GetObjectItem(e, "cost");
            int k = 0;
            for (cJSON *o = in ? in->child : NULL; o && k < 8; o = o->next)
                if (cJSON_IsString(o)) snprintf(c->signed_[c->n].in[k++], 72, "%s", o->valuestring);
            c->signed_[c->n].nin = k;
            c->signed_[c->n].cost = cJSON_IsNumber(cost) ? (int64_t)cost->valuedouble : 0;
            c->n++;
        }
        cJSON_Delete(j);
    }
    today(day);
    if (strcmp(c->day, day)) {
        int same_boot = c->reset_at && c->reset_at <= now;
        if (!same_boot || now - c->reset_at >= CAP_DAY_TICKS || !c->day[0]) {
            snprintf(c->day, sizeof(c->day), "%s", day);
            c->spent = 0;
            c->n = 0;
            c->reset_at = now;
        }
    }
}

static void cap_save(const cap_state *c)
{
    char p[300], *js;
    cJSON *j = cJSON_CreateObject(), *a = cJSON_CreateArray();
    cJSON_AddNumberToObject(j, "cap", (double)c->cap);
    cJSON_AddNumberToObject(j, "spent", (double)c->spent);
    cJSON_AddStringToObject(j, "day", c->day);
    cJSON_AddNumberToObject(j, "reset_at", (double)c->reset_at);
    for (int i = 0; i < c->n; i++) {
        cJSON *e = cJSON_CreateObject(), *in = cJSON_CreateArray();
        for (int k = 0; k < c->signed_[i].nin; k++) cJSON_AddItemToArray(in, cJSON_CreateString(c->signed_[i].in[k]));
        cJSON_AddItemToObject(e, "in", in);
        cJSON_AddNumberToObject(e, "cost", (double)c->signed_[i].cost);
        cJSON_AddItemToArray(a, e);
    }
    cJSON_AddItemToObject(j, "signed", a);
    js = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    cap_path(p, sizeof(p));
    if (js) appdata_seal(p, js);
    free(js);
}

/* what signing p adds to today's total: an RBF replacement spends coins
 * already signed for today, and only one can confirm, so that is credited */
static int64_t cap_cost(const cap_state *c, psbt *p, int64_t cost, int *replaced)
{
    int64_t credit = 0;
    *replaced = 0;
    for (int i = 0; i < c->n; i++) {
        int hit = 0;
        for (int k = 0; k < c->signed_[i].nin && !hit; k++)
            for (int j = 0; j < psbt_inputs(p) && !hit; j++) {
                uint8_t id[32]; uint32_t v; char op[72], hx[65];
                psbt_outpoint(p, j, id, &v);
                txid_hex(id, hx);
                snprintf(op, sizeof(op), "%s:%u", hx, (unsigned)v);
                hit = !strcmp(op, c->signed_[i].in[k]);
            }
        if (hit) { credit += c->signed_[i].cost; *replaced = 1; }
    }
    return cost - credit > 0 ? cost - credit : 0;
}

int64_t signer_cap(int64_t *spent)
{
    cap_state c;
    if (!st.unlocked || !st.fp[0]) { if (spent) *spent = 0; return 0; }
    cap_load(&c);
    if (spent) *spent = c.spent;
    return c.cap;
}

int signer_set_cap(int64_t sats)
{
    cap_state c;
    if (!st.unlocked || !st.fp[0] || sats < 0) return 0;
    cap_load(&c);
    if (sats > c.cap && signer_policy_locked()) return 0;   /* raising it needs the policy unlocked */
    c.cap = sats;
    cap_save(&c);
    return 1;
}

/* ---------------------------------------------------------------- the spending policy */

int signer_policy(policy_t *p)
{
    if (!st.unlocked || !st.fp[0]) { memset(p, 0, sizeof(*p)); return 0; }
    policy_load(p);
    return 1;
}

int signer_policy_locked(void)
{
    policy_t p;
    return signer_policy(&p) && policy_locked(&p);
}

int signer_check_bypass(const char *bp, int *tries_left)
{
    policy_t p;
    if (!signer_policy(&p)) return V_ERROR;
    if (policy_check_bypass(&p, bp)) { st.bypass_at = plat_ticks() + 1; vault_reset_tries(); return V_OK; }
    {
        int r = vault_count_wrong(tries_left);
        if (r == V_WIPED) signer_wipe_device();
        return r;
    }
}

/* a locked policy changes only right after its bypass PIN */
static const char *may_change(const policy_t *p)
{
    int ok = st.bypass_at && plat_ticks() - st.bypass_at < 300ull * PLAT_HZ;
    st.bypass_at = 0;
    if (p->damaged) return "the policy file is damaged: restore from your words to start over";
    if (p->has_bypass && !ok) return "the policy is locked: the bypass PIN first";
    return NULL;
}

const char *signer_policy_change(int field, int64_t value, const char *addr)
{
    policy_t p;
    const char *why;
    if (!signer_policy(&p)) return "the wallet is locked";
    if ((why = may_change(&p))) return why;
    if ((why = policy_change(&p, field, value, addr))) return why;
    return policy_save(&p) ? NULL : "couldn't save the policy";
}

const char *signer_set_totp(const char *secret, const char *code)
{
    policy_t p;
    const char *why;
    int64_t step = 0;
    if (!signer_policy(&p)) return "the wallet is locked";
    if (secret) {
        /* a current code from the phone, so a typo in the setup can't lock you out */
        if (strlen(secret) < 16 || strlen(secret) > 64) return "bad 2FA secret";
        if ((step = totp_verify(secret, code, 0, &why)) < 0) return why;
    }
    if ((why = may_change(&p))) return why;
    snprintf(p.totp, sizeof(p.totp), "%s", secret ? secret : "");
    p.last_step = step;
    return policy_save(&p) ? NULL : "couldn't save the policy";
}

const char *signer_set_bypass(const char *pin, const char *new_bp)
{
    policy_t p;
    const char *why;
    if (!signer_policy(&p)) return "the wallet is locked";
    if (strlen(new_bp) < 4 || !strcmp(new_bp, pin)) return "it must differ from your PIN (4+ characters)";
    if (vault_pin_in_use(new_bp)) return "that PIN is already in use";
    if ((why = may_change(&p))) return why;
    if (!policy_set_bypass(&p, new_bp)) return "couldn't save the policy";
    return policy_save(&p) ? NULL : "couldn't save the policy";
}

const char *signer_clear_bypass(void)
{
    policy_t p;
    const char *why;
    if (!signer_policy(&p)) return "the wallet is locked";
    if ((why = may_change(&p))) return why;
    p.has_bypass = 0;
    return policy_save(&p) ? NULL : "couldn't save the policy";
}

int signer_is_bypass(const char *pin)
{
    policy_t p;
    return signer_policy(&p) && p.has_bypass && policy_check_bypass(&p, pin);
}

/* the policy's view of a PSBT (core/signer.py describe / sign) */
static void policy_view(policy_t *pol, psbt *p, psbt_summary *S, char *why, size_t cap, int *needs, int64_t *added, int *rep)
{
    policy_send sends[64];
    int ns = 0;
    int64_t credit = 0;
    *rep = 0;
    policy_day(pol);
    for (int i = 0; i < S->nout && ns < 64; i++)
        if (S->outs[i].kind == OUT_SEND) { sends[ns].addr = S->outs[i].addr; sends[ns].sats = S->outs[i].sats; ns++; }
    for (int i = 0; i < pol->nsigned; i++) {
        int hit = 0;
        for (int k = 0; k < pol->signed_[i].nin && !hit; k++)
            for (int j = 0; j < psbt_inputs(p) && !hit; j++) {
                uint8_t id[32]; uint32_t v; char op[72], hx[65];
                psbt_outpoint(p, j, id, &v);
                txid_hex(id, hx);
                snprintf(op, sizeof(op), "%s:%u", hx, (unsigned)v);
                hit = !strcmp(op, pol->signed_[i].in[k]);
            }
        if (hit) { credit += pol->signed_[i].cost; *rep = 1; }
    }
    *added = S->spend + S->fee - credit > 0 ? S->spend + S->fee - credit : 0;
    policy_check(pol, sends, ns, S->spend, S->fee, S->fee_rate, (int64_t)time(NULL), *added, *rep, why, cap, needs);
}

/* ---------------------------------------------------------------- PSBTs */

int signer_psbt_check(psbt *p, psbt_summary **out, char *err, size_t cap)
{
    cap_state c;
    psbt_summary *S;
    int rep;
    if (!st.unlocked || !st.fp[0]) { snprintf(err, cap, "the wallet is locked"); return 0; }
    if (!psbt_describe(p, &st.master, mainnet(), out, err, cap)) return 0;
    S = *out;
    cap_load(&c);
    S->online = plat_net_up();
    S->cap = c.cap;
    S->cap_spent = c.spent;
    S->cap_cost = cap_cost(&c, p, S->spend + S->fee, &rep);
    S->replaces_signed = rep;
    S->cap_ok = !S->online || S->cap_cost <= c.cap - c.spent;
    {
        policy_t pol;
        int64_t added;
        int prep;
        policy_load(&pol);
        policy_view(&pol, p, S, S->blocked, sizeof(S->blocked), &S->needs_code, &added, &prep);
        if (prep) S->replaces_signed = 1;
        if (S->blocked[0]) S->cap_ok = 0;     /* YES greyed, the reason shown */
    }
    return 1;
}

int signer_psbt_sign(psbt *p, const char *code, char *err, size_t cap)
{
    cap_state c;
    int online = plat_net_up(), rep, k, needs, prep;
    int64_t added, padded, step = -1;
    psbt_summary *S;
    policy_t pol;
    char why[100];
    if (!st.unlocked || !st.fp[0]) { snprintf(err, cap, "the wallet is locked"); return 0; }
    /* checked again now: the network may have come up since the confirm screen */
    if (!psbt_describe(p, &st.master, mainnet(), &S, err, cap)) return 0;
    cap_load(&c);
    added = cap_cost(&c, p, S->spend + S->fee, &rep);
    if (online && added > c.cap - c.spent) {
        char left[32];
        snprintf(left, sizeof(left), "%lld", (long long)(c.cap - c.spent > 0 ? c.cap - c.spent : 0));
        snprintf(err, cap, "over today's online cap (%s sats left); " RADIO_TURN_OFF_SHORT " to sign", left);
        return 0;
    }
    policy_load(&pol);
    policy_view(&pol, p, S, why, sizeof(why), &needs, &padded, &prep);
    if (why[0]) {
        for (char *q = why; *q; q++) if (*q >= 'A' && *q <= 'Z') *q += 32;
        snprintf(err, cap, "spending policy: %s", why);
        return 0;
    }
    if (needs) {
        const char *w;
        if (!code || !*code) { snprintf(err, cap, "2FA code needed"); return 0; }
        if ((step = totp_verify(pol.totp, code, pol.last_step, &w)) < 0) { snprintf(err, cap, "%s", w); return 0; }
    }
    k = psbt_sign(p, &st.master, err, cap);
    if (k == psbt_inputs(p) && (S->spend || step >= 0)) {
        if (S->spend) {
            for (int i = 0; i < pol.nsigned; ) {
                int hit = 0;
                for (int a = 0; a < pol.signed_[i].nin && !hit; a++)
                    for (int j = 0; j < psbt_inputs(p) && !hit; j++) {
                        uint8_t id[32]; uint32_t v; char op[72], hx[65];
                        psbt_outpoint(p, j, id, &v);
                        txid_hex(id, hx);
                        snprintf(op, sizeof(op), "%s:%u", hx, (unsigned)v);
                        hit = !strcmp(op, pol.signed_[i].in[a]);
                    }
                if (hit) pol.signed_[i] = pol.signed_[--pol.nsigned]; else i++;
            }
            if (pol.nsigned == 32) { memmove(pol.signed_, pol.signed_ + 1, sizeof(pol.signed_[0]) * 31); pol.nsigned--; }
            pol.signed_[pol.nsigned].nin = 0;
            for (int j = 0; j < psbt_inputs(p) && j < 8; j++) {
                uint8_t id[32]; uint32_t v; char hx[65];
                psbt_outpoint(p, j, id, &v);
                txid_hex(id, hx);
                snprintf(pol.signed_[pol.nsigned].in[pol.signed_[pol.nsigned].nin++], 72, "%s:%u", hx, (unsigned)v);
            }
            pol.signed_[pol.nsigned].cost = S->spend + S->fee;
            pol.nsigned++;
            pol.spent += padded;
            if (!prep) pol.last_sign = (int64_t)time(NULL);
        }
        if (step >= 0) pol.last_step = step;
        if (!pol.damaged && (policy_active(&pol) || pol.has_bypass || pol.nsigned)) policy_save(&pol);
    }
    if (k == psbt_inputs(p) && online) {
        /* RBF: the replaced one's entry goes, this one's comes in */
        for (int i = 0; i < c.n; ) {
            int hit = 0;
            for (int a = 0; a < c.signed_[i].nin && !hit; a++)
                for (int j = 0; j < psbt_inputs(p) && !hit; j++) {
                    uint8_t id[32]; uint32_t v; char op[72], hx[65];
                    psbt_outpoint(p, j, id, &v);
                    txid_hex(id, hx);
                    snprintf(op, sizeof(op), "%s:%u", hx, (unsigned)v);
                    hit = !strcmp(op, c.signed_[i].in[a]);
                }
            if (hit) c.signed_[i] = c.signed_[--c.n]; else i++;
        }
        if (c.n == CAP_SIGNED) { memmove(c.signed_, c.signed_ + 1, sizeof(c.signed_[0]) * (CAP_SIGNED - 1)); c.n--; }
        c.signed_[c.n].nin = 0;
        for (int j = 0; j < psbt_inputs(p) && j < 8; j++) {
            uint8_t id[32]; uint32_t v; char hx[65];
            psbt_outpoint(p, j, id, &v);
            txid_hex(id, hx);
            snprintf(c.signed_[c.n].in[c.signed_[c.n].nin++], 72, "%s:%u", hx, (unsigned)v);
        }
        c.signed_[c.n].cost = S->spend + S->fee;
        c.n++;
        c.spent += added;
        cap_save(&c);
    }
    return k;
}
