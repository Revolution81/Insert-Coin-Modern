/* Insert Coin - Switch Edition: Online mode (ui/flow.py mode_screen,
 * send_flow, history_screen, tx_detail, replace_flow, CoinsScreen,
 * consolidate_flow; settings SERVER and ONLINE CAP).
 *
 * The Switch can't turn its own Wi-Fi off, so the modes are the app's:
 * Online, it connects to the Electrum server and sends; Vault, it never
 * connects. The signer looks at the real network either way: while the
 * console is online it signs at most the day's online cap (0 at first:
 * receive only), and Airplane Mode lifts that for big payments.
 *
 * Syncing runs in front of you (SYNCING...): when going online, after
 * unlocking in Online mode, after sending, and with - on the home screen. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include "secure.h"
#include "widgets.h"
#include "signer.h"
#include "settings.h"
#include "wallet.h"
#include "watch.h"
#include "psbt.h"
#include "net.h"
#include "plat.h"
#include "camera.h"

static char net_error[80];

static void upper(char *s) { for (; *s; s++) if (*s >= 'a' && *s <= 'z') *s -= 32; }

static void ago(int64_t s, char *out, size_t n)
{
    if (s < 0) s = 0;
    if (s < 60) snprintf(out, n, "JUST NOW");
    else if (s < 3600) snprintf(out, n, "%d MIN AGO", (int)(s / 60));
    else if (s < 86400) snprintf(out, n, "%d HR AGO", (int)(s / 3600));
    else snprintf(out, n, "%d DAY%s AGO", (int)(s / 86400), s / 86400 > 1 ? "S" : "");
}

static void ago_short(int64_t s, char *out, size_t n)
{
    static const struct { int64_t size; char unit; } U[] = {
        { 365 * 86400, 'Y' }, { 7 * 86400, 'W' }, { 86400, 'D' }, { 3600, 'H' }, { 60, 'M' } };
    if (s < 0) s = 0;
    for (int i = 0; i < 5; i++)
        if (s >= U[i].size) { snprintf(out, n, "%lld%c AGO", (long long)(s / U[i].size), U[i].unit); return; }
    snprintf(out, n, "NOW");
}

static void oops(const char *title, const char *why)
{
    static char line[240];
    static const char *L[1];
    snprintf(line, sizeof(line), "%s", why);
    if (line[0] >= 'a' && line[0] <= 'z') line[0] -= 32;
    L[0] = line;
    ui_push(message_screen(title, L, 1, NULL, B_RED, NULL, NULL));
}

/* ---------------------------------------------------------------- sync */

typedef struct { int ok; char err[160]; } sync_job;

static void sync_work(void *a)
{
    sync_job *j = a;
    j->ok = wallet_load() && wallet_sync(j->err, sizeof(j->err));
}

void online_sync(int quiet)
{
    sync_job j;
    if (!settings.online) return;
    memset(&j, 0, sizeof(j));
    ui_job("SYNCING...", sync_work, NULL, &j);
    if (j.ok) net_error[0] = 0;
    else {
        snprintf(net_error, sizeof(net_error), "%.79s", j.err);
        if (!quiet) oops("NET ERROR", j.err);
    }
}

void online_after_unlock(void)
{
    ui_mode = settings.online ? MODE_ONLINE : MODE_VAULT;
    wallet_load();
    if (settings.online) online_sync(1);
}

const char *online_net_line(uint32_t *color)
{
    static char line[80];
    *color = PAL_GREY;
    if (!settings.online)
        return net_link_up() ? "VAULT MODE - WI-FI IS ON" : "VAULT MODE - NO NETWORK";
    if (net_error[0]) {
        char e[40];
        snprintf(e, sizeof(e), "%.28s", net_error);
        upper(e);
        snprintf(line, sizeof(line), "NET ERROR: %s", e);
        *color = PAL_RED;
        return line;
    }
    if (wallet_last_sync()) {
        char a[24];
        ago((int64_t)time(NULL) - wallet_last_sync(), a, sizeof(a));
        if (wallet_tip()) {
            char tip[24];
            fmt_sats(wallet_tip(), 0, tip);
            snprintf(line, sizeof(line), "SYNCED %s  BLOCK %s", a, tip);
        } else {
            snprintf(line, sizeof(line), "SYNCED %s", a);
        }
        return line;
    }
    return "ONLINE - NOT SYNCED YET";
}

/* ---------------------------------------------------------------- MODE */

typedef struct { screen s; int sel; } mode_s;

