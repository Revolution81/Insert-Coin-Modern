/* Insert Coin - Switch Edition: SETUP › SECURITY › PINS (GAME PIN, LOGIN
 * COUNTDOWN) and LIMITS (ONLINE CAP, SPENDING POLICY), after
 * ui/security_flow.py. These menus only choose what to ask for; every change
 * is made by the signer on its own gold screens with your PIN (and, with the
 * policy locked, its bypass PIN first). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "plat.h"
#include "secure.h"
#include "widgets.h"
#include "signer.h"
#include "policy.h"
#include "wallet.h"

static void mins(int s, char *out, size_t n)
{
    int m = s / 60;
    if (!s) snprintf(out, n, "OFF");
    else if (m >= 60 && m % 60 == 0) snprintf(out, n, "%d H", m / 60);
    else snprintf(out, n, "%d MIN", m);
}

static void sats_or_none(int64_t v, char *out)
{
    if (!v) strcpy(out, "NO LIMIT"); else fmt_sats(v, 0, out);
}

/* ---------------------------------------------------------------- a policy change */

static struct { int field; int64_t value; char addr[96]; char note[48]; } chg;

static void change_go(void)
{
    secure_result(signer_policy_change(chg.field, chg.value, chg.addr[0] ? chg.addr : NULL), NULL, NULL, 0);
}

static void ask(int field, int64_t value, const char *addr)
{
    chg.field = field;
    chg.value = value;
    snprintf(chg.addr, sizeof(chg.addr), "%.95s", addr ? addr : "");
    policy_describe(field, value, addr, chg.note, sizeof(chg.note));
    chg.note[30] = 0;
    secure_guarded("SPENDING POLICY", chg.note, change_go);
}

/* ---------------------------------------------------------------- GAME PIN */

static void game_only(void *a) { (void)a; ui_pop(); secure_game_pin(0); }
static void game_wipe(void *a) { (void)a; ui_pop(); secure_game_pin(1); }
static void game_off(void *a) { (void)a; ui_pop(); secure_game_pin(-1); }
static void game_how(void *a)
{
    static const char *const L[] = {
        "A PIN that opens COIN INVADERS instead of your wallet, so the app looks like a game (border checks).", "",
        "GAME ONLY: the wallet stays locked and safe underneath.",
        "GAME + WIPE: everything is erased first; restore from your seed words later.", "",
        "In the game: < > move, A fires, hold " BTN_PLUS " to leave." };
    (void)a;
    ui_push(message_screen("GAME PIN", L, 6, NULL, B_LIGHT, NULL, NULL));
}

static void game_menu(void *a)
{
    /* as ui/security_flow.py: what's on, and TURN OFF only when it is */
    static const char *const INFO[] = { "A PIN that opens a game", "instead of the wallet." };
    static const char *const ON1[] = { "On: game only.", "Pick one to change it." };
    static const char *const ON2[] = { "On: game + wipe.", "Pick one to change it." };
    const char *g = signer_game_pin();
    menu_item it[4];
    (void)a;
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "GAME ONLY", game_only, NULL, "WALLET SAFE", PAL_GOLD, NULL };
    it[1] = (menu_item){ "GAME + WIPE", game_wipe, NULL, "ERASES ALL", PAL_RED, NULL };
    if (g[0]) it[2] = (menu_item){ "TURN OFF", game_off, NULL, NULL, 0, NULL };
    else it[2] = (menu_item){ "HOW IT WORKS", game_how, NULL, NULL, 0, NULL };
    ui_push(menu_screen("GAME PIN", it, 3, !g[0] ? INFO : !strcmp(g, "game+wipe") ? ON2 : ON1, 2, 1));
}

/* ---------------------------------------------------------------- LOGIN COUNTDOWN */

static const int CD[4] = { 300, 900, 1800, 3600 };
static const char *const CD_L[4] = { "5 MIN", "15 MIN", "30 MIN", "1 HOUR" };

