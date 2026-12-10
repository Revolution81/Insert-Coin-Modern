/* Insert Coin - Switch Edition: SEND › SIGN PSBT FILE, offline signing
 * (ui/flow.py sign_external, ui/secure_flows.py sign / ConfirmSendScreen).
 *
 * Sparrow (with this wallet's watch-only export) makes the payment and saves
 * the PSBT on the SD card, in /switch/InsertCoin/psbt/ (/3ds/... on a 3DS) or at the top of the
 * card. The signer reads it, checks every input against the seed and shows
 * what it does on its own CONFIRM SEND screen (gold shield). YES signs it;
 * the signed PSBT goes next to the original as NAME-signed.psbt and on
 * screen as an animated BBQr for Sparrow's camera.
 *
 * Switch keys on CONFIRM SEND: up/down choose YES / NO, A picks, B is NO,
 * X shows every full address (the Cardputer's TAB). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <dirent.h>
#include <sys/stat.h>
#include "secure.h"
#include "widgets.h"
#include "signer.h"
#include "psbt.h"
#include "plat.h"
#include "wallet.h"
#include "settings.h"
#include "net.h"

#define MAX_FILES 32

static char files[MAX_FILES][300];
static char names[MAX_FILES][40];
static char sizes[MAX_FILES][24];
static long mtimes[MAX_FILES];
static int nfiles;

static void psbt_dir(char *out, size_t cap) { snprintf(out, cap, "%s/psbt", plat_data_dir()); }

static int ends_with(const char *s, const char *end)
{
    size_t a = strlen(s), b = strlen(end);
    return a >= b && !strcasecmp(s + a - b, end);
}

static void scan_dir(const char *dir)
{
    char d[300];
    DIR *h;
    struct dirent *e;
    snprintf(d, sizeof(d), "%s/", dir);
    h = opendir(d);
    if (!h) return;
    while ((e = readdir(h)) && nfiles < MAX_FILES) {
        struct stat stt;
        char path[300];
        if (!ends_with(e->d_name, ".psbt") || ends_with(e->d_name, "-signed.psbt")) continue;
        if (snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= (int)sizeof(path)) continue;
        if (stat(path, &stt) || !S_ISREG(stt.st_mode)) continue;
        strcpy(files[nfiles], path);
        if (strlen(e->d_name) > 22) snprintf(names[nfiles], sizeof(names[0]), "%.19s...", e->d_name);
        else snprintf(names[nfiles], sizeof(names[0]), "%s", e->d_name);
        if (stt.st_size < 1024) snprintf(sizes[nfiles], sizeof(sizes[0]), "%ld B", (long)stt.st_size);
        else snprintf(sizes[nfiles], sizeof(sizes[0]), "%ld KB", (long)(stt.st_size + 1023) / 1024);
        mtimes[nfiles] = (long)stt.st_mtime;
        nfiles++;
    }
    closedir(h);
}

/* newest first */
static void sort_files(void)
{
    for (int i = 1; i < nfiles; i++)
        for (int j = i; j > 0 && (mtimes[j] > mtimes[j - 1] ||
                                  (mtimes[j] == mtimes[j - 1] && strcmp(names[j], names[j - 1]) < 0)); j--) {
            char t[300]; long m;
            strcpy(t, files[j]); strcpy(files[j], files[j - 1]); strcpy(files[j - 1], t);
            strcpy(t, names[j]); strcpy(names[j], names[j - 1]); strcpy(names[j - 1], t);
            strcpy(t, sizes[j]); strcpy(sizes[j], sizes[j - 1]); strcpy(sizes[j - 1], t);
            m = mtimes[j]; mtimes[j] = mtimes[j - 1]; mtimes[j - 1] = m;
        }
}

static void zero_free(void *p, size_t n)
{
    volatile uint8_t *v = p;
    while (n--) *v++ = 0;
    free(p);
}

static void fail(const char *why)
{
    static char line[200];
    static const char *L[1];
    snprintf(line, sizeof(line), "%s", why);
    if (line[0] >= 'a' && line[0] <= 'z') line[0] -= 32;
    if (line[0] && line[strlen(line) - 1] != '.') strncat(line, ".", sizeof(line) - strlen(line) - 1);
    L[0] = line;
    ui_push(message_screen("NOT SIGNED", L, 1, NULL, B_RED, NULL, NULL));
}