static void mode_render(screen *s, int frame)
{
    mode_s *m = (mode_s *)s;
    static const char *const LINES[2][3] = { { "No network", "SD card signing", "Cold storage" },
                                             { "Wi-Fi + TLS", "Send direct", "Hot wallet" } };
    static const int X0[2] = { 8, 164 }, X1[2] = { 155, W - 9 };
    t_canvas();
    t_sky(&SKY_0_FLAT, 0);
    t_text(W / 2, 8, "CHOOSE MODE", &FONT_BIG, PAL_WHITE, 1, ALIGN_CENTER);
    for (int n = 0; n < 2; n++) {
        int sel = n == m->sel, x0 = X0[n], y0 = 32;
        t_window(x0, 32, X1[n], 116, NULL, sel ? B_GOLD : B_LIGHT);
        if (n == 0) t_image(&SPR_LOCK_VAULT, x0 + 12, y0 + 10, 2);
        else {
            for (int j = 0; j < MASK_WIFI.h; j++)
                for (int i = 0; i < MASK_WIFI.w; i++)
                    if (MASK_WIFI.px[j * MASK_WIFI.w + i])
                        t_rect(x0 + 12 + 2 * i, y0 + 10 + 2 * j, x0 + 13 + 2 * i, y0 + 11 + 2 * j, PAL_CYAN);
        }
        t_text(x0 + 34, y0 + 14, n ? "ONLINE" : "VAULT", &FONT_BODY, sel ? PAL_WHITE : PAL_GREY, 1, ALIGN_LEFT);
        for (int i = 0; i < 3; i++)
            t_text(x0 + 12, y0 + 36 + i * 12, LINES[n][i], &FONT_BODY, sel ? PAL_LIGHT : PAL_DIM, 1, ALIGN_LEFT);
        if (sel) t_cursor(x0 - 1 + (frame % 2), y0 + 14, frame);
    }
    t_window(4, 124, W - 5, H - 4, NULL, B_LIGHT);
    t_text(14, 133, "Online keeps keys on a", &FONT_BODY, PAL_WHITE, 1, ALIGN_LEFT);
    t_text(14, 145, "networked device. Use a cap.", &FONT_BODY, PAL_WHITE, 1, ALIGN_LEFT);
    if (frame % 2 == 0) t_image(&SPR_DOWN_ARROW, W - 5 - 14, H - 4 - 10, 1);
}

static void go_online_yes(void *a)
{
    (void)a;
    settings.online = 1;
    settings_save();
    ui_mode = MODE_ONLINE;
    ui_pop();                    /* the mode screen */
    online_sync(0);
}

static void go_online(void)
{
    static char l1[64];
    static const char *L[2];
    int64_t cap = signer_cap(NULL);
    char c[32];
    L[0] = "The app connects to your Electrum server.";
    if (cap) { fmt_sats(cap, 0, c); snprintf(l1, sizeof(l1), "Spend cap: %s sats/day.", c); }
    else snprintf(l1, sizeof(l1), "Cap is 0: receive only. Set it in SETUP.");
    L[1] = l1;
    ui_push(confirm_screen("GO ONLINE?", L, 2, go_online_yes, NULL, NULL));
}

static void go_vault(void)
{
    static const char *L[] = { "The app won't connect.", "",
                               "The " DEVICE_NAME "'s Wi-Fi stays on: for cold storage " RADIO_TURN_OFF " too." };
    el_close();
    settings.online = 0;
    settings_save();
    ui_mode = MODE_VAULT;
    net_error[0] = 0;
    ui_pop();
    ui_push(message_screen("VAULT MODE", L, 3, NULL, B_LIGHT, NULL, NULL));
}

static void mode_handle(screen *s, const event *e)
{
    mode_s *m = (mode_s *)s;
    if (e->kind == EV_NAV) m->sel ^= 1;
    else if (e->kind == EV_TAP && e->y >= 32 && e->y <= 116) {
        int n = e->x >= 160;
        if (n != m->sel) { m->sel = n; return; }
        goto pick;
    } else if (e->kind == EV_SELECT) {
        goto pick;
    } else if (e->kind == EV_BACK || e->kind == EV_HOME) ui_pop();
    return;
pick:
    if (m->sel == 1 && !settings.online) go_online();
    else if (m->sel == 0 && settings.online) go_vault();
    else ui_pop();
}

void mode_start(void)
{
    mode_s *m = calloc(1, sizeof(*m));
    m->s.title = "MODE";
    m->s.mode = SCR_MENU;
    m->s.render = mode_render;
    m->s.handle = mode_handle;
    m->sel = settings.online;
    ui_push(&m->s);
}

/* ---------------------------------------------------------------- NEW PAYMENT */

static struct {
    char addr[120];
    int64_t sats;                /* -1: MAX */
    int unit;                    /* 0 SATS, 1 BTC, 2 MAX */
    wallet_coin coins[64];
    int ncoins;                  /* coin control; 0 = the wallet picks */
    int fee_from_amount;
    int rate;
    char label[96];              /* from a scanned payment request */
} pay;

static int64_t available(void) { return wallet_available(pay.ncoins ? pay.coins : NULL, pay.ncoins); }

static int64_t parse_amount(const char *t, int unit)
{
    int64_t whole = 0, frac = 0;
    int nd = 0, dot = 0;
    if (!*t) return -1;
    for (const char *p = t; *p; p++) {
        if (*p == '.') { if (dot || unit == 0) return -1; dot = 1; continue; }
        if (*p < '0' || *p > '9') return -1;
        if (dot) { if (++nd > 8) return -2; frac = frac * 10 + (*p - '0'); }
        else { whole = whole * 10 + (*p - '0'); if (whole > 2100000000000000LL) return -1; }
    }
    if (unit == 0) return whole;
    for (; nd < 8; nd++) frac *= 10;
    return whole * 100000000LL + frac;
}