static void cd_pick(void *a) { ui_pop(); secure_set_countdown((int)(intptr_t)a); }

static const char *cd_custom_ok(void *a, const char *text)
{
    int m = atoi(text);
    (void)a;
    if (!*text || m < 1 || m > 1440) return "Type minutes: 1 to 1440";
    ui_pop();
    ui_pop();
    secure_set_countdown(m * 60);
    return NULL;
}

static void cd_custom(void *a)
{
    text_opts o = { "0123456789", NULL, 0 };
    (void)a;
    ui_push(text_screen_ex("CUSTOM", "Wait how many minutes?", TK_NUMBER, 0, 4, "", cd_custom_ok, NULL, &o));
}

static void countdown_menu(void *a)
{
    static const char *const INFO[] = { "Wait this long after the right", "PIN before the wallet opens.", "Any change needs your PIN." };
    static char custom_r[16];
    menu_item it[6];
    int cur = signer_countdown_s(), is_custom = cur != 0;
    (void)a;
    memset(it, 0, sizeof(it));
    for (int i = 0; i < 4; i++) {
        it[i] = (menu_item){ CD_L[i], cd_pick, (void *)(intptr_t)CD[i], cur == CD[i] ? "NOW" : "", PAL_GREEN, NULL };
        if (cur == CD[i]) is_custom = 0;
    }
    if (is_custom) mins(cur, custom_r, sizeof(custom_r)); else custom_r[0] = 0;
    it[4] = (menu_item){ "CUSTOM", cd_custom, NULL, custom_r, PAL_GREEN, NULL };
    it[5] = (menu_item){ "OFF", cd_pick, (void *)(intptr_t)0, cur ? "" : "NOW", PAL_GREY, NULL };
    ui_push(menu_screen("LOGIN COUNTDOWN", it, 6, INFO, 3, 1));
}

/* ---------------------------------------------------------------- PINS */

static void change_pin(void *a) { (void)a; secure_change_pin(); }
static void duress(void *a) { (void)a; secure_duress_menu(); }
static void wipe_pin(void *a) { (void)a; secure_wipe_pin_menu(); }

static void pins_refresh(screen *s);

void guards_pins_menu(void)
{
    screen *s = menu_screen("PINS", NULL, 0, NULL, 0, 1);
    s->on_show = pins_refresh;
    pins_refresh(s);
    ui_push(s);
}

static void pins_refresh(screen *s)
{
    static char cd_r[16];
    menu_item it[5];
    mins(signer_countdown_s(), cd_r, sizeof(cd_r));
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "CHANGE PIN", change_pin, NULL, NULL, 0, NULL };
    {
        const char *g = signer_game_pin();
        it[1] = (menu_item){ "DURESS PIN", duress, NULL, signer_duress_set() ? "ON" : "OFF",
                             signer_duress_set() ? PAL_GREEN : PAL_GREY, NULL };
        it[2] = (menu_item){ "WIPE PIN", wipe_pin, NULL, signer_wipe_set() ? "ON" : "OFF",
                             signer_wipe_set() ? PAL_RED : PAL_GREY, NULL };
        it[3] = (menu_item){ "GAME PIN", game_menu, NULL, !g[0] ? "OFF" : !strcmp(g, "game+wipe") ? "+ WIPE" : "ON",
                             !g[0] ? PAL_GREY : !strcmp(g, "game+wipe") ? PAL_RED : PAL_GOLD, NULL };
    }
    it[4] = (menu_item){ "LOGIN COUNTDOWN", countdown_menu, NULL, cd_r, PAL_GREEN, NULL };
    menu_set_items(s, it, 5);
}

/* ---------------------------------------------------------------- amounts */

static int amount_field;

static void amount_info(const char *text, char *out, int cap)
{
    char s[32];
    if (!*text || !strcmp(text, "0")) snprintf(out, (size_t)cap, amount_field == POL_TOTP_ABOVE ? "0 = every payment" : "0 = no limit");
    else { fmt_sats(atoll(text), 0, s); snprintf(out, (size_t)cap, "= %s sats", s); }
}

