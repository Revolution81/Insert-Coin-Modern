/* Insert Coin - Switch Edition: the home screen and SETUP (ui/flow.py
 * HomeScreen, settings_screen).
 *
 * Phase 4: RECEIVE, WALLETS (X) and SEND > SIGN PSBT FILE work; the balance
 * stays the Cardputer's empty one until phase 5 connects, and NEW PAYMENT,
 * COINS, HISTORY and MODE say which phase brings them. SETUP has SECURITY (PINS, LOCK NOW), BACKUP
 * (SHOW SEED WORDS), ABOUT and WIPE DEVICE. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "camera.h"
#include "secure.h"
#include "widgets.h"
#include "signer.h"
#include "settings.h"
#include "appearance.h"
#include "vault.h"
#include "version.h"
#include "watch.h"
#include "keys.h"
#include "wallet.h"
#include "sound.h"

static const char *const ITEMS[6] = { "SEND", "RECEIVE", "COINS", "HISTORY", "MODE", "SETUP" };

typedef struct { screen s; int sel; } home_s;

static void not_yet(const char *what, int phase)
{
    static char l1[48], l2[48];
    static const char *L[3];
    snprintf(l1, sizeof(l1), "%s comes in phase %d of the", what, phase);
    snprintf(l2, sizeof(l2), DEVICE_NAME " edition.");
    L[0] = l1; L[1] = l2; L[2] = "";
    ui_push(message_screen("COMING SOON", L, 2, NULL, B_ORANGE, NULL, NULL));
}

static void lock_now(void *a)
{
    (void)a;
    signer_lock();
    ui_home_clear();
    ui_push(locked_screen());
}

/* ---------------------------------------------------------------- SETUP */

static void change_pin(void *a) { (void)a; secure_change_pin(); }
static void duress(void *a) { (void)a; secure_duress_menu(); }
static void wipe_pin(void *a) { (void)a; secure_wipe_pin_menu(); }
static void show_words(void *a) { (void)a; secure_show_words(); }
static void wipe_device(void *a) { (void)a; secure_wipe_device(); }
static void wallets_go(void *a) { (void)a; wallets_start(); }

static void pins(void *a) { (void)a; guards_pins_menu(); }
static void limits(void *a) { (void)a; guards_limits_menu(); }

/* AUTO LOCK: 2, 5, 15 minutes or never (ui/flow.py lock_label) */
static const int LOCK_CHOICES[4] = { 120, 300, 900, 0 };
static char lock_lbl[16];

static const char *lock_label(int s)
{
    if (!s) return "OFF";
    snprintf(lock_lbl, sizeof(lock_lbl), "%d MIN", s / 60);
    return lock_lbl;
}

static void cycle_lock(void *a, int step, menu_item *it)
{
    int i = 0;
    (void)a;
    while (i < 4 && LOCK_CHOICES[i] != settings.auto_lock_s) i++;
    i = ((i < 4 ? i : 0) + step + 4) % 4;
    settings.auto_lock_s = LOCK_CHOICES[i];
    settings_save();
    it->right = lock_label(settings.auto_lock_s);
    it->right_color = settings.auto_lock_s ? PAL_GREY : PAL_RED;
}

static void security(void *a)
{
    menu_item it[4];
    (void)a;
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "PINS", pins, NULL, "", PAL_LIGHT, NULL };
    it[1] = (menu_item){ "LIMITS", limits, NULL, "", PAL_LIGHT, NULL };
    it[2] = (menu_item){ "AUTO LOCK", NULL, NULL, lock_label(settings.auto_lock_s),
                         settings.auto_lock_s ? PAL_GREY : PAL_RED, cycle_lock };
    it[3] = (menu_item){ "LOCK NOW", lock_now, NULL, NULL, 0, NULL };
    ui_push(menu_screen("SECURITY", it, 4, NULL, 0, 1));
}

static void network_go(void *a) { (void)a; network_menu(); }

/* unlocked and left alone too long: lock (the seed leaves memory) */
static void idle(uint64_t ms)
{
    if (signer_unlocked() && settings.auto_lock_s && ms > (uint64_t)settings.auto_lock_s * 1000u)
        lock_now(NULL);
}

static void seedqr_go(void *a) { (void)a; secure_seedqr(); }