static void build_now(void);

typedef struct { wallet_built b; int ok; char err[160]; } build_job;

static void build_work(void *a)
{
    build_job *j = a;
    j->ok = wallet_build(pay.addr, pay.sats, pay.rate, pay.ncoins ? pay.coins : NULL, pay.ncoins,
                         pay.fee_from_amount, &j->b, j->err, sizeof(j->err));
}

static void fee_from_amount_yes(void *a) { (void)a; pay.fee_from_amount = 1; build_now(); }

static void build_now(void)
{
    build_job j;
    memset(&j, 0, sizeof(j));
    ui_job("BUILDING TX...", build_work, NULL, &j);
    if (!j.ok) {
        /* enough for the amount but not amount + fee: offer to take the fee
         * out of the amount instead of giving up */
        if (pay.sats > 0 && !pay.fee_from_amount && strstr(j.err, "not enough funds") && pay.sats <= available()) {
            static char l2[64];
            static const char *L[4];
            char s[32];
            fmt_sats(pay.sats, 0, s);
            snprintf(l2, sizeof(l2), "%s sats leave your wallet;", s);
            L[0] = "Not enough left over for the fee."; L[1] = "Take the fee out of the amount?";
            L[2] = l2; L[3] = "they get that minus the fee.";
            ui_push(confirm_screen("FEE FROM AMOUNT?", L, 4, fee_from_amount_yes, NULL, NULL));
        } else {
            oops("OOPS", j.err);
        }
        return;
    }
    ui_home();
    sign_payment(j.b.psbt, j.b.len, NULL, pay.label[0] ? pay.label : NULL);
    free(j.b.psbt);
}

static void pick_rate(int rate) { pay.rate = rate; pay.fee_from_amount = 0; ui_pop(); build_now(); }
static void fee_fast(void *a) { pick_rate((int)(intptr_t)a); }

static const char *custom_fee_ok(void *a, const char *text)
{
    int r = atoi(text);
    (void)a;
    if (!*text || r < 1 || r > 500) return "1 to 500 sat/vB";
    ui_pop();                    /* this */
    pick_rate(r);
    return NULL;
}

static void fee_custom(void *a)
{
    text_opts o = { "0123456789", NULL, 0 };
    (void)a;
    ui_push(text_screen_ex("FEE RATE", "sat/vB:", TK_NUMBER, 0, 3, "", custom_fee_ok, NULL, &o));
}

static void pick_fee(void)
{
    static char right[3][20];
    static const char *const NAMES[3] = { "FAST", "NORMAL", "SLOW" };
    static const char *info_on[] = { "~10 min / ~30 min / ~1 hr" }, *info_off[] = { "Offline: rates are guesses." };
    menu_item it[4];
    int f[3];
    screen *s;
    wallet_fees(f);
    memset(it, 0, sizeof(it));
    for (int i = 0; i < 3; i++) {
        snprintf(right[i], sizeof(right[i]), "%d sat/vB", f[i]);
        it[i] = (menu_item){ NAMES[i], fee_fast, (void *)(intptr_t)f[i], right[i], PAL_GOLD, NULL };
    }
    it[3] = (menu_item){ "CUSTOM", fee_custom, NULL, NULL, 0, NULL };
    s = menu_screen("FEE", it, 4, el_connected() ? info_on : info_off, 1, 1);
    menu_select(s, 1);           /* NORMAL */
    ui_push(s);
}

static void amount_info(const char *text, char *out, int cap)
{
    char a[32];
    (void)text;
    fmt_sats(available(), 0, a);
    if (pay.unit == 2) snprintf(out, (size_t)cap, "Send everything (%s sats) minus fee", a);
    else snprintf(out, (size_t)cap, "In %s. Available %s sats", pay.unit ? "BTC" : "SATS", a);
}

static const char *amount_ok(void *a, const char *text)
{
    int64_t s;
    (void)a;
    if (pay.unit == 2) s = -1;
    else {
        s = parse_amount(text, pay.unit);
        if (s == -2) return "BTC has only 8 decimals";
        if (s < 0) return "Not a number";
        if (s == 0) return "Must be more than zero";
        if (s > available()) return "More than you have";
    }
    pay.sats = s;
    ui_pop();
    pick_fee();
    return NULL;
}

static const char *const UNIT_PROMPT[3] = { "Amount (SATS):", "Amount (BTC):", "Amount (MAX):" };

static void amount_tab(screen *s)
{
    pay.unit = (pay.unit + 1) % 3;
    s->text_prompt = UNIT_PROMPT[pay.unit];
    text_set_empty_ok(s, pay.unit == 2);
}

static void ask_amount_init(int64_t initial)
{
    text_opts o = { "0123456789.", amount_info, 0 };
    char init[24] = "";
    screen *s;
    pay.unit = 0;
    if (initial > 0) snprintf(init, sizeof(init), "%lld", (long long)initial);
    s = text_screen_ex("AMOUNT", UNIT_PROMPT[0], TK_NUMBER, 0, 16, init, amount_ok, NULL, &o);
    text_set_tab(s, "UNITS", amount_tab);
    ui_push(s);
}

static void ask_amount(void) { ask_amount_init(-1); }