static const char *amount_ok(void *a, const char *text)
{
    (void)a;
    if (!*text || strspn(text, "0123456789") != strlen(text)) return "Numbers only (0 = no limit)";
    ui_pop();
    ask(amount_field, atoll(text), NULL);
    return NULL;
}

static void amount(int field, const char *title, const char *prompt, int64_t cur)
{
    static char init[24];
    text_opts o = { "0123456789", amount_info, 0 };
    amount_field = field;
    if (cur) snprintf(init, sizeof(init), "%lld", (long long)cur); else init[0] = 0;
    ui_push(text_screen_ex(title, prompt, TK_NUMBER, 0, 12, init, amount_ok, NULL, &o));
}

/* ---------------------------------------------------------------- SPENDING POLICY */

static screen *pol_menu;
static void pol_refresh(screen *s);

static void per_tx(void *a) { policy_t p; (void)a; signer_policy(&p); amount(POL_PER_TX, "PER PAYMENT", "Most one payment may send:", p.per_tx); }
static void per_day(void *a) { policy_t p; (void)a; signer_policy(&p); amount(POL_PER_DAY, "PER DAY", "Most all payments may send a day:", p.per_day); }

static void cool_pick(void *a) { ui_pop(); ask(POL_COOLDOWN, (int)(intptr_t)a, NULL); }

static const char *cool_custom_ok(void *a, const char *text)
{
    int m = atoi(text);
    (void)a;
    if (!*text || m < 1 || m > 10080) return "Type minutes: 1 to 10080";
    ui_pop();
    ui_pop();
    ask(POL_COOLDOWN, m * 60, NULL);
    return NULL;
}

static void cool_custom(void *a)
{
    text_opts o = { "0123456789", NULL, 0 };
    (void)a;
    ui_push(text_screen_ex("COOLDOWN", "Minutes between payments:", TK_NUMBER, 0, 5, "", cool_custom_ok, NULL, &o));
}

static void cooldown(void *a)
{
    static const int V[4] = { 600, 3600, 21600, 86400 };
    static const char *const L[4] = { "10 MIN", "1 HOUR", "6 HOURS", "24 HOURS" };
    static const char *const INFO[] = { "Least time between two", "payments." };
    static char cr[16];
    menu_item it[6];
    policy_t p;
    int is_custom;
    (void)a;
    signer_policy(&p);
    is_custom = p.cooldown_s != 0;
    memset(it, 0, sizeof(it));
    for (int i = 0; i < 4; i++) {
        it[i] = (menu_item){ L[i], cool_pick, (void *)(intptr_t)V[i], p.cooldown_s == V[i] ? "NOW" : "", PAL_GREEN, NULL };
        if (p.cooldown_s == V[i]) is_custom = 0;
    }
    if (is_custom) mins(p.cooldown_s, cr, sizeof(cr)); else cr[0] = 0;
    it[4] = (menu_item){ "CUSTOM", cool_custom, NULL, cr, PAL_GREEN, NULL };
    it[5] = (menu_item){ "OFF", cool_pick, (void *)(intptr_t)0, p.cooldown_s ? "" : "NOW", PAL_GREY, NULL };
    ui_push(menu_screen("COOLDOWN", it, 6, INFO, 2, 1));
}

static const char *max_fee_ok(void *a, const char *text)
{
    int v = atoi(text);
    (void)a;
    if (!*text || v < 2 || v > 5000) return "2 to 5000 sat/vB";
    ui_pop();
    ask(POL_MAX_FEE, v, NULL);
    return NULL;
}

static void max_fee(void *a)
{
    static char init[8];
    text_opts o = { "0123456789", NULL, 0 };
    policy_t p;
    (void)a;
    signer_policy(&p);
    snprintf(init, sizeof(init), "%d", p.max_fee);
    ui_push(text_screen_ex("MAX FEE", "Highest fee rate (sat/vB):", TK_NUMBER, 0, 4, init, max_fee_ok, NULL, &o));
}

