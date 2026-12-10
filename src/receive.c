/* Insert Coin - Switch Edition: RECEIVE, the signer's CHECK ADDRESS, and
 * WALLETS (ui/flow.py ReceiveScreen, ui/secure_flows.py AddressScreen,
 * ui/multisig_flow.py wallets_menu / new_account / account_menu).
 *
 * Switch keys on RECEIVE: X new address, Y label, - verify on the signer
 * (the Cardputer's N, L, V); the hint words can be tapped too. Signing a
 * message (M) comes with phase 4. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "secure.h"
#include "widgets.h"
#include "signer.h"
#include "watch.h"
#include "keys.h"

/* groups of 4, a few per line, alternating gold and light */
static void draw_groups(const char *addr, int x)
{
    int len = (int)strlen(addr), ngroups = (len + 3) / 4;
    int per = ngroups <= 15 ? 3 : 4, step = per == 3 ? 40 : 36;
    for (int n = 0; n < ngroups; n++) {
        char g[5] = { 0 };
        memcpy(g, addr + n * 4, (size_t)(len - n * 4 < 4 ? len - n * 4 : 4));
        t_text(x + (n % per) * step, 38 + (n / per) * 14, g, &FONT_BODY, n % 2 == 0 ? PAL_GOLD : PAL_LIGHT, 1, ALIGN_LEFT);
    }
}

static int qr_upper(const char *addr)
{
    char up[100];
    int i;
    for (i = 0; addr[i] && i < 99; i++) up[i] = (char)(addr[i] >= 'a' && addr[i] <= 'z' ? addr[i] - 32 : addr[i]);
    up[i] = 0;
    return t_qr(up, 8, 18, 3, 3);
}

/* ---------------------------------------------------------------- CHECK ADDRESS (signer) */

typedef struct { screen s; char addr[100], label[24]; int match; } check_s;

static void check_render(screen *s, int frame)
{
    check_s *c = (check_s *)s;
    int size, x;
    (void)frame;
    t_canvas();
    t_sky(&SKY_12_FLAT, 12);
    ui_status_bar(s);
    size = qr_upper(c->addr);
    t_window(size + 16, 22, W - 5, H - 8, c->label, B_GOLD);
    x = size + 28;
    draw_groups(c->addr, x);
    t_text(x, 112, "Derived by the signer", &FONT_TINY, PAL_GREEN, 1, ALIGN_LEFT);
    t_text(x, 124, "from your keys.", &FONT_TINY, PAL_GREEN, 1, ALIGN_LEFT);
    t_text(x, 140, "A DONE", &FONT_TINY, PAL_LIGHT, 1, ALIGN_LEFT);
}

static void check_handle(screen *s, const event *e)
{
    check_s *c = (check_s *)s;
    if (e->kind == EV_SELECT || e->kind == EV_BACK || e->kind == EV_HOME || e->kind == EV_TAP) {
        int match = c->match;
        ui_pop();
        if (!match) {
            static const char *const L[] = { "The signer derived a different", "address than this screen shows.",
                                             "Don't use it. Something on this", "device may be tampered with." };
            ui_push(message_screen("MISMATCH!", L, 4, NULL, B_RED, NULL, NULL));
        }
    }
}

static void verify(const char *shown, uint32_t index)
{
    check_s *c = calloc(1, sizeof(*c));
    const account_t *a = watch_account(watch_active());
    c->s.title = "CHECK ADDRESS";
    c->s.mode = SCR_MENU;
    c->s.signer = 1;
    c->s.render = check_render;
    c->s.handle = check_handle;
    snprintf(c->label, sizeof(c->label), "ADDR #%u", (unsigned)index);
    if (!signer_address(a->kind, a->n, 0, index, c->addr)) snprintf(c->addr, sizeof(c->addr), "?");
    c->match = !strcmp(c->addr, shown);
    ui_push(&c->s);
}

/* ---------------------------------------------------------------- RECEIVE */

typedef struct { screen s; uint32_t index; char addr[100]; } recv_s;