static void addr_info(const char *text, char *out, int cap)
{
    if (*text) snprintf(out, (size_t)cap, "%d chars", (int)strlen(text));
    else if (camera_available()) snprintf(out, (size_t)cap, "Type it, or %s to scan a QR", BTN_ZR);
    else snprintf(out, (size_t)cap, "Type the address you're paying");
}

/* SEND TO's TAB: the camera (ui/flow.py send_flow scan) */
static void addr_scanned(const scanned *res, void *a)
{
    char why[60];
    (void)a;
    if (!wallet_validate(res->address, pay.addr, sizeof(pay.addr), why, sizeof(why))) {
        why[40] = 0;
        text_set_error(ui_top(), why);
        return;
    }
    ui_pop();                    /* the typing screen */
    snprintf(pay.label, sizeof(pay.label), "%s", res->label);
    ask_amount_init(res->sats);
}

static void addr_scan(screen *s)
{
    (void)s;
    ui_push(scan_screen("SCAN ADDRESS", "POINT AT AN ADDRESS QR", ACCEPT(SC_ADDRESS), addr_scanned, NULL, NULL, NULL));
}

static const char *addr_ok(void *a, const char *text)
{
    static char why[60];
    (void)a;
    if (!wallet_validate(text, pay.addr, sizeof(pay.addr), why, sizeof(why))) return why;
    ui_pop();
    ask_amount();
    return NULL;
}

static void start_payment(const wallet_coin *coins, int n)
{
    text_opts o = { NULL, addr_info, 0 };
    memset(&pay, 0, sizeof(pay));
    if (n > 64) n = 64;
    if (n) memcpy(pay.coins, coins, sizeof(wallet_coin) * (size_t)n);
    pay.ncoins = n;
    wallet_load();
    {
        screen *s = text_screen_ex("SEND TO", "Bitcoin address:", TK_TEXT, 0, 130, "", addr_ok, NULL, &o);
        if (camera_available()) text_set_tab(s, "SCAN", addr_scan);
        ui_push(s);
    }
}

void send_new_payment(void) { start_payment(NULL, 0); }

/* a payment request from the camera (SEND > SCAN A QR): straight to the amount */
void send_prefilled(const scanned *res)
{
    char why[60];
    memset(&pay, 0, sizeof(pay));
    wallet_load();
    if (!wallet_validate(res->address, pay.addr, sizeof(pay.addr), why, sizeof(why))) {
        const char *L[1] = { why };
        ui_push(message_screen("CAN'T SEND", L, 1, NULL, B_RED, NULL, NULL));
        return;
    }
    snprintf(pay.label, sizeof(pay.label), "%s", res->label);
    ask_amount_init(res->sats);
}

/* a signed transaction from the camera: broadcast it (ui/flow.py broadcast_scanned) */
static struct { uint8_t *raw; size_t len; char txid[65]; int ok; char err[160]; } bc;

static void bc_work(void *a) { (void)a; bc.ok = wallet_broadcast(bc.raw, bc.len, NULL, bc.err, sizeof(bc.err)); }

static void bc_yes(void *a)
{
    (void)a;
    ui_pop();                    /* the question */
    ui_job("BROADCASTING...", bc_work, NULL, NULL);
    if (bc.ok) {
        static char l1[40], l2[40];
        static const char *L[3];
        snprintf(l1, sizeof(l1), "%.32s", bc.txid);
        snprintf(l2, sizeof(l2), "%s", bc.txid + 32);
        L[0] = "TXID"; L[1] = l1; L[2] = l2;
        ui_push(message_screen("SENT!", L, 3, NULL, B_GOLD, NULL, NULL));
    } else oops("OOPS", bc.err);
    free(bc.raw);
    memset(&bc, 0, sizeof(bc));
}

void broadcast_scanned(const uint8_t *raw, size_t len)
{
    tx_view v;
    static char l3[48];
    static const char *L[4];
    if (!tx_view_parse(raw, len, &v)) {
        static const char *E[] = { "That transaction couldn't be read." };
        ui_push(message_screen("NOT A TX", E, 1, NULL, B_RED, NULL, NULL));
        return;
    }
    if (!(settings.online && net_link_up())) {
        static const char *O1[] = { "Join a network (SETUP >", "NETWORK) to broadcast it." };
        static const char *O2[] = { "Go Online (MODE) to broadcast", "this transaction." };
        tx_view_free(&v);
        ui_push(settings.online ? message_screen("OFFLINE", O1, 2, NULL, B_LIGHT, NULL, NULL)
                                : message_screen("VAULT MODE", O2, 2, NULL, B_LIGHT, NULL, NULL));
        return;
    }
    free(bc.raw);
    memset(&bc, 0, sizeof(bc));
    txid_hex(v.txid, bc.txid);
    tx_view_free(&v);
    bc.raw = malloc(len);
    if (!bc.raw) return;
    memcpy(bc.raw, raw, len);
    bc.len = len;
    snprintf(l3, sizeof(l3), "TXID %.20s...", bc.txid);
    L[0] = "Send this signed transaction"; L[1] = "to the network?"; L[2] = ""; L[3] = l3;
    ui_push(confirm_screen("BROADCAST?", L, 4, bc_yes, NULL, NULL));
}