/* allowed addresses */
static screen *allow_scr;
static char allow_lbl[POLICY_MAX_ALLOW][24];

static void allow_refresh(screen *s);

static const char *allow_add_ok(void *a, const char *text)
{
    static char why[60];
    char addr[100];
    (void)a;
    if (!wallet_validate(text, addr, sizeof(addr), why, sizeof(why))) return why;
    ui_pop();
    ask(POL_ALLOW_ADD, 0, addr);
    return NULL;
}

static void allow_add(void *a)
{
    (void)a;
    wallet_load();
    ui_push(text_screen("ADD ADDRESS", "Address to allow:", TK_TEXT, 0, 90, "", allow_add_ok, NULL));
}

static void allow_remove(void *a)
{
    policy_t p;
    int i = (int)(intptr_t)a;
    signer_policy(&p);
    if (i < p.nallow) ask(POL_ALLOW_REMOVE, 0, p.allow[i]);
}

static void allow_toggle(void *a)
{
    policy_t p;
    (void)a;
    signer_policy(&p);
    ask(POL_ALLOW_ON, !p.allow_on, NULL);
}


static void allow_refresh(screen *s)
{
    menu_item it[2 + POLICY_MAX_ALLOW];
    policy_t p;
    int n = 0;
    signer_policy(&p);
    memset(it, 0, sizeof(it));
    it[n++] = (menu_item){ "ALLOW-LIST", allow_toggle, NULL, p.allow_on ? "ON" : "OFF", p.allow_on ? PAL_GREEN : PAL_GREY, NULL };
    it[n++] = (menu_item){ "ADD BY TYPING", allow_add, NULL, NULL, 0, NULL };
    for (int i = 0; i < p.nallow && n < MENU_MAX; i++) {
        size_t l = strlen(p.allow[i]);
        char tail[8];
        snprintf(tail, sizeof(tail), "%.6s", l > 6 ? p.allow[i] + l - 6 : p.allow[i]);
        snprintf(allow_lbl[i], sizeof(allow_lbl[i]), "%.10s...%s", p.allow[i], tail);
        it[n++] = (menu_item){ allow_lbl[i], allow_remove, (void *)(intptr_t)i, "REMOVE", PAL_RED, NULL };
    }
    menu_set_items(s, it, n);
}

static void allow_menu(void *a)
{
    static const char *const INFO[] = { "When ON, payments may only go", "to these addresses. Pick one", "to remove it." };
    (void)a;
    allow_scr = menu_screen("ALLOWED ADDRESSES", NULL, 0, INFO, 3, 1);
    allow_scr->on_show = allow_refresh;
    allow_refresh(allow_scr);
    ui_push(allow_scr);
}

/* phone 2FA */
static char totp_secret[33];

static void totp_go(void)
{
    static const char *L[4];
    static const char *const L0 = "Payments now need a code from";
    static const char *const L1 = "your phone. Lose the phone?";
    const char *why = signer_set_totp(totp_secret, chg.note);
    L[0] = L0; L[1] = L1;
    L[2] = signer_policy_locked() ? "Remove 2FA with your PIN and" : "Remove 2FA with your PIN.";
    L[3] = "bypass PIN.";
    secure_result(why, "PHONE 2FA ON", L, signer_policy_locked() ? 4 : 3);
    memset(totp_secret, 0, sizeof(totp_secret));
}

static const char *totp_code_ok(void *a, const char *text)
{
    const char *why;
    (void)a;
    if (strlen(text) != 6) return "Type the 6 digits";
    if (totp_verify(totp_secret, text, 0, &why) < 0) return "Wrong code: check the app's clock";
    snprintf(chg.note, sizeof(chg.note), "%s", text);      /* the code goes along */
    ui_pop();
    secure_guarded("PHONE 2FA", "Turn phone 2FA on", totp_go);
    return NULL;
}