/* ---------------------------------------------------------------- CONFIRM SEND (signer) */

typedef struct {
    screen s;
    psbt *p;
    psbt_summary *sum;
    char title[20];
    char path[300];              /* a PSBT file; "" for a payment made here */
    int sel;                     /* 0 YES, 1 NO */
    uint8_t replaces[32];        /* RBF: the payment this replaces */
    int has_replaces;
    char label[61];
} confirm_s;

static void short_addr(const char *a, char *out)
{
    size_t n = strlen(a);
    if (n <= 18) strcpy(out, a);
    else sprintf(out, "%.8s...%s", a, a + n - 6);
}

static int sends(const psbt_summary *s)
{
    int k = 0;
    for (int i = 0; i < s->nout; i++) if (s->outs[i].kind != OUT_CHANGE) k++;
    return k;
}

/* a payment out of the wallet (the title); self and change aren't */
static int has_send(const psbt_summary *s)
{
    for (int i = 0; i < s->nout; i++) if (s->outs[i].kind == OUT_SEND) return 1;
    return 0;
}

static void conf_render(screen *s, int frame)
{
    confirm_s *c = (confirm_s *)s;
    const psbt_summary *S = c->sum;
    char v[4][64], btc[32], sats[32];
    const char *keys[4];
    uint32_t cols[4];
    const char *items[2] = { c->sum->cap_ok ? "YES" : "--", "NO" };
    const char *q = "Sign this?";
    int nsend = sends(S), first = -1;
    screen_bg(s, 0);
    t_window(4, 20, W - 5, 114, c->title, S->cap_ok && !S->nwarn ? B_GOLD : B_RED);
    for (int i = 0; i < S->nout; i++) if (S->outs[i].kind != OUT_CHANGE) { first = i; break; }
    fmt_sats(S->fee, 0, sats);
    if (nsend) {
        char sa[40];
        short_addr(S->outs[first].addr, sa);
        if (nsend > 1) snprintf(v[0], sizeof(v[0]), "%s +%d", sa, nsend - 1);
        else snprintf(v[0], sizeof(v[0]), "%s", sa);
        fmt_btc(S->spend, btc);
        snprintf(v[1], sizeof(v[1]), "%s BTC", btc);
        snprintf(v[2], sizeof(v[2]), "%g sat/vB %s", S->fee_rate, sats);
        fmt_btc(S->spend + S->fee, btc);
        snprintf(v[3], sizeof(v[3]), "%s BTC", btc);
        keys[0] = "TO"; keys[1] = "AMOUNT"; keys[2] = "FEE"; keys[3] = "TOTAL";
        cols[0] = PAL_LIGHT; cols[1] = PAL_GOLD; cols[2] = PAL_LIGHT; cols[3] = PAL_GOLD;
    } else {                     /* nothing leaves: coins merged into your own */
        int64_t kept = 0;
        for (int i = 0; i < S->nout; i++) kept += S->outs[i].sats;
        snprintf(v[0], sizeof(v[0]), "YOUR WALLET");
        snprintf(v[1], sizeof(v[1]), "%d COINS INTO %d", S->nin, S->nout);
        snprintf(v[2], sizeof(v[2]), "%g sat/vB %s", S->fee_rate, sats);
        fmt_btc(kept, btc);
        snprintf(v[3], sizeof(v[3]), "%s BTC", btc);
        keys[0] = "TO"; keys[1] = "MERGE"; keys[2] = "FEE"; keys[3] = "YOU KEEP";
        cols[0] = PAL_GREEN; cols[1] = PAL_LIGHT; cols[2] = PAL_LIGHT; cols[3] = PAL_GOLD;
    }
    for (int i = 0; i < 4; i++) {
        t_text(14, 32 + i * 15, keys[i], &FONT_BODY, PAL_GREY, 1, ALIGN_LEFT);
        t_text(88, 32 + i * 15, v[i], &FONT_BODY, cols[i], 1, ALIGN_LEFT);
    }
    if (S->blocked[0]) {
        char n[110];
        snprintf(n, sizeof(n), "%s", S->blocked);
        n[52] = 0;
        t_text(14, 98, n, &FONT_TINY, PAL_RED, 1, ALIGN_LEFT);
    } else if (!S->cap_ok) {
        char n[80], left[32];
        fmt_sats(S->cap - S->cap_spent > 0 ? S->cap - S->cap_spent : 0, 0, left);
        snprintf(n, sizeof(n), "OVER ONLINE CAP (%s LEFT). AIRPLANE MODE.", left);
        n[52] = 0;
        t_text(14, 98, n, &FONT_TINY, PAL_RED, 1, ALIGN_LEFT);
    } else if (S->nwarn) {
        char n[60];
        int k;
        memcpy(n, S->warnings[0], 52);
        n[52] = 0;
        for (k = 0; n[k]; k++) if (n[k] >= 'a' && n[k] <= 'z') n[k] -= 32;
        t_text(14, 98, n, &FONT_TINY, PAL_RED, 1, ALIGN_LEFT);
    } else if (nsend) {
        t_text(14, 98, "X: SHOW FULL ADDRESS", &FONT_TINY, PAL_GREY, 1, ALIGN_LEFT);
    }
    t_window(4, 120, 214, H - 4, NULL, B_LIGHT);
    t_text(14, 129, q, &FONT_BODY, PAL_WHITE, 1, ALIGN_LEFT);
    t_menu(220, 120, W - 5, H - 4, items, 2, c->sel, 1, NULL, frame, B_LIGHT, 16);
}