/* ---------------------------------------------------------------- COINS */

typedef struct {
    screen *menu;
    wallet_coin coins[64];
    int n;
    uint8_t chosen[64];
    char label[64][32], right[64][40];
    char title[32];
} coins_ctx;

static coins_ctx cc;

static void coins_rebuild(void);

static void coin_toggle(void *a)
{
    int i = (int)(intptr_t)a;
    cc.chosen[i] ^= 1;
    coins_rebuild();
}

static void coins_rebuild(void)
{
    menu_item it[64];
    int64_t total = 0;
    int any = 0;
    memset(it, 0, sizeof(it));
    for (int i = 0; i < cc.n; i++) {
        char s[24], sh[24];
        size_t l = strlen(cc.coins[i].addr);
        fmt_sats(cc.coins[i].sats, 0, s);
        snprintf(cc.label[i], sizeof(cc.label[i]), "%c%s", cc.chosen[i] ? '*' : ' ', s);
        snprintf(sh, sizeof(sh), "%.6s..%s", cc.coins[i].addr, cc.coins[i].addr + (l > 4 ? l - 4 : 0));
        snprintf(cc.right[i], sizeof(cc.right[i]), "%s%s", !cc.coins[i].confirmed ? "PENDING " :
                 cc.coins[i].change ? "CHANGE " : "", sh);
        it[i] = (menu_item){ cc.label[i], coin_toggle, (void *)(intptr_t)i, cc.right[i],
                             cc.coins[i].confirmed ? PAL_GREY : PAL_CYAN, NULL };
        if (cc.chosen[i]) { total += cc.coins[i].sats; any = 1; }
    }
    if (any) { char t[24]; fmt_sats(total, 0, t); snprintf(cc.title, sizeof(cc.title), "COINS %s", t); }
    else snprintf(cc.title, sizeof(cc.title), "COINS");
    cc.menu->title = cc.title;
    menu_set_items(cc.menu, it, cc.n);
}

static int picked(wallet_coin *out)
{
    int k = 0;
    for (int i = 0; i < cc.n; i++) if (cc.chosen[i]) out[k++] = cc.coins[i];
    return k;
}

/* merge (core/wallet.py consolidate) */
static struct { wallet_coin c[64]; int n; int rate; } merge;

typedef struct { wallet_built b; int ok; char err[160]; } merge_job;

static void merge_work(void *a)
{
    merge_job *j = a;
    j->ok = wallet_consolidate(merge.n ? merge.c : NULL, merge.n, merge.rate, &j->b, j->err, sizeof(j->err));
}

static void merge_sign(void *a)
{
    merge_job *j = a;
    ui_home();
    sign_payment(j->b.psbt, j->b.len, NULL, "Consolidation");
    free(j->b.psbt);
    free(j);
}

static void merge_go(void *a)
{
    merge_job *j = calloc(1, sizeof(*j));
    static char l0[64], l2[64];
    static const char *L[5];
    char t[24], f[24];
    int64_t total = 0;
    int count = 0;
    merge.rate = (int)(intptr_t)a;
    ui_pop();                    /* the fee menu */
    ui_job("BUILDING TX...", merge_work, NULL, j);
    if (!j->ok) { oops("OOPS", j->err); free(j); return; }
    if (merge.n) { for (int i = 0; i < merge.n; i++) total += merge.c[i].sats; count = merge.n; }
    else { wallet_coin all[64]; count = wallet_coins(all, 64); for (int i = 0; i < count; i++) total += all[i].sats; }
    fmt_sats(total, 0, t);
    fmt_sats(j->b.fee, 0, f);
    snprintf(l0, sizeof(l0), "%d coins, %s sats,", count, t);
    if (j->b.fee * 10 > total) snprintf(l2, sizeof(l2), "Fee: %s sats (%lld%%).", f, (long long)(j->b.fee * 100 / (total ? total : 1)));
    else snprintf(l2, sizeof(l2), "Fee: %s sats.", f);
    L[0] = l0; L[1] = "become one coin."; L[2] = l2; L[3] = "Afterwards anyone can tell"; L[4] = "these coins were together.";
    ui_push(confirm_screen("MERGE COINS?", L, 5, merge_sign, NULL, j));
}

static const char *merge_custom_ok(void *a, const char *text)
{
    int r = atoi(text);
    (void)a;
    if (!*text || r < 1 || r > 500) return "1 to 500 sat/vB";
    ui_pop();
    merge_go((void *)(intptr_t)r);
    return NULL;
}

static void merge_custom(void *a)
{
    text_opts o = { "0123456789", NULL, 0 };
    (void)a;
    ui_push(text_screen_ex("FEE RATE", "sat/vB:", TK_NUMBER, 0, 3, "", merge_custom_ok, NULL, &o));
}