static void backup(void *a)
{
    menu_item it[2];
    (void)a;
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "SHOW SEED WORDS", show_words, NULL, NULL, 0, NULL };
    it[1] = (menu_item){ "SEEDQR BACKUP", seedqr_go, NULL, NULL, 0, NULL };
    ui_push(menu_screen("BACKUP", it, 2, NULL, 0, 1));
}

static void export_watch_only(void *a)
{
    static char desc[300], key[300];
    qr_view v[2];
    (void)a;
    watch_descriptor(desc, key, sizeof(desc));
    memset(v, 0, sizeof(v));
    v[0] = (qr_view){ "DESCRIPTOR", "DESCRIPTOR", desc,
                      { "Public keys only:", "can watch, can't spend.", "Import in Sparrow as an", "airgapped wallet." }, 4 };
    v[1] = (qr_view){ "XPUB", "XPUB", key, { "Account key with its", "origin, for apps that", "want an xpub." }, 3 };
    ui_push(qr_screen(v, 2));
}

static void sign_go(void *a) { (void)a; sign_start(); }
static void new_payment(void *a) { (void)a; ui_pop(); send_new_payment(); }

static void files(void *a)
{
    menu_item it[2];
    (void)a;
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "EXPORT WATCH-ONLY", export_watch_only, NULL, NULL, 0, NULL };
    it[1] = (menu_item){ "SIGN PSBT FILE", sign_go, NULL, NULL, 0, NULL };
    ui_push(menu_screen("FILES", it, 2, NULL, 0, 1));
}

/* SEND: offline for now. Sparrow makes the payment from the watch-only
 * export; this signs it. NEW PAYMENT (built here) comes with phase 5. */
/* SCAN A QR: whatever the QR is, the sensible thing (ui/flow.py scan_anything) */
static void scanned_any(const scanned *res, void *a)
{
    (void)a;
    switch (res->kind) {
    case SC_ADDRESS: send_prefilled(res); break;
    case SC_PSBT:    sign_scanned(res->data, res->len); break;
    case SC_TX:      broadcast_scanned(res->data, res->len); break;
    case SC_TELEPORT: {
        static const char *L[] = { "Key Teleport isn't supported", "on this device yet." };
        ui_push(message_screen("KEY TELEPORT", L, 2, NULL, B_LIGHT, NULL, NULL));
        break;
    }
    default: {
        static char t[204];
        static const char *L[1];
        snprintf(t, sizeof(t), "%.200s", res->text ? res->text : "");
        L[0] = t;
        ui_push(message_screen("SCANNED TEXT", L, 1, NULL, B_LIGHT, NULL, NULL));
    }
    }
}

void scan_anything(void)
{
    ui_push(scan_screen("SCAN", "ADDRESS, PSBT OR SIGNED TX", 0, scanned_any, NULL, NULL, NULL));
}

static void scan_go(void *a) { (void)a; ui_pop(); scan_anything(); }

static void send_menu(void)
{
    static const char *const info[] = {
        "Pay from here, or sign a PSBT that Sparrow saved on the SD card."
    };
    static const char *const info_cam[] = {
        "Pay from here, scan a QR (address, PSBT or signed tx), or sign a PSBT file."
    };
    menu_item it[3];
    int n = 0;
    memset(it, 0, sizeof(it));
    it[n++] = (menu_item){ "NEW PAYMENT", new_payment, NULL, NULL, 0, NULL };
    if (camera_available()) it[n++] = (menu_item){ "SCAN A QR", scan_go, NULL, "CAMERA", PAL_GOLD, NULL };
    it[n++] = (menu_item){ "SIGN PSBT FILE", sign_go, NULL, "SD", PAL_GOLD, NULL };
    ui_push(menu_screen("SEND", it, n, camera_available() ? info_cam : info, 1, 1));
}