static void totp_on(void *a)
{
    static char uri[160];
    text_opts o = { "0123456789", NULL, 0 };
    qr_view v;
    screen *code;
    (void)a;
    ui_pop();
    if (!clock_ok()) {
        static const char *const L[] = { "2FA codes depend on the time,", "and the " DEVICE_NAME "'s clock looks wrong.", "Set it in System Settings." };
        ui_push(message_screen("CLOCK NOT SET", L, 3, NULL, B_RED, NULL, NULL));
        return;
    }
    totp_new_secret(totp_secret);
    totp_uri(totp_secret, uri, sizeof(uri));
    /* the code screen waits under the QR: A on the QR leads to it */
    code = text_screen_ex("PHONE 2FA", "6-digit code from the app:", TK_NUMBER, 0, 6, "", totp_code_ok, NULL, &o);
    code->signer = 1;
    ui_push(code);
    memset(&v, 0, sizeof(v));
    v = (qr_view){ "", "SCAN WITH PHONE", uri, { "Scan with an authenticator", "app (Aegis, Google, 2FAS...)", "then press A." }, 3 };
    ui_push(qr_screen(&v, 1));
    ui_top()->signer = 1;
}

static void totp_off_go(void) { secure_result(signer_set_totp(NULL, NULL), NULL, NULL, 0); }
static void totp_off(void *a) { (void)a; ui_pop(); secure_guarded("PHONE 2FA", "Turn phone 2FA off", totp_off_go); }

static void totp_above(void *a)
{
    policy_t p;
    (void)a;
    signer_policy(&p);
    ui_pop();
    amount(POL_TOTP_ABOVE, "ASK ABOVE", "Ask for a code above (sats):", p.totp_above);
}

static void totp_menu(void *a)
{
    static char above[24];
    menu_item it[2];
    policy_t p;
    (void)a;
    signer_policy(&p);
    memset(it, 0, sizeof(it));
    if (p.totp[0]) {
        static const char *const INFO[] = { "Payments need a 6-digit code", "from your phone's app." };
        if (p.totp_above) fmt_sats(p.totp_above, 0, above); else strcpy(above, "EVERY");
        it[0] = (menu_item){ "ASK ABOVE", totp_above, NULL, above, PAL_GOLD, NULL };
        it[1] = (menu_item){ "TURN OFF", totp_off, NULL, "", PAL_RED, NULL };
        ui_push(menu_screen("PHONE 2FA", it, 2, INFO, 2, 1));
    } else {
        static const char *const INFO[] = { "Payments need a 6-digit code", "from an authenticator app on", "your phone." };
        it[0] = (menu_item){ "TURN ON", totp_on, NULL, "", PAL_GREEN, NULL };
        ui_push(menu_screen("PHONE 2FA", it, 1, INFO, 3, 1));
    }
}

/* bypass PIN */
static void bp_set(void *a) { (void)a; ui_pop(); secure_bypass_set(); }
static void bp_clear(void *a) { (void)a; ui_pop(); secure_bypass_clear(); }

static void bypass_menu(void *a)
{
    menu_item it[2];
    (void)a;
    memset(it, 0, sizeof(it));
    if (signer_policy_locked()) {
        static const char *const INFO[] = { "The policy is locked: changes", "need the bypass PIN, and seed", "words can't be shown." };
        it[0] = (menu_item){ "CHANGE IT", bp_set, NULL, NULL, 0, NULL };
        it[1] = (menu_item){ "REMOVE", bp_clear, NULL, "", PAL_RED, NULL };
        ui_push(menu_screen("BYPASS PIN", it, 2, INFO, 3, 1));
    } else {
        static const char *const INFO[] = { "Locks the policy: your PIN", "alone can't change it, and the", "seed can't be shown until", "it's removed." };
        it[0] = (menu_item){ "SET ONE UP", bp_set, NULL, "", PAL_GOLD, NULL };
        ui_push(menu_screen("BYPASS PIN", it, 1, INFO, 4, 1));
    }
}