static void merge_flow(void)
{
    static char right[3][20], i0[48], i1[48];
    static const char *info[2];
    static const char *const NAMES[3] = { "SLOW", "NORMAL", "FAST" };
    wallet_coin all[64];
    menu_item it[4];
    int f[3], n_all;
    int64_t total = 0;
    char t[24];
    merge.n = picked(merge.c);
    n_all = wallet_coins(all, 64);
    if (merge.n == 1) {
        static const char *L[] = { "Pick two or more coins with A,", "or none to merge them all." };
        ui_push(message_screen("MERGE", L, 2, NULL, B_LIGHT, NULL, NULL));
        return;
    }
    if (!merge.n && n_all < 2) {
        static const char *L[] = { "There's only one coin here:", "nothing to merge." };
        ui_push(message_screen("MERGE", L, 2, NULL, B_LIGHT, NULL, NULL));
        return;
    }
    if (merge.n) for (int i = 0; i < merge.n; i++) total += merge.c[i].sats;
    else for (int i = 0; i < n_all; i++) total += all[i].sats;
    wallet_fees(f);
    memset(it, 0, sizeof(it));
    for (int i = 0; i < 3; i++) {                  /* cheapest first */
        snprintf(right[i], sizeof(right[i]), "%d sat/vB", f[2 - i]);
        it[i] = (menu_item){ NAMES[i], merge_go, (void *)(intptr_t)f[2 - i], right[i], PAL_GOLD, NULL };
    }
    it[3] = (menu_item){ "CUSTOM", merge_custom, NULL, NULL, 0, NULL };
    fmt_sats(total, 0, t);
    snprintf(i0, sizeof(i0), "Merge %d coins (%s sats).", merge.n ? merge.n : n_all, t);
    snprintf(i1, sizeof(i1), "Not urgent: a low fee is fine.");
    info[0] = i0; info[1] = i1;
    ui_push(menu_screen("MERGE FEE", it, 4, info, 2, 1));
}

static void coins_handle_hook(screen *s, const event *e);
static void (*menu_handle_orig)(screen *s, const event *e);

static void coins_handle_hook(screen *s, const event *e)
{
    if (e->kind == EV_HOTKEY && e->value == 'X') {
        wallet_coin p[64];
        int n = picked(p);
        if (n) start_payment(p, n);
        return;
    }
    if (e->kind == EV_HOTKEY && e->value == 'Y') { merge_flow(); return; }
    menu_handle_orig(s, e);
}

void coins_start(void)
{
    static const char *info[] = { "A picks · X sends · Y merges" };
    static const char *none[] = { "No coins yet." };
    wallet_load();
    memset(&cc, 0, sizeof(cc));
    cc.n = wallet_coins(cc.coins, 64);
    cc.menu = menu_screen("COINS", NULL, 0, cc.n ? info : none, 1, 1);
    menu_handle_orig = cc.menu->handle;
    cc.menu->handle = coins_handle_hook;
    coins_rebuild();
    ui_push(cc.menu);
}

/* ---------------------------------------------------------------- HISTORY */

static struct {
    wallet_tx tx[100];
    int n;
    char left[100][24], right[100][24];
    wallet_tx cur;
    double rate;
} hist;

static void tx_detail(void *a);

static void show_txid(void *a)
{
    static char url[200], hx[65], w[6][20];
    qr_view v[2];
    const char *net = signer_network();
    (void)a;
    txid_hex(hist.cur.txid, hx);
    snprintf(url, sizeof(url), "https://mempool.space%s/tx/%s",
             !strcmp(net, "bitcoin") ? "" : !strcmp(net, "testnet") ? "/testnet4" : "/signet", hx);
    for (int i = 0; i < 6; i++) {
        char g[13] = { 0 };
        memcpy(g, hx + i * 12, i < 5 ? 12 : 4);
        snprintf(w[i], sizeof(w[i]), "%.4s %.4s %.4s", g, g + 4, g + 8);
        { size_t l = strlen(w[i]); while (l && w[i][l - 1] == ' ') w[i][--l] = 0; }
    }
    memset(v, 0, sizeof(v));
    v[0] = (qr_view){ "LINK", "TRACK IT", url, { "Scan with a phone", "to open it on", "mempool.space", "", "R: just the TXID" }, 5 };
    v[1] = (qr_view){ "TXID", "TXID", hx, { w[0], w[1], w[2], w[3], w[4], w[5], "", "R: the link" }, 8 };
    ui_push(qr_screen(v, 2));
}

static const char *label_ok(void *a, const char *text)
{
    (void)a;
    wallet_set_tx_label(hist.cur.txid, text);
    ui_pop();                    /* the label screen */
    ui_pop();                    /* the detail */
    ui_pop();                    /* history, rebuilt with the new label */
    history_start();
    return NULL;
}

static void edit_label(void *a)
{
    text_opts o = { NULL, NULL, 1 };
    (void)a;
    ui_push(text_screen_ex("LABEL", "Label for this transaction:", TK_TEXT, 0, 60,
                           wallet_tx_label(hist.cur.txid), label_ok, NULL, &o));
}

/* RBF */
static struct { int cancel, rate; double now; } rbf;

typedef struct { wallet_built b; int ok; char err[160]; } bump_job;

static void bump_work(void *a)
{
    bump_job *j = a;
    j->ok = wallet_bump(hist.cur.txid, rbf.rate, rbf.cancel, &j->b, j->err, sizeof(j->err));
}