static void full_addresses(confirm_s *c)
{
    static char lines[24][100];
    static const char *L[24];
    int n = 0;
    for (int i = 0; i < c->sum->nout && n + 3 <= 24; i++) {
        const psbt_outsum *o = &c->sum->outs[i];
        char sats[32];
        int len = (int)strlen(o->addr), k = 0;
        if (o->kind == OUT_CHANGE) continue;
        for (int g = 0; g < len && k < 95; g += 4) {
            if (g) lines[n][k++] = ' ';
            for (int j = g; j < g + 4 && j < len; j++) lines[n][k++] = o->addr[j];
        }
        lines[n][k] = 0;
        L[n] = lines[n]; n++;
        fmt_sats(o->sats, 0, sats);
        snprintf(lines[n], sizeof(lines[0]), "%s sats", sats);
        L[n] = lines[n]; n++;
        lines[n][0] = 0;
        L[n] = lines[n]; n++;
    }
    if (n) ui_push(message_screen("FULL ADDRESS", L, n, NULL, B_LIGHT, NULL, NULL));
}

static void write_signed(const char *src, const uint8_t *d, size_t n, char *name_out, size_t cap)
{
    char out[320], tmp[330];
    const char *base;
    FILE *f;
    size_t l = strlen(src);
    snprintf(out, sizeof(out), "%.*s-signed.psbt", (int)(l - 5), src);
    snprintf(tmp, sizeof(tmp), "%s.tmp", out);
    base = strrchr(out, '/');
    base = base ? base + 1 : out;
    if (strlen(base) >= cap) { memcpy(name_out, base, cap - 1); name_out[cap - 1] = 0; }
    else strcpy(name_out, base);
    f = fopen(tmp, "wb");
    if (!f) { name_out[0] = 0; return; }
    if (fwrite(d, 1, n, f) != n) { fclose(f); remove(tmp); name_out[0] = 0; return; }
    fclose(f);
    remove(out);                 /* FAT can't rename over a file */
    if (rename(tmp, out)) { remove(tmp); name_out[0] = 0; }
}

typedef struct { confirm_s *c; int ok; char err[160]; uint8_t *bin; size_t len; const char *code; } sign_job;

static void sign_work(void *a)
{
    sign_job *j = a;
    int k = signer_psbt_sign(j->c->p, j->code, j->err, sizeof(j->err));
    j->ok = k == j->c->sum->nin && !j->err[0];
    if (j->ok) j->bin = psbt_serialize(j->c->p, &j->len);
    if (j->ok && !j->bin) { j->ok = 0; snprintf(j->err, sizeof(j->err), "out of memory"); }
}

/* ---------------------------------------------------------------- a payment made here */