static char pol_r[7][32];

static void pol_refresh(screen *s)
{
    menu_item it[7];
    policy_t p;
    signer_policy(&p);
    sats_or_none(p.per_tx, pol_r[0]);
    sats_or_none(p.per_day, pol_r[1]);
    mins(p.cooldown_s, pol_r[2], sizeof(pol_r[2]));
    if (p.allow_on) snprintf(pol_r[3], 32, "ON (%d)", p.nallow);
    else if (p.nallow) snprintf(pol_r[3], 32, "OFF (%d)", p.nallow);
    else snprintf(pol_r[3], 32, "OFF");
    if (!p.totp[0]) snprintf(pol_r[4], 32, "OFF");
    else if (!p.totp_above) snprintf(pol_r[4], 32, "ON");
    else { char t[24]; fmt_sats(p.totp_above, 0, t); snprintf(pol_r[4], 32, "> %s", t); }
    snprintf(pol_r[5], 32, "%d SAT/VB", p.max_fee);
    snprintf(pol_r[6], 32, "%s", policy_locked(&p) ? "LOCKED" : "OFF");
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "PER PAYMENT", per_tx, NULL, pol_r[0], PAL_GOLD, NULL };
    it[1] = (menu_item){ "PER DAY", per_day, NULL, pol_r[1], PAL_GOLD, NULL };
    it[2] = (menu_item){ "COOLDOWN", cooldown, NULL, pol_r[2], PAL_GOLD, NULL };
    it[3] = (menu_item){ "ALLOWED ADDRESSES", allow_menu, NULL, pol_r[3], p.allow_on ? PAL_GREEN : PAL_GREY, NULL };
    it[4] = (menu_item){ "PHONE 2FA", totp_menu, NULL, pol_r[4], p.totp[0] ? PAL_GREEN : PAL_GREY, NULL };
    it[5] = (menu_item){ "MAX FEE", max_fee, NULL, pol_r[5], PAL_GOLD, NULL };
    it[6] = (menu_item){ "BYPASS PIN", bypass_menu, NULL, pol_r[6], policy_locked(&p) ? PAL_RED : PAL_GREY, NULL };
    menu_set_items(s, it, 7);
}

static void policy_menu(void *a)
{
    static const char *const INFO[] = { "Checked by the signer before", "every payment, Vault or Online.", "Change, self-sends: always OK." };
    (void)a;
    pol_menu = menu_screen("SPENDING POLICY", NULL, 0, INFO, 3, 1);
    pol_menu->on_show = pol_refresh;
    pol_refresh(pol_menu);
    ui_push(pol_menu);
}

/* ---------------------------------------------------------------- LIMITS */

static char cap_r[32];
static void cap_go(void *a) { (void)a; secure_online_cap(); }

static void limits_refresh(screen *s)
{
    menu_item it[2];
    policy_t p;
    int64_t cap = signer_cap(NULL);
    signer_policy(&p);
    if (cap) fmt_sats(cap, 0, cap_r); else snprintf(cap_r, sizeof(cap_r), "RECEIVE ONLY");
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "ONLINE CAP", cap_go, NULL, cap_r, PAL_GOLD, NULL };
    it[1] = (menu_item){ "SPENDING POLICY", policy_menu, NULL, policy_locked(&p) ? "LOCKED" : policy_active(&p) ? "ON" : "OFF",
                         policy_locked(&p) ? PAL_RED : policy_active(&p) ? PAL_GREEN : PAL_GREY, NULL };
    menu_set_items(s, it, 2);
}

void guards_limits_menu(void)
{
    screen *s = menu_screen("LIMITS", NULL, 0, NULL, 0, 1);
    s->on_show = limits_refresh;
    limits_refresh(s);
    ui_push(s);
}