static void bump_go(int rate)
{
    bump_job j;
    uint8_t old[32];
    memset(&j, 0, sizeof(j));
    rbf.rate = rate;
    memcpy(old, hist.cur.txid, 32);
    ui_job("BUILDING...", bump_work, NULL, &j);
    if (!j.ok) { oops("OOPS", j.err); return; }
    ui_home();
    sign_payment(j.b.psbt, j.b.len, old, NULL);
    free(j.b.psbt);
}

static void bump_pick(void *a) { ui_pop(); bump_go((int)(intptr_t)a); }
static void cancel_yes(void *a) { bump_go((int)(intptr_t)a); }

static const char *bump_custom_ok(void *a, const char *text)
{
    int floor_ = (int)floor(rbf.now) + 1, r = atoi(text);
    static char m[32];
    (void)a;
    if (!*text || r < floor_) { snprintf(m, sizeof(m), "At least %d sat/vB", floor_); return m; }
    ui_pop();
    ui_pop();
    bump_go(r);
    return NULL;
}

static void bump_custom(void *a)
{
    text_opts o = { "0123456789", NULL, 0 };
    (void)a;
    ui_push(text_screen_ex("NEW FEE", "sat/vB:", TK_NUMBER, 0, 3, "", bump_custom_ok, NULL, &o));
}

static void replace_flow(int cancel)
{
    int f[3], floor_ = (int)floor(rbf.now) + 1;
    wallet_fees(f);
    rbf.cancel = cancel;
    if (cancel) {
        static char l2[48];
        static const char *L[4];
        int rate = f[0] > floor_ + 1 ? f[0] : floor_ + 1;
        snprintf(l2, sizeof(l2), "at %d sat/vB. Only works if", rate);
        L[0] = "Replace it with one that pays"; L[1] = "everything back to this wallet,"; L[2] = l2;
        L[3] = "it hasn't confirmed yet.";
        ui_push(confirm_screen("CANCEL TX?", L, 4, cancel_yes, NULL, (void *)(intptr_t)rate));
        return;
    }
    {
        static char right[3][20], info0[40];
        static const char *info[1];
        static const char *const NAMES[3] = { "MINIMUM", "NORMAL", "FAST" };
        int rates[3] = { floor_, f[1] > floor_ ? f[1] : floor_, f[0] > floor_ + 1 ? f[0] : floor_ + 1 };
        menu_item it[4];
        int n = 0;
        memset(it, 0, sizeof(it));
        for (int i = 0; i < 3; i++) {
            int dup = 0;
            for (int k = 0; k < i; k++) if (rates[k] == rates[i]) dup = 1;
            if (dup) continue;
            snprintf(right[n], sizeof(right[n]), "%d sat/vB", rates[i]);
            it[n++] = (menu_item){ NAMES[i], bump_pick, (void *)(intptr_t)rates[i], right[n - 1], PAL_GOLD, NULL };
        }
        it[n++] = (menu_item){ "CUSTOM", bump_custom, NULL, NULL, 0, NULL };
        snprintf(info0, sizeof(info0), "Now paying %.1f sat/vB.", rbf.now);
        info[0] = info0;
        ui_push(menu_screen("BUMP FEE", it, n, info, 1, 1));
    }
}

static void bump_fee(void *a) { (void)a; replace_flow(0); }
static void cancel_tx(void *a) { (void)a; replace_flow(1); }

static void tx_detail(void *a)
{
    static char i0[64], i1[64], i2[64], i3[80], right0[16];
    static const char *info[4];
    menu_item it[4];
    int n = 0, ni = 0;
    char d[32], conf[24], ag[24];
    const char *label;
    hist.cur = hist.tx[(int)(intptr_t)a];
    fmt_sats(hist.cur.delta, 1, d);
    if (hist.cur.confirmed) {
        if (wallet_tip()) snprintf(conf, sizeof(conf), "%d CONF", wallet_tip() - hist.cur.height + 1);
        else snprintf(conf, sizeof(conf), "CONFIRMED");
    } else snprintf(conf, sizeof(conf), "PENDING");
    snprintf(i0, sizeof(i0), "%s sats  %s", d, conf);
    info[ni++] = i0;
    if (hist.cur.ts) ago((int64_t)time(NULL) - hist.cur.ts, ag, sizeof(ag)); else snprintf(ag, sizeof(ag), "PENDING");
    if (hist.cur.fee > 0) { char f[24]; fmt_sats(hist.cur.fee, 0, f); snprintf(i1, sizeof(i1), "%s  FEE %s", ag, f); }
    else snprintf(i1, sizeof(i1), "%s", ag);
    info[ni++] = i1;
    if (hist.cur.ts) {
        time_t t = (time_t)hist.cur.ts;
        struct tm tm;
        gmtime_r(&t, &tm);
        strftime(i2, sizeof(i2), "%Y-%m-%d %H:%M (shown in UTC)", &tm);
        info[ni++] = i2;
    }
    label = wallet_tx_label(hist.cur.txid);
    if (label[0]) snprintf(i3, sizeof(i3), "\"%s\"", label); else snprintf(i3, sizeof(i3), "No label");
    info[ni++] = i3;
    memset(it, 0, sizeof(it));
    if (hist.cur.delta < 0 && wallet_replaceable(hist.cur.txid, &rbf.now)) {
        snprintf(right0, sizeof(right0), "%.1f/vB", rbf.now);
        it[n++] = (menu_item){ "BUMP FEE", bump_fee, NULL, right0, PAL_GOLD, NULL };
        it[n++] = (menu_item){ "CANCEL TX", cancel_tx, NULL, "", PAL_RED, NULL };
    }
    it[n++] = (menu_item){ "LABEL", edit_label, NULL, NULL, 0, NULL };
    it[n++] = (menu_item){ "SHOW TXID", show_txid, NULL, NULL, 0, NULL };
    ui_push(menu_screen("TRANSACTION", it, n, info, ni, 1));
}