typedef struct { uint8_t *raw; size_t len; uint8_t replaces[32]; int has_replaces; int ok; char err[200]; } send_job;

static void send_work(void *a)
{
    send_job *j = a;
    j->ok = wallet_broadcast(j->raw, j->len, j->has_replaces ? j->replaces : NULL, j->err, sizeof(j->err));
}

static void outbox_qr(const uint8_t *raw, size_t len, const char *title, const char *first)
{
    char **frames = NULL;
    int nf = bbqr_encode_max(raw, len, 'T', 560, &frames);
    const char *L[3] = { first, "", "Or scan this QR with another wallet to send it now." };
    if (nf > 1) { bbqr_free(frames, nf); nf = bbqr_encode(raw, len, 'T', &frames); }
    if (nf) { ui_push(anim_qr_screen(title, frames, nf, L, 3)); bbqr_free(frames, nf); }
    else ui_push(message_screen(title, L, 1, NULL, B_GOLD, NULL, NULL));
}

static void send_signed(confirm_s *c)
{
    char err[200] = "", id[65];
    uint8_t txid[32];
    size_t len;
    uint8_t *raw = psbt_finalize(c->p, &len, txid, err, sizeof(err));
    send_job j;
    if (!raw) { ui_pop(); fail(err); return; }
    txid_hex(txid, id);
    if (c->label[0]) wallet_set_tx_label(txid, c->label);
    memset(&j, 0, sizeof(j));
    j.raw = raw; j.len = len;
    j.has_replaces = c->has_replaces;
    memcpy(j.replaces, c->replaces, 32);
    if (settings.online && net_link_up()) {
        ui_home();               /* frees the confirm screen and the PSBT */
        ui_job("SENDING...", send_work, NULL, &j);
        if (j.ok) {
            static char l3[40], l4[40];
            static const char *L[5];
            snprintf(l3, sizeof(l3), "%.32s", id);
            snprintf(l4, sizeof(l4), "%s", id + 32);
            L[0] = "Broadcast to the network."; L[1] = ""; L[2] = "TXID"; L[3] = l3; L[4] = l4;
            ui_push(message_screen("SENT!", L, 5, "QUEST DONE", B_GOLD, NULL, NULL));
        } else {
            static char l0[240];
            wallet_outbox_save(raw, len, j.has_replaces ? j.replaces : NULL);
            snprintf(l0, sizeof(l0), "Not sent: %.150s. It's in the outbox and sends itself at the next sync.", j.err);
            outbox_qr(raw, len, "SAVED TO OUTBOX", l0);
        }
    } else {
        wallet_outbox_save(raw, len, c->has_replaces ? c->replaces : NULL);
        ui_home();
        outbox_qr(raw, len, "SAVED TO OUTBOX", "Sends itself when you go Online.");
    }
    zero_free(raw, len);
}

static void sign_with(confirm_s *c, const char *code);

/* PHONE 2FA: the code before signing; a wrong one stays here */
static const char *code_ok(void *a, const char *text)
{
    confirm_s *c = a;
    static char err[80];
    if (strlen(text) != 6) return "Type the 6 digits";
    {
        char why[160];
        const char *w;
        policy_t pol;
        signer_policy(&pol);
        if (totp_verify(pol.totp, text, pol.last_step, &w) < 0) {
            snprintf(why, sizeof(why), "%s", w);
            if (why[0] >= 'a' && why[0] <= 'z') why[0] -= 32;
            snprintf(err, sizeof(err), "%.60s", why);
            return err;
        }
    }
    {
        char code[7];
        snprintf(code, sizeof(code), "%s", text);
        ui_pop();                /* the code screen */
        sign_with(c, code);
    }
    return NULL;
}

static void conf_yes(confirm_s *c)
{
    if (c->sum->needs_code) {
        text_opts o = { "0123456789", NULL, 0 };
        screen *t = text_screen_ex("PHONE 2FA", "Code from your phone:", TK_NUMBER, 0, 6, "", code_ok, c, &o);
        t->signer = 1;
        ui_push(t);
        return;
    }
    sign_with(c, NULL);
}

