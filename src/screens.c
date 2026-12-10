/* Insert Coin - Switch Edition: title and welcome (ui/title.py, ui/flow.py).
 *
 * The title goes to the welcome menu on a first start, or to LOCKED when a
 * vault is on the SD card. */
#include <stdlib.h>
#include <string.h>
#include "screens.h"
#include "secure.h"
#include "signer.h"
#include "settings.h"
#include "appearance.h"
#include "vault.h"
#include "widgets.h"
#include "version.h"
#include "plat.h"
#include "ic.h"
#include "sound.h"

/* ---------------------------------------------------------------- title */

static void sparkle(int x0, int y0, int size)
{
    for (int k = -size; k <= size; k++) {
        uint32_t c = (k < 0 ? -k : k) < size ? PAL_WHITE : PAL_GOLD;
        t_point(x0 + k, y0, c);
        t_point(x0, y0 + k, c);
    }
}

void title_draw(int frame, uint64_t ms)
{
    int step = (int)((ms / TITLE_SPIN_MS) % TITLE_NSPIN), cx;
    const ic_image *big = TITLE_SPIN[step], *sh = TITLE_SPIN_SHADOW[step];
    t_canvas();
    t_sky(&SKY_TITLE, 0);
    t_depth(Z_NEAR);                                /* the logo floats out */
    t_image(&TITLE_LOGO, 0, 0, 1);
    t_depth(0);
    t_text(W / 2, 126, "RUNNING BITCOIN...", &FONT_TINY, PAL_GREY, 1, ALIGN_CENTER);
    t_text(8, 158, DEVICE_UPPER " EDITION", &FONT_TINY, PAL_ORANGE, 1, ALIGN_LEFT);
    t_text(W - 8, 158, "v" IC_VERSION, &FONT_TINY, PAL_DIM, 1, ALIGN_RIGHT);
    cx = TITLE_COIN_X + 16 - big->w / 2;
    t_depth(Z_NEAR);
    t_image(sh, cx + 3, TITLE_COIN_Y + 3, 1);
    t_depth(Z_POP);                                 /* the coin, furthest out */
    t_image(big, cx, TITLE_COIN_Y, 1);
    t_depth(0);
    if (step >= 9 && step <= 11) {                  /* glint when it faces us */
        static const int SZ[3] = { 3, 4, 2 };
        t_depth(Z_POP + 1);
        sparkle(TITLE_COIN_X + 26, TITLE_COIN_Y + 4, SZ[step - 9]);
        t_depth(0);
    }
    if (frame == 0) t_text(W / 2, 108, "PRESS A", &FONT_BODY, PAL_WHITE, 1, ALIGN_CENTER);
}

unsigned title_shown;    /* the frame the title screen was last drawn (sub.c) */
static void title_render(screen *s, int frame) { (void)s; if (!++title_shown) title_shown = 1; title_draw(frame, ui_ms()); }

/* ---------------------------------------------------------------- the secret
 * (ui/egg.py) On the title, the Konami code on the d-pad and buttons:
 * UP UP DOWN DOWN LEFT RIGHT LEFT RIGHT B A, then + (START). A secret jingle
 * plays instead of the fanfare and the heroes show up. Any button goes back.
 * It's all before any wallet is opened: nothing to do with keys or PINs. */
enum { KC_U, KC_D, KC_L, KC_R, KC_B, KC_A, KC_OTHER };
static const int KONAMI[10] = { KC_U, KC_U, KC_D, KC_D, KC_L, KC_R, KC_L, KC_R, KC_B, KC_A };

typedef struct { screen s; int recent[10], n, armed, done; } title_s;

static void feed(title_s *t, int tok)
{
    memmove(t->recent, t->recent + 1, sizeof(int) * 9);
    t->recent[9] = tok;
    if (t->n < 10) t->n++;
}

static int matches(const title_s *t, int len)
{
    /* the last len tokens are the code's first len */
    if (t->n < len) return 0;
    for (int i = 0; i < len; i++) if (t->recent[10 - len + i] != KONAMI[i]) return 0;
    return 1;
}