void history_start(void)
{
    static const char *none[] = { "No transactions yet." };
    menu_item it[100];
    int64_t now = (int64_t)time(NULL);
    wallet_load();
    hist.n = wallet_history(hist.tx, 100);
    memset(it, 0, sizeof(it));
    for (int i = 0; i < hist.n; i++) {
        const char *label = wallet_tx_label(hist.tx[i].txid);
        uint32_t col;
        fmt_sats(hist.tx[i].delta, 1, hist.left[i]);
        if (label[0]) { snprintf(hist.right[i], sizeof(hist.right[i]), "%.12s", label); col = PAL_LIGHT; }
        else if (!hist.tx[i].confirmed) { snprintf(hist.right[i], sizeof(hist.right[i]), "PENDING"); col = PAL_CYAN; }
        else {
            if (hist.tx[i].ts) ago_short(now - hist.tx[i].ts, hist.right[i], sizeof(hist.right[i]));
            else snprintf(hist.right[i], sizeof(hist.right[i]), "OK");
            col = PAL_GREY;
        }
        if (!hist.tx[i].confirmed) col = PAL_CYAN;
        it[i] = (menu_item){ hist.left[i], tx_detail, (void *)(intptr_t)i, hist.right[i], col, NULL };
    }
    ui_push(menu_screen("HISTORY", it, hist.n, hist.n ? NULL : none, hist.n ? 0 : 1, 1));
}

/* ---------------------------------------------------------------- SETUP › NETWORK */

static char server_right[40];

static const char *server_ok(void *a, const char *text)
{
    char u[300];
    (void)a;
    if (!*text) {
        settings.server[0] = 0;
    } else {
        if (!parse_server(text, u, sizeof(u))) return "Not a server address";
        snprintf(settings.server, sizeof(settings.server), "%s", u);
    }
    settings_save();
    el_close();
    net_error[0] = 0;
    ui_pop();                    /* this */
    ui_pop();                    /* the menu, rebuilt */
    network_menu();
    return NULL;
}

static void server_info(const char *text, char *out, int cap)
{
    (void)text;
    snprintf(out, (size_t)cap, "Empty: the public one");
}

static void server_scanned(const scanned *res, void *a)
{
    const char *err;
    (void)a;
    err = server_ok(NULL, res->text ? res->text : res->address);
    if (err) text_set_error(ui_top(), err);
}

static void server_scan(screen *s)
{
    (void)s;
    ui_push(scan_screen("SCAN SERVER", "YOUR NODE'S ELECTRUM QR", ACCEPT(SC_TEXT) | ACCEPT(SC_ADDRESS), server_scanned, NULL, NULL, NULL));
}

static void server_edit(void *a)
{
    text_opts o = { NULL, server_info, 1 };
    screen *s;
    (void)a;
    s = text_screen_ex("SERVER", "Your Electrum server:", TK_TEXT, 0, 120, settings.server, server_ok, NULL, &o);
    if (camera_available()) text_set_tab(s, "SCAN", server_scan);
    ui_push(s);
}

static void cap_go(void *a) { (void)a; secure_online_cap(); }
static void sync_go(void *a) { (void)a; ui_pop(); online_sync(0); network_menu(); }

void network_menu(void)
{
    static char cap_right[32], i0[80];
    static const char *info[2];
    menu_item it[3];
    int64_t spent, cap = signer_cap(&spent);
    const char *srv = settings.server[0] ? settings.server : default_server(signer_network());
    memset(it, 0, sizeof(it));
    snprintf(server_right, sizeof(server_right), "%s", settings.server[0] ? "YOURS" : "PUBLIC");
    if (cap) fmt_sats(cap, 0, cap_right); else snprintf(cap_right, sizeof(cap_right), "RECEIVE ONLY");
    it[0] = (menu_item){ "SERVER", server_edit, NULL, server_right, settings.server[0] ? PAL_GREEN : PAL_GREY, NULL };
    it[1] = (menu_item){ "ONLINE CAP", cap_go, NULL, cap_right, PAL_GOLD, NULL };
    it[2] = (menu_item){ "SYNC NOW", sync_go, NULL, NULL, 0, NULL };
    snprintf(i0, sizeof(i0), "%.79s", srv);
    info[0] = i0;
    info[1] = settings.server[0] ? "Your own server." : "A public server sees your IP and addresses: use your own node if you can.";
    ui_push(menu_screen("NETWORK", it, settings.online ? 3 : 2, info, 2, 1));
}