static void sign_with(confirm_s *c, const char *code)
{
    sign_job j;
    char **frames = NULL, saved[80], l0[120];
    int nf;
    memset(&j, 0, sizeof(j));
    j.c = c;
    j.code = code;
    ui_job("SIGNING...", sign_work, NULL, &j);
    if (!j.ok) {
        ui_pop();                /* the confirm screen: nothing was signed */
        fail(j.err[0] ? j.err : "could not sign every input");
        return;
    }
    if (!c->path[0]) { send_signed(c); free(j.bin); return; }
    if (!strcmp(c->path, "qr:")) {               /* scanned: it goes back the same way */
        nf = bbqr_encode(j.bin, j.len, 'P', &frames);
        zero_free(j.bin, j.len);
        ui_home();
        if (nf) {
            const char *L[1] = { "Scan this with the app that made the PSBT, then broadcast from there." };
            ui_push(anim_qr_screen("SIGNED PSBT", frames, nf, L, 1));
            bbqr_free(frames, nf);
        } else fail("too big to show as a QR");
        return;
    }
    write_signed(c->path, j.bin, j.len, saved, sizeof(saved));
    nf = bbqr_encode(j.bin, j.len, 'P', &frames);
    free(j.bin);
    ui_home();                   /* frees the confirm screen and the PSBT */
    if (saved[0]) snprintf(l0, sizeof(l0), "Saved on the SD card as %s.", saved);
    else snprintf(l0, sizeof(l0), "Couldn't save it on the SD card.");
    if (nf) {
        const char *L[2] = { l0, "Or scan this with the app that made the PSBT, then broadcast from there." };
        ui_push(anim_qr_screen("SIGNED PSBT", frames, nf, L, 2));
        bbqr_free(frames, nf);
    } else {
        const char *L[3] = { "SIGNED.", l0, "Open it in the app that made the PSBT, then broadcast from there." };
        ui_push(message_screen("SIGNED PSBT", L + 1, 2, "SIGNED", saved[0] ? B_GOLD : B_RED, NULL, NULL));
    }
}

static void conf_handle(screen *s, const event *e)
{
    confirm_s *c = (confirm_s *)s;
    if (e->kind == EV_NAV && (e->value == NAV_UP || e->value == NAV_DOWN || e->value == NAV_LEFT ||
                              e->value == NAV_RIGHT)) {
        c->sel ^= 1;
    } else if (e->kind == EV_HOTKEY && e->value == 'X') {
        full_addresses(c);
    } else if (e->kind == EV_SELECT) {
        if (c->sel == 1) ui_pop();
        else if (c->sum->cap_ok) conf_yes(c);
    } else if (e->kind == EV_BACK || e->kind == EV_HOME) {
        ui_pop();
    } else if (e->kind == EV_TAP) {
        if (e->x >= 220 && e->y >= 126 && e->y < 162) {
            int row = (e->y - 126) / 16;
            if (row == c->sel) { if (row) ui_pop(); else if (c->sum->cap_ok) conf_yes(c); }
            else c->sel = row;
        } else if (e->y >= 26 && e->y < 44 && sends(c->sum)) {
            full_addresses(c);
        }
    }
}

static void conf_destroy(screen *s)
{
    confirm_s *c = (confirm_s *)s;
    psbt_free(c->p);
    free(c);
}

/* ---------------------------------------------------------------- open a file */

typedef struct { const char *path; const uint8_t *data; size_t len; psbt *p; psbt_summary *sum; char err[160]; } check_job;

static void check_work(void *a)
{
    check_job *j = a;
    FILE *f = fopen(j->path, "rb");
    uint8_t *d;
    long n;
    if (!f) { snprintf(j->err, sizeof(j->err), "can't open the file"); return; }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > (long)PSBT_MAX_BYTES) {
        fclose(f);
        snprintf(j->err, sizeof(j->err), n <= 0 ? "the file is empty" : "too big for a PSBT");
        return;
    }
    d = malloc((size_t)n);
    if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) {
        fclose(f); free(d);
        snprintf(j->err, sizeof(j->err), "can't read the file");
        return;
    }
    fclose(f);
    j->p = psbt_parse(d, (size_t)n, j->err, sizeof(j->err));
    free(d);
    if (j->p && !signer_psbt_check(j->p, &j->sum, j->err, sizeof(j->err))) {
        psbt_free(j->p);
        j->p = NULL;
    }
}