/* the heroes from the instruction booklet, 16x16: Sir Signer, Sats, Cardy */
typedef struct { const char *keys; const uint32_t *pal; const char *rows[16]; } hero;
static const uint32_t KNIGHT_P[] = { 0xFF111111u, 0xFFBDBDBDu, 0xFFE0E0E0u, 0xFFFFE05Fu, 0xFFD8562Fu, 0xFFFFA67Fu, 0xFF00C8F8u, 0xFF008AC8u };
static const uint32_t SATS_P[] = { 0xFF111111u, 0xFF00C8F8u, 0xFFF4F4F4u, 0xFF008AC8u, 0xFFA88FFFu };
static const uint32_t CARDY_P[] = { 0xFF111111u, 0xFF248AF0u, 0xFF6B2A1Bu, 0xFF7AF07Cu, 0xFFF4F4F4u };
static const hero HEROES[3] = {
    { "abcde", SATS_P, { ".....aaaaaa.....", "...aabbbbbbaa...", "..abbccbbbbbba..", ".abccbbbbbbbbda.",
        ".abcbbabbbabbda.", "abbbbbabbbabbbda", "abbbbbabbbabbbda", "abbebbbbbbbbebda",
        "abbbbabbbbbabbda", "abbbbbaaaaabbbda", ".abbbbbbbbbbbda.", ".abbbbbbbbbbdda.",
        "..adbbbbbbbdda..", "...aaddddddaa...", "....aa....aa....", "...aaa....aaa..." } },
    { "abcdefgh", KNIGHT_P, { ".....aaaaaa.....", "....abbbbbba....", "...abcbbbbbba...", "...abaaaaaaba...",
        "...abadaadaba...", "...abbbbbbbba...", "....aaaaaaaa....", "..aaeeeeeaaaaaa.",
        ".aeefeeeagggggga", ".aefeeeeaghhhhga", ".aeeeeeeaghgghga", "..aeeeeeaghhhhga",
        "..aeeeeeagghhgga", "..aeeaeea.agga..", "..abbabba..aa...", "..aaaaaaa......." } },
    { "abcde", CARDY_P, { "................", ".aaaaaaaaaaaaaa.", ".abbbbbbbbbbbba.", ".abccccccccccba.",
        ".abccdccccdccba.", ".abccdccccdccba.", ".abccccccccccba.", ".abccdccccdccba.",
        ".abcccddddcccba.", ".abbbbbbbbbbbba.", ".abeaeaeaeaeaba.", ".abbbbbbbbbbbba.",
        ".abeaeaeaeaeaba.", ".aaaaaaaaaaaaaa.", "...aa......aa...", "..aaa......aaa.." } },
};

static void egg_render(screen *s, int frame)
{
    static const int X[3] = { 46, 128, 210 };
    int hop = (int)(ui_ms() / 200) % 2;
    (void)s; (void)frame;
    /* 3D (3DS): the dark far back, the orange panel behind the screen, the
     * three heroes out in front (the middle one furthest), rounded: their
     * middles a step nearer than their edges; a hero in mid-hop a step more */
    t_depth(Z_FAR);
    t_rect(0, 0, W - 1, H - 1, 0xFF000000u);
    t_depth(Z_BACK);
    t_rect(14, 8, W - 15, 104, 0xFF0860DEu);             /* an orange cut-scene panel */
    for (int y = 12; y < 104; y += 8) t_line_h(14, W - 15, y, 0xFF044AC4u);
    for (int i = 0; i < 3; i++) {
        const hero *h = &HEROES[i];
        int up = (i + hop) % 2, y0 = 30 - (up ? 4 : 0), base = 1 + (i == 1) + up;     /* 1..4 with the rounding */
        for (int r = 0; r < 16; r++)
            for (int c = 0; c < 16; c++) {
                const char *k = strchr(h->keys, h->rows[r][c]);
                if (h->rows[r][c] != '.' && k) {
                    t_depth(base + (c >= 4 && c <= 11 && r >= 2 && r <= 13));
                    t_rect(X[i] + c * 4, y0 + r * 4, X[i] + c * 4 + 3, y0 + r * 4 + 3, h->pal[k - h->keys]);
                }
            }
    }
    t_depth(0);
    t_text(22, 116, "SIR SIGNER:", &FONT_BODY, PAL_GOLD, 1, ALIGN_LEFT);
    t_text(22, 132, "ALL YOUR KEYS ARE BELONG", &FONT_BODY, PAL_WHITE, 1, ALIGN_LEFT);
    t_text(22, 146, "TO YOU.", &FONT_BODY, PAL_WHITE, 1, ALIGN_LEFT);
    if ((ui_ms() / 500) % 2 == 0) t_text(W - 22, 156, "PRESS ANY BUTTON", &FONT_TINY, PAL_GREY, 1, ALIGN_RIGHT);
}