static void about(void *a)
{
    static char l0[32], l2[48];
    static const char *L[6];
    (void)a;
    snprintf(l0, sizeof(l0), "Insert Coin %s", IC_VERSION);
    snprintf(l2, sizeof(l2), "Network %s  FP %s", signer_network(), signer_fingerprint());
    L[0] = l0;
    L[1] = DEVICE_NAME " edition, phase 6 of 6.";
    L[2] = l2;
    {
        static char l4[200];
        int bound = vault_bound_kind()[0] != 0;
        L[3] = bound ? "This vault is tied to this " DEVICE_NAME "." : "The vault file works on the Cardputer Zero too.";
        l4[0] = 0;
        if (kdf_cores_used) {
            /* where an unlock's time goes: the PIN check (Argon2) and the rest
             * (the seed's keys, the wallet's addresses, the first screen) */
            uint32_t ms = unlock_last_ms > vault_last_kdf_ms ? unlock_last_ms : vault_last_kdf_ms, rest = ms - vault_last_kdf_ms;
            int n = snprintf(l4, sizeof(l4), "Last unlock: %u.%u s. PIN check %u.%u s (%u MiB, %u pass%s) on %d core%s, the rest %u.%u s.",
                             (unsigned)(ms / 1000), (unsigned)(ms % 1000 / 100),
                             (unsigned)(vault_last_kdf_ms / 1000), (unsigned)(vault_last_kdf_ms % 1000 / 100),
                             (unsigned)(vault_last_kdf_kib / 1024), (unsigned)vault_last_kdf_t,
                             vault_last_kdf_t == 1 ? "" : "es", kdf_cores_used, kdf_cores_used == 1 ? "" : "s",
                             (unsigned)(rest / 1000), (unsigned)(rest % 1000 / 100));
            if (n > 0 && n < (int)sizeof(l4)) {
                if (kdf_helper_pct >= 0 && kdf_cores_used == 1)
                    snprintf(l4 + n, sizeof(l4) - (size_t)n, " The other core ran at %d%% of this one's speed: too slow to help.",
                             kdf_helper_pct);
                else if (kdf_helpers_stopped)
                    snprintf(l4 + n, sizeof(l4) - (size_t)n, " The other core fell behind, so it stopped helping.");
            }
        }
        L[4] = l4;
    }
    L[5] = "Not reviewed by anyone outside the project yet.";
    ui_push(message_screen("ABOUT", L, 6, NULL, B_LIGHT, NULL, NULL));
}

/* SETUP › SOUND: one switch for all of it, saved */
static void sound_toggle(void *a, int step, menu_item *it)
{
    (void)a; (void)step;
    settings.sound = !settings.sound;
    settings_save();
    it->right = settings.sound ? "ON" : "OFF";
    it->right_color = settings.sound ? PAL_GREEN : PAL_GREY;
    if (settings.sound) sound_play("ui_move");    /* a boop to say it's back on */
}


static void appearance_go(void *a) { (void)a; appearance_menu(); }

static void setup(void)
{
    menu_item it[10];
    int n = 9;
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "SECURITY", security, NULL, "", PAL_LIGHT, NULL };
    it[1] = (menu_item){ "WALLETS", wallets_go, NULL, NULL, 0, NULL };
    it[2] = (menu_item){ "BACKUP", backup, NULL, "", PAL_LIGHT, NULL };
    it[3] = (menu_item){ "NETWORK", network_go, NULL, "", PAL_LIGHT, NULL };
    it[4] = (menu_item){ "FILES", files, NULL, "", PAL_LIGHT, NULL };
    it[5] = (menu_item){ "APPEARANCE", appearance_go, NULL, "", PAL_LIGHT, NULL };
    it[6] = (menu_item){ "SOUND", NULL, NULL, settings.sound ? "ON" : "OFF", settings.sound ? PAL_GREEN : PAL_GREY, sound_toggle };
    it[7] = (menu_item){ "ABOUT", about, NULL, NULL, 0, NULL };
    it[8] = (menu_item){ "WIPE DEVICE", wipe_device, NULL, "", PAL_RED, NULL };
    ui_push(menu_screen("SETUP", it, n, NULL, 0, 1));
}

/* ---------------------------------------------------------------- home */

static void open_item(int i)
{
    switch (i) {
    case 0: send_menu(); break;
    case 1: receive_start(); break;
    case 2: coins_start(); break;
    case 3: history_start(); break;
    case 4: mode_start(); break;
    default: setup(); break;
    }
}