static void push_confirm(check_job *jp, const char *path, const uint8_t *replaces, const char *label)
{
    check_job j = *jp;
    confirm_s *c;
    const psbt_summary *S;
    c = calloc(1, sizeof(*c));
    c->s.title = "CONFIRM SEND";
    c->s.mode = SCR_MENU;
    c->s.signer = 1;
    c->s.render = conf_render;
    c->s.handle = conf_handle;
    c->s.destroy = conf_destroy;
    c->p = j.p;
    c->sum = j.sum;
    c->sel = 1;                  /* the cursor starts on NO */
    snprintf(c->path, sizeof(c->path), "%s", path ? path : "");
    if (replaces) { memcpy(c->replaces, replaces, 32); c->has_replaces = 1; }
    if (label) snprintf(c->label, sizeof(c->label), "%s", label);
    S = c->sum;
    if (S->replaces_signed || replaces) snprintf(c->title, sizeof(c->title), "REPLACE TX");
    else if (!S->spend && !has_send(S)) snprintf(c->title, sizeof(c->title), "MOVE TO SELF");
    else if (S->acct_kind == KIND_WPKH && S->acct_n == 0) snprintf(c->title, sizeof(c->title), "CONFIRM SEND");
    else snprintf(c->title, sizeof(c->title), "%s #%d", S->acct_kind == KIND_TR ? "TAPROOT" : "SEGWIT", S->acct_n);
    c->s.title = c->title;
    ui_push(&c->s);
}

static void open_file(void *a)
{
    check_job j;
    memset(&j, 0, sizeof(j));
    j.path = files[(int)(intptr_t)a];
    ui_job("CHECKING TX...", check_work, NULL, &j);
    if (!j.p) { fail(j.err); return; }
    push_confirm(&j, j.path, NULL, NULL);
}

static void check_mem(void *a)
{
    check_job *j = a;
    j->p = psbt_parse(j->data, j->len, j->err, sizeof(j->err));
    if (j->p && !signer_psbt_check(j->p, &j->sum, j->err, sizeof(j->err))) {
        psbt_free(j->p);
        j->p = NULL;
    }
}

void sign_payment(const uint8_t *psbt_bytes, size_t len, const uint8_t *replaces, const char *label)
{
    check_job j;
    memset(&j, 0, sizeof(j));
    j.data = psbt_bytes;
    j.len = len;
    ui_job("CHECKING TX...", check_mem, NULL, &j);
    if (!j.p) { fail(j.err); return; }
    push_confirm(&j, NULL, replaces, label);
}

/* a PSBT from the camera: signed, then shown as an animated QR to scan back */
void sign_scanned(const uint8_t *psbt_bytes, size_t len)
{
    check_job j;
    memset(&j, 0, sizeof(j));
    j.data = psbt_bytes;
    j.len = len;
    ui_job("CHECKING TX...", check_mem, NULL, &j);
    if (!j.p) { fail(j.err); return; }
    push_confirm(&j, "qr:", NULL, NULL);
}

/* ---------------------------------------------------------------- SIGN PSBT FILE */

void sign_start(void)
{
    char dir[300];
    menu_item it[MAX_FILES];
    psbt_dir(dir, sizeof(dir));
    mkdir(dir, 0700);
    nfiles = 0;
    scan_dir(dir);
    if (plat_sd_root()) scan_dir(plat_sd_root());
    sort_files();
    if (!nfiles) {
        static const char *L[] = {
            "Make the payment in Sparrow with this wallet's watch-only export "
            "(SETUP > FILES > EXPORT WATCH-ONLY).",
            "",
            "Save the PSBT on the SD card in " DATA_DIR_SHOWN "psbt/ or at the "
            "top of the card, then come back here.",
        };
        ui_push(message_screen("NO PSBT FILES", L, 3, NULL, B_LIGHT, NULL, NULL));
        return;
    }
    memset(it, 0, sizeof(it));
    for (int i = 0; i < nfiles; i++)
        it[i] = (menu_item){ names[i], open_file, (void *)(intptr_t)i, sizes[i], PAL_GREY, NULL };
    ui_push(menu_screen("SIGN PSBT", it, nfiles, NULL, 0, 1));
}