static void recv_render(screen *s, int frame)
{
    recv_s *r = (recv_s *)s;
    int size, x;
    char title[24];
    const char *label = watch_label(r->addr);
    (void)frame;
    t_canvas();
    t_sky(&SKY_12_FLAT, 12);
    ui_status_bar(s);
    size = qr_upper(r->addr);
    snprintf(title, sizeof(title), "ADDR #%u", (unsigned)r->index);
    t_window(size + 16, 22, W - 5, H - 8, title, B_LIGHT);
    x = size + 28;
    draw_groups(r->addr, x);
    if (label[0]) {
        char l[23];
        snprintf(l, sizeof(l), "%s", label);
        t_text(x, 98, l, &FONT_BODY, PAL_CYAN, 1, ALIGN_LEFT);
    }
    t_text(x, 112, "Match first + last groups", &FONT_TINY, PAL_GREY, 1, ALIGN_LEFT);
    t_text(x, 126, "X NEW   Y LABEL", &FONT_TINY, PAL_LIGHT, 1, ALIGN_LEFT);
    t_text(x, 138, BTN_M " VERIFY", &FONT_TINY, PAL_LIGHT, 1, ALIGN_LEFT);
}

static const char *labelled(void *arg, const char *text)
{
    recv_s *r = arg;
    watch_set_label(r->addr, text);
    ui_pop();
    return NULL;
}

static void recv_key(recv_s *r, int key)
{
    if (key == 'X') {
        const char *why = NULL;
        uint32_t i;
        char a[100];
        if (watch_new_receive(&i, a, &why)) { r->index = i; memcpy(r->addr, a, sizeof(a)); }
        else {
            static const char *L[1];
            L[0] = why;
            ui_push(message_screen("HOLD ON", L, 1, NULL, B_LIGHT, NULL, NULL));
        }
    } else if (key == 'Y') {
        text_opts o = { NULL, NULL, 1 };
        ui_push(text_screen_ex("LABEL", "Who is paying you?", TK_TEXT, 0, 60, watch_label(r->addr), labelled, r, &o));
    } else if (key == '-') {
        verify(r->addr, r->index);
    }
}

static void recv_handle(screen *s, const event *e)
{
    recv_s *r = (recv_s *)s;
    if (e->kind == EV_HOTKEY) recv_key(r, e->value);
    else if (e->kind == EV_TAP && e->y >= 124 && e->y < 134 && e->x >= 120) recv_key(r, e->x < 120 + 160 / 2 + 40 ? 'X' : 'Y');
    else if (e->kind == EV_TAP && e->y >= 136 && e->y < 146 && e->x >= 120) recv_key(r, '-');
    else if (e->kind == EV_BACK) ui_pop();
    else if (e->kind == EV_HOME) ui_home();
}

void receive_start(void)
{
    recv_s *r = calloc(1, sizeof(*r));
    r->s.title = "RECEIVE";
    r->s.mode = SCR_MENU;
    r->s.render = recv_render;
    r->s.handle = recv_handle;
    watch_receive(&r->index, r->addr);
    ui_push(&r->s);
}

/* ---------------------------------------------------------------- WALLETS */

static void open_account(void *a)
{
    watch_switch((int)(intptr_t)a);
    ui_home();
}

static int hide_which;
static void hide_yes(void *a)
{
    static char l0[40];
    static const char *L[3];
    (void)a;
    snprintf(l0, sizeof(l0), "%s is off the list.", watch_account(hide_which)->name);
    watch_hide(hide_which);
    ui_home();
    L[0] = l0; L[1] = "Its coins are untouched: add the"; L[2] = "same account again to see them.";
    ui_push(message_screen("HIDDEN", L, 3, NULL, B_LIGHT, NULL, NULL));
}

static void hide(void *a)
{
    static char l0[40];
    static const char *L[3];
    hide_which = (int)(intptr_t)a;
    snprintf(l0, sizeof(l0), "Hide %s?", watch_account(hide_which)->name);
    L[0] = l0; L[1] = "The coins stay where they are,"; L[2] = "and your seed still has them.";
    ui_push(confirm_screen("HIDE?", L, 3, hide_yes, NULL, NULL));
}