static void egg_handle(screen *s, const event *e) { (void)s; if (e->kind != EV_NONE) ui_pop(); }

static screen *egg_screen(void)
{
    screen *s = calloc(1, sizeof(*s));
    s->title = "???";
    s->mode = SCR_MENU;
    s->quiet = 1;            /* no boop on the way out */
    s->render = egg_render;
    s->handle = egg_handle;
    return s;
}

static void title_handle(screen *s, const event *e)
{
    title_s *t = (title_s *)s;
    if (e->kind == EV_NAV) {
        feed(t, e->value == NAV_UP ? KC_U : e->value == NAV_DOWN ? KC_D : e->value == NAV_LEFT ? KC_L :
                e->value == NAV_RIGHT ? KC_R : KC_OTHER);
        t->armed = 0;
    } else if (e->kind == EV_BACK) {
        feed(t, KC_B);
        t->armed = 0;
    } else if (e->kind == EV_SELECT && matches(t, 9)) {
        feed(t, KC_A);            /* the code's A, not START */
        t->armed = 1;
    } else if (e->kind == EV_HOME && t->armed) {
        t->armed = 0;
        t->n = 0;
        sound_play("secret");
        ui_push(egg_screen());
    } else if ((e->kind == EV_SELECT || e->kind == EV_TAP) && !t->done) {
        t->done = 1;
        sound_play("fanfare");
        /* a wallet: straight to the PIN (LOCKED stays underneath, for B) */
        ui_replace(signer_has_seed() ? locked_screen() : welcome_screen());
        if (signer_has_seed()) secure_unlock();
    } else if (e->kind == EV_HOME) {
        ui_quit();               /* + on the title: leave the app */
    } else {
        feed(t, KC_OTHER);
        t->armed = 0;
    }
}

screen *title_screen(void)
{
    title_s *t = calloc(1, sizeof(*t));
    t->s.title = "INSERT COIN";
    t->s.mode = SCR_MENU;
    t->s.quiet = 1;              /* A plays the fanfare, not a boop */
    t->s.render = title_render;
    t->s.handle = title_handle;
    return &t->s;
}

/* ---------------------------------------------------------------- welcome */

static const char *const NET_ID[3] = { "bitcoin", "testnet", "signet" };
static const char *const NET_NAME[3] = { "BITCOIN", "TESTNET", "SIGNET" };

static int net_index(void)
{
    for (int i = 0; i < 3; i++) if (!strcmp(settings.network, NET_ID[i])) return i;
    return NET_SIGNET;
}

static void cycle_net(void *arg, int step, menu_item *it)
{
    int n = (net_index() + 3 + step) % 3;
    (void)arg;
    snprintf(settings.network, sizeof(settings.network), "%s", NET_ID[n]);
    settings_save();
    it->right = NET_NAME[n];
    it->right_color = n == NET_BITCOIN ? PAL_GOLD : PAL_CYAN;
}

static void create_wallet(void *arg) { (void)arg; secure_create(settings.network); }
static void restore_wallet(void *arg) { (void)arg; secure_restore(settings.network); }

screen *welcome_screen(void)
{
    static const char *const INFO[] = { "Your keys. Your coins.", "Pick an option to begin." };
    menu_item items[3];
    memset(items, 0, sizeof(items));
    items[0].label = "CREATE NEW WALLET";
    items[0].action = create_wallet;
    items[1].label = "RESTORE FROM WORDS";
    items[1].action = restore_wallet;
    items[2].label = "NETWORK";
    items[2].right = NET_NAME[net_index()];
    items[2].right_color = net_index() == NET_BITCOIN ? PAL_GOLD : PAL_CYAN;
    items[2].adjust = cycle_net;
    return menu_screen("WELCOME", items, 3, INFO, 2, 0);
}

/* ---------------------------------------------------------------- start */

void app_quit(void) { ui_quit(); }

int app_main(void)
{
    plat_init();
    settings_load();
    plat_brightness(settings.brightness);
    appearance_apply();
    sound_init();                   /* every sound made now: A plays at once */
    if (getenv("IC_ARGON_T"))        /* the simulator's tests: a cheap Argon2 */
        vault_set_cost((uint32_t)atoi(getenv("IC_ARGON_T")), (uint32_t)atoi(getenv("IC_ARGON_M_KIB")));
    ui_push(title_screen());
    ui_run();
    plat_exit();
    return 0;
}

/* progress from the shared core's long work: phase 2 draws a busy screen */
void ic_progress(uint16_t step, uint16_t total) { (void)step; (void)total; }