static void home_render(screen *s, int frame)
{
    home_s *h = (home_s *)s;
    char btc[32], sats[40], sub[64], up[16];
    int64_t conf, pend;
    uint32_t ncol;
    const char *nl;
    int nout;
    wallet_load();
    wallet_balance(&conf, &pend);
    screen_bg(s, 1);
    t_image(&SPR_COIN, 14, 22, 2);
    fmt_btc(conf + pend, btc);
    t_text(56, 24, btc, &FONT_BIG, PAL_GOLD, 1, ALIGN_LEFT);
    fmt_sats(conf + pend, 0, sats);
    strcat(sats, " sats");
    t_text(56, 44, sats, &FONT_BODY, PAL_LIGHT, 1, ALIGN_LEFT);
    {
        /* MAIN: network and fingerprint; another account: its name, kind, FP
         * (ui/flow.py HomeScreen) */
        int act = watch_active();
        const account_t *a = watch_account(act);
        uint32_t col = PAL_GREY;
        if (a && act) {
            char name[16];
            const char *kind = a->kind == KIND_TR ? "TAPROOT" : "SEGWIT";
            snprintf(name, sizeof(name), "%.14s", a->name);
            for (char *c = name; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
            if (strstr(name, kind)) snprintf(sub, sizeof(sub), "%s  FP %s", name, signer_fingerprint());
            else snprintf(sub, sizeof(sub), "%s  %s  FP %s", name, kind, signer_fingerprint());
            col = PAL_GOLD;
        } else if (pend) {
            char p[32];
            fmt_sats(pend, 1, p);
            snprintf(sub, sizeof(sub), "%s PENDING", p);
            col = PAL_CYAN;
        } else {
            snprintf(up, sizeof(up), "%s", signer_network());
            for (char *c = up; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
            snprintf(sub, sizeof(sub), "%s  FP %s", up, signer_fingerprint());
        }
        t_text(56, 58, sub, &FONT_TINY, col, 1, ALIGN_LEFT);
    }
    t_menu(6, 76, W - 7, 122, ITEMS, 6, h->sel, 3, NULL, frame, B_LIGHT, 14);
    nl = online_net_line(&ncol);
    t_text(W / 2, 132, nl, &FONT_TINY, ncol, 1, ALIGN_CENTER);
    if ((nout = wallet_outbox_count())) {
        char o[48];
        snprintf(o, sizeof(o), "%d SIGNED TX WAITING TO BROADCAST", nout);
        t_text(W / 2, 144, o, &FONT_TINY, PAL_GOLD, 1, ALIGN_CENTER);
    }
    t_text(W / 2, 157, settings.online ? "X WALLETS  Y LOCK  " BTN_M " SYNC" : "X WALLETS  Y LOCK", &FONT_TINY, PAL_DIM, 1, ALIGN_CENTER);
}

static void home_handle(screen *s, const event *e)
{
    home_s *h = (home_s *)s;
    if (e->kind == EV_NAV) {
        int step = e->value == NAV_LEFT ? -1 : e->value == NAV_RIGHT ? 1 : e->value == NAV_UP ? -3 : e->value == NAV_DOWN ? 3 : 0;
        h->sel = (h->sel + step + 6) % 6;
    } else if (e->kind == EV_SELECT) {
        open_item(h->sel);
    } else if (e->kind == EV_HOTKEY && e->value == 'Y') {
        lock_now(NULL);
    } else if (e->kind == EV_HOTKEY && e->value == 'X') {
        wallets_start();
    } else if (e->kind == EV_HOTKEY && e->value == '-' && settings.online) {
        online_sync(0);
    } else if (e->kind == EV_TAP && e->y >= 154) {
        if (settings.online) {
            if (e->x < 130) wallets_start(); else if (e->x < 180) lock_now(NULL); else online_sync(0);
        } else if (e->x < W / 2 + 8) wallets_start(); else lock_now(NULL);
    } else if (e->kind == EV_TAP) {
        /* the menu: 3 columns from x=6, rows at y 86 and 100 */
        int col_w = (W - 7 - 6 - 16) / 3, c = (e->x - 6 - 7) / col_w, r = (e->y - 83) / 14;
        if (e->y >= 83 && e->y < 111 && c >= 0 && c < 3 && r >= 0 && r < 2) {
            int i = r * 3 + c;
            if (i == h->sel) open_item(i);
            else h->sel = i;
        }
    }
}

void home_start(void)
{
    home_s *h;
    ui_idle_hook = idle;
    watch_open();
    h = calloc(1, sizeof(*h));
    h->s.title = "HOME";
    h->s.mode = SCR_MENU;
    h->s.render = home_render;
    h->s.handle = home_handle;
    ui_push(&h->s);
    online_after_unlock();
}