static void account_menu(void *a)
{
    static char title[17], i0[40], i1[40];
    static const char *INFO[2];
    int i = (int)(intptr_t)a;
    const account_t *ac = watch_account(i);
    menu_item it[2];
    snprintf(title, sizeof(title), "%s", ac->name);
    for (char *c = title; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
    snprintf(i0, sizeof(i0), "%s: account %d", watch_label_of(ac), ac->n);
    snprintf(i1, sizeof(i1), "m/%d'/.../%d'", ac->kind == KIND_TR ? 86 : 84, ac->n);
    INFO[0] = i0; INFO[1] = i1;
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "OPEN", open_account, a, NULL, 0, NULL };
    it[1] = (menu_item){ "HIDE", hide, a, "", PAL_RED, NULL };
    ui_push(menu_screen(title, it, 2, INFO, 2, 1));
}

static int new_kind;

static const char *named(void *arg, const char *name)
{
    static char def[17];
    (void)arg;
    snprintf(def, sizeof(def), "%s %d", new_kind == KIND_TR ? "Taproot" : "Segwit", watch_next_number(new_kind));
    if (watch_add(new_kind, name[0] ? name : def) < 0) return "Too many accounts";
    ui_home();
    return NULL;
}

static void custom(void *a)
{
    static char prompt[32], def[17];
    text_opts o = { NULL, NULL, 1 };
    int n;
    new_kind = (int)(intptr_t)a;
    n = watch_next_number(new_kind);
    snprintf(def, sizeof(def), "%s%s%.0d", new_kind == KIND_TR ? "Taproot" : "Segwit", n ? " " : "", n);
    snprintf(prompt, sizeof(prompt), "Account %d name:", n);
    ui_pop();
    ui_push(text_screen_ex("NAME IT", prompt, TK_TEXT, 0, 16, def, named, NULL, &o));
}

static void spending(void *a)
{
    (void)a;
    for (int i = 1; i < watch_count(); i++)
        if (!strcmp(watch_account(i)->name, "Spending")) {
            static const char *const L[] = { "You have a Spending account.", "Use CUSTOM to add another." };
            ui_push(message_screen("ALREADY THERE", L, 2, NULL, B_LIGHT, NULL, NULL));
            return;
        }
    new_kind = KIND_TR;
    if (watch_add(KIND_TR, "Spending") >= 0) ui_home();
}

static void new_account(void *a)
{
    static const char *const INFO[] = { "A separate wallet from your", "same seed and backup. Other", "wallets find it too (BIP86/84)." };
    menu_item it[3];
    (void)a;
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "SPENDING", spending, NULL, "EVERYDAY", PAL_GREY, NULL };
    it[1] = (menu_item){ "CUSTOM TAPROOT", custom, (void *)(intptr_t)KIND_TR, "TAPROOT", PAL_GREY, NULL };
    it[2] = (menu_item){ "CUSTOM SEGWIT", custom, (void *)(intptr_t)KIND_WPKH, "SEGWIT", PAL_GREY, NULL };
    ui_push(menu_screen("NEW ACCOUNT", it, 3, INFO, 3, 1));
}

void wallets_start(void)
{
    static char right[MAX_ACCOUNTS][24], names[MAX_ACCOUNTS][17];
    menu_item it[MAX_ACCOUNTS + 1];
    int n = watch_count(), k = 0;
    memset(it, 0, sizeof(it));
    for (int i = 0; i < n; i++) {
        const account_t *a = watch_account(i);
        const char *tag = a->kind == KIND_TR ? "TAPROOT" : "SEGWIT";
        int now = i == watch_active();
        if (now) snprintf(right[i], sizeof(right[i]), "%s \xc2\xb7 IN USE", tag);   /* · */
        else snprintf(right[i], sizeof(right[i]), "%s", tag);
        snprintf(names[i], sizeof(names[i]), "%s", i ? a->name : "MAIN");
        for (char *c = names[i]; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
        it[k++] = (menu_item){ names[i], i ? account_menu : open_account, (void *)(intptr_t)i, right[i],
                               now ? PAL_GREEN : PAL_GOLD, NULL };
    }
    it[k++] = (menu_item){ "NEW ACCOUNT", new_account, NULL, NULL, 0, NULL };
    ui_push(menu_screen("WALLETS", it, k, NULL, 0, 1));
}
