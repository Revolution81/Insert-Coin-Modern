/* Insert Coin - Switch Edition: the signer's own screens and flows
 * (ui/secure_flows.py, ui/widgets.py PinScreen / WordEntryScreen /
 * ShowWordsScreen, KeyMashScreen as BUTTON MASHING).
 *
 * New wallet: the Switch's hardware RNG always, plus anything you add
 * (dice, button mashing, coin flips, a card shuffle), hashed together as
 * core/seed.py new_mnemonic does; or DICE ONLY, checkable with another tool.
 * Then the words, a 3-word backup check, an optional passphrase, the PIN
 * twice, and the vault is written.
 *
 * One flow runs at a time, so its state lives in `fl` and is wiped when the
 * flow ends or is abandoned. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "secure.h"
#include "arcade.h"
#include "policy.h"
#include "widgets.h"
#include "kbd.h"
#include "signer.h"
#include "settings.h"
#include "plat.h"
#include "../third_party/qrcodegen/qrcodegen.h"
#include "camera.h"
#include "sha256.h"
#include "bip39.h"
#include "ic.h"

#define PIN_HINT "4-16 letters, numbers or symbols"

static void zero(void *p, size_t n)
{
    volatile uint8_t *v = p;
    while (n--) *v++ = 0;
}

/* ================================================================ PIN screen */

typedef const char *(*pin_fn)(screen *s, const char *pin);

typedef struct {
    screen s;
    const char *prompt, *note;
    textbuf buf;
    int tries, left, max;
    char error[48];
    const char *working;
    pin_fn on_pin;
} pin_s;

static void pin_render(screen *s, int frame)
{
    pin_s *p = (pin_s *)s;
    int up = kbd_top() < H, n, slots, gx, gy = up ? 54 : 60;
    t_canvas();
    t_sky(&SKY_12, 12);
    ui_status_bar(s);
    t_stamp(1);
    t_window(40, 22, W - 41, 128, s->title, B_LIGHT);
    t_text(W / 2, 36, p->prompt, strlen(p->prompt) <= 12 ? &FONT_BIG : &FONT_BODY, PAL_WHITE, 1, ALIGN_CENTER);
    if (p->working) {
        int pos = (int)(ui_ms() / 100 % 10);
        slots = 6;
        gx = W / 2 - (slots * 20 - 4) / 2;
        t_gems(gx, gy, slots, 0, 2, 4, pos < slots ? pos : 10 - pos);
        t_text(W / 2, up ? 74 : 110, p->working, &FONT_TINY, PAL_GOLD, 1, ALIGN_CENTER);
        return;
    }
    n = p->buf.len;
    slots = n + (n >= 6 ? 1 : 0);
    slots = slots < 6 ? 6 : (slots > 8 ? 8 : slots);
    gx = W / 2 - (slots * 20 - 4) / 2;
    t_gems(gx, gy, slots, n < slots ? n : slots, 2, 4, -1);
    if (n > 8) { char m[16]; snprintf(m, sizeof(m), "+%d", n - 8); t_text(W - 54, gy + 4, m, &FONT_BODY, PAL_LIGHT, 1, ALIGN_LEFT); }
    if (up) {
        /* the keyboard covers the lower half: tries and messages on one line */
        if (p->error[0]) t_text(W / 2, 74, p->error, &FONT_TINY, PAL_RED, 1, ALIGN_CENTER);
        else if (p->tries) t_hearts(W / 2 - p->max * 9 / 2, 73, p->max, p->left);
        else if (p->note) t_text(W / 2, 74, p->note, &FONT_TINY, PAL_LIGHT, 1, ALIGN_CENTER);
        return;
    }
    if (p->tries) {
        t_text(60, 90, "TRIES", &FONT_BODY, PAL_GREY, 1, ALIGN_LEFT);
        t_hearts(106, 89, p->max, p->left);
    }
    if (p->error[0]) t_text(W / 2, 110, p->error, &FONT_TINY, PAL_RED, 1, ALIGN_CENTER);
    else if (p->note) t_text(W / 2, 110, p->note, &FONT_TINY, PAL_LIGHT, 1, ALIGN_CENTER);
    (void)frame;
    t_text(W / 2, 142, BTN_PLUS " DONE   B ERASE / BACK", &FONT_TINY, PAL_GREY, 1, ALIGN_CENTER);
}

static void pin_handle(screen *s, const event *e)
{
    pin_s *p = (pin_s *)s;
    if (p->working) return;
    if (e->kind == EV_CHAR || e->kind == EV_CURSOR) {
        p->error[0] = 0;
        tb_apply(&p->buf, e);
    } else if (e->kind == EV_BACKSPACE) {
        if (!p->buf.len) { ui_pop(); return; }
        p->error[0] = 0;
        tb_apply(&p->buf, e);
    } else if (e->kind == EV_SUBMIT) {
        char pin[TB_MAX + 1];
        const char *err;
        if (p->buf.len < 4) { snprintf(p->error, sizeof(p->error), "At least 4 characters"); return; }
        unsigned g = ui_gen();
        memcpy(pin, p->buf.text, sizeof(pin));
        tb_wipe(&p->buf);
        err = p->on_pin(s, pin);
        zero(pin, sizeof(pin));
        if (err && ui_gen() == g) snprintf(p->error, sizeof(p->error), "%s", err);
    } else if (e->kind == EV_CANCEL) {
        ui_pop();
    }
}

static void pin_destroy(screen *s)
{
    pin_s *p = (pin_s *)s;
    tb_wipe(&p->buf);
    free(p);
}

static pin_s *pin_screen(const char *title, const char *prompt, const char *note, int with_tries, pin_fn on_pin)
{
    pin_s *p = calloc(1, sizeof(*p));
    p->s.title = title;
    p->s.mode = SCR_TEXT;
    p->s.signer = 1;
    p->s.text_kind = TK_PIN;
    p->s.text_masked = 1;
    p->s.text_prompt = prompt;
    p->s.text_max = 16;
    p->s.render = pin_render;
    p->s.handle = pin_handle;
    p->s.destroy = pin_destroy;
    p->prompt = prompt;
    p->note = note;
    p->on_pin = on_pin;
    tb_init(&p->buf, "", 16);
    if (with_tries) {
        vault_info_t i;
        if (vault_info(&i)) { p->tries = 1; p->left = i.tries_left; p->max = i.max_tries; }
    }
    return p;
}

static void pin_working(screen *s, const char *label)
{
    ((pin_s *)s)->working = label;
    ui_draw_now();
}

static void pin_wrong(screen *s, int left)
{
    pin_s *p = (pin_s *)s;
    p->working = NULL;
    if (p->tries) p->left = left;
    snprintf(p->error, sizeof(p->error), "Wrong PIN. %d tries left", left);
}

/* ================================================================ words */

typedef struct {
    screen s;
    char words[24][9];
    int n, page;
    void (*done)(void);
} show_s;

static void show_render(screen *s, int frame)
{
    show_s *w = (show_s *)s;
    int pages = (w->n + 3) / 4, last = w->page == pages - 1;
    char title[32];
    (void)frame;
    t_canvas();
    t_sky(&SKY_12_FLAT, 12);
    ui_status_bar(s);
    t_stamp(1);
    snprintf(title, sizeof(title), "%s %d/%d", s->title, w->page + 1, pages);
    t_window(6, 22, W - 7, 128, title, B_GOLD);
    for (int k = 0; k < 4; k++) {
        int i = w->page * 4 + k, x = 22 + (k % 2) * 146, y = 40 + (k / 2) * 40;
        char num[12], up[9];
        if (i >= w->n) break;
        snprintf(num, sizeof(num), "%2d", i + 1);
        t_text(x, y + 4, num, &FONT_BODY, PAL_GOLD, 1, ALIGN_LEFT);
        for (int c = 0; c < 9; c++) up[c] = (char)(w->words[i][c] >= 'a' && w->words[i][c] <= 'z' ? w->words[i][c] - 32 : w->words[i][c]);
        t_text(x + 24, y, up, &FONT_WORD, PAL_WHITE, 1, ALIGN_LEFT);
        zero(up, sizeof(up));
    }
    t_text(W / 2, 138, "Paper only. Never photo or type it.", &FONT_TINY, PAL_RED, 1, ALIGN_CENTER);
    t_text(W / 2, 152, last ? "< > FLIP   A DONE" : "< > FLIP   A NEXT", &FONT_TINY, PAL_GREY, 1, ALIGN_CENTER);
}

static void show_handle(screen *s, const event *e)
{
    show_s *w = (show_s *)s;
    int pages = (w->n + 3) / 4;
    if (e->kind == EV_NAV && (e->value == NAV_RIGHT || e->value == NAV_DOWN || e->value == NAV_PGDN)) {
        if (w->page < pages - 1) w->page++;
    } else if (e->kind == EV_NAV && (e->value == NAV_LEFT || e->value == NAV_UP || e->value == NAV_PGUP)) {
        if (w->page) w->page--;
    } else if (e->kind == EV_SELECT || e->kind == EV_TAP) {
        if (w->page < pages - 1) w->page++;
        else {
            void (*done)(void) = w->done;
            ui_pop();
            if (done) done();
        }
    } else if (e->kind == EV_BACK && w->page) {
        w->page--;
    } else if (e->kind == EV_BACK || e->kind == EV_HOME) {
        ui_pop();
    }
}

static void show_destroy(screen *s) { zero(s, sizeof(show_s)); free(s); }

static void show_words(const char *title, char words[][9], int n, void (*done)(void))
{
    show_s *w = calloc(1, sizeof(*w));
    w->s.title = title;
    w->s.mode = SCR_MENU;
    w->s.signer = 1;
    w->s.render = show_render;
    w->s.handle = show_handle;
    w->s.destroy = show_destroy;
    memcpy(w->words, words, sizeof(w->words[0]) * (size_t)n);
    w->n = n;
    w->done = done;
    ui_push(&w->s);
}

/* ---------------------------------------------------------------- word entry */

typedef const char *(*words_fn)(char words[][9], int n);

typedef struct {
    screen s;
    int pos[24], npos, nw;
    char words[24][9];
    textbuf buf;
    char error[40];
    char opts[6][9];
    int nopts;
    words_fn done;
} entry_s;

static int completions(const char *prefix, char out[][9], int limit)
{
    uint16_t lo, hi;
    int n = 0, l = (int)strlen(prefix);
    if (!l) return 0;
    bip39_range(prefix, (uint8_t)l, &lo, &hi);
    for (uint16_t i = lo; i < hi && n < limit; i++) bip39_word(i, out[n++]);
    return n;
}

static void entry_refresh(entry_s *w) { w->nopts = completions(w->buf.text, w->opts, 6); }

static void entry_accept(entry_s *w, const char *word)
{
    const char *err;
    snprintf(w->words[w->nw++], 9, "%s", word);
    tb_wipe(&w->buf);
    w->nopts = 0;
    if (w->nw == w->npos) {
        unsigned g = ui_gen();
        err = w->done(w->words, w->nw);
        if (err && ui_gen() == g) {
            snprintf(w->error, sizeof(w->error), "%s", err);
            w->nw--;
            zero(w->words[w->nw], 9);
        }
    }
}

static void entry_render(screen *s, int frame)
{
    entry_s *w = (entry_s *)s;
    int i = w->nw < w->npos ? w->nw : w->npos - 1, up = kbd_top() < H;
    char t[24];
    t_canvas();
    t_sky(&SKY_12_FLAT, 12);
    ui_status_bar(s);
    t_stamp(1);
    t_window(6, 22, W - 7, H - 6, s->title, B_LIGHT);
    snprintf(t, sizeof(t), "WORD #%d", w->pos[i]);
    t_text(18, 36, t, &FONT_BIG, PAL_WHITE, 1, ALIGN_LEFT);
    snprintf(t, sizeof(t), "%d/%d", w->nw + 1 > w->npos ? w->npos : w->nw + 1, w->npos);
    t_text(W - 18, 42, t, &FONT_BODY, PAL_GREY, 1, ALIGN_RIGHT);
    t_text_field(16, 58, 170, 76, w->buf.text, w->buf.pos, frame, 0, 0);
    for (int n = 0; n < w->nopts && n < 4; n++)
        t_text(184 + (n % 2) * 64, 58 + (n / 2) * 12, w->opts[n], &FONT_BODY, n == 0 ? PAL_GOLD : PAL_GREY, 1, ALIGN_LEFT);
    if (up) {
        if (w->error[0]) t_text(184, 72, w->error, &FONT_TINY, PAL_RED, 1, ALIGN_LEFT);
        t_bar(18, 79, W - 19, 82, (double)w->nw / w->npos, PAL_GOLD, PAL_GOLD_DK, 0);
        return;
    }
    t_bar(18, 86, W - 19, 92, (double)w->nw / w->npos, PAL_GOLD, PAL_GOLD_DK, 0);
    if (w->nw) {
        char prev[64] = "";
        int from = w->nw > 3 ? w->nw - 3 : 0;
        if (w->nw > 3) strcat(prev, "... ");
        for (int k = from; k < w->nw; k++) { strcat(prev, w->words[k]); if (k < w->nw - 1) strcat(prev, " "); }
        t_text(18, 100, prev, &FONT_TINY, PAL_GREY, 1, ALIGN_LEFT);
        zero(prev, sizeof(prev));
    }
    if (w->error[0]) t_text(18, 112, w->error, &FONT_TINY, PAL_RED, 1, ALIGN_LEFT);
    t_text(18, 136, "Y NEXT  " BTN_ZR " 1ST MATCH  B BACK", &FONT_TINY, PAL_GREY, 1, ALIGN_LEFT);
}

static void entry_handle(screen *s, const event *e)
{
    entry_s *w = (entry_s *)s;
    if (e->kind == EV_CHAR && ((e->value >= 'a' && e->value <= 'z') || (e->value >= 'A' && e->value <= 'Z'))) {
        event lc = *e;
        char o[2][9];
        int last = w->nw == w->npos - 1;
        if (lc.value < 'a') lc.value += 32;
        if (w->buf.len >= 8) return;
        tb_apply(&w->buf, &lc);
        w->error[0] = 0;
        entry_refresh(w);
        /* taken by itself only when typed in full and no longer word starts with it */
        if (completions(w->buf.text, o, 2) == 1 && !strcmp(o[0], w->buf.text) && !last) entry_accept(w, o[0]);
        return;
    }
    if (e->kind == EV_BACKSPACE) {
        if (!w->buf.len && w->nw) {
            char prev[9];
            memcpy(prev, w->words[--w->nw], 9);
            zero(w->words[w->nw], 9);
            tb_init(&w->buf, prev, 8);
            zero(prev, 9);
        } else if (!w->buf.len) {
            ui_pop();
            return;
        } else {
            tb_apply(&w->buf, e);
        }
        w->error[0] = 0;
        entry_refresh(w);
    } else if (e->kind == EV_SUBMIT || e->kind == EV_TAB || (e->kind == EV_CHAR && e->value == ' ')) {
        int exact = 0;
        if (!w->buf.len) return;
        entry_refresh(w);
        for (int k = 0; k < w->nopts; k++) if (!strcmp(w->opts[k], w->buf.text)) exact = 1;
        if (exact) entry_accept(w, w->buf.text);
        else if (w->nopts == 1 || (w->nopts && e->kind == EV_TAB)) { char x[9]; memcpy(x, w->opts[0], 9); entry_accept(w, x); zero(x, 9); }
        else snprintf(w->error, sizeof(w->error), "%s", w->nopts ? "More letters, or " BTN_ZR : "Not a seed word");
    } else if (e->kind == EV_TAP) {
        /* a tap on a suggested word takes it */
        for (int n = 0; n < w->nopts && n < 4; n++) {
            int x = 184 + (n % 2) * 64, y = 58 + (n / 2) * 12;
            if (e->x >= x - 2 && e->x < x + 62 && e->y >= y - 2 && e->y < y + 11) {
                char x2[9];
                memcpy(x2, w->opts[n], 9);
                entry_accept(w, x2);
                zero(x2, 9);
                return;
            }
        }
    } else if (e->kind == EV_CANCEL) {
        ui_pop();
    }
}

static void entry_destroy(screen *s)
{
    entry_s *w = (entry_s *)s;
    tb_wipe(&w->buf);
    zero(w, sizeof(*w));
    free(w);
}

static void word_entry(const char *title, const int *positions, int n, words_fn done)
{
    entry_s *w = calloc(1, sizeof(*w));
    w->s.title = title;
    w->s.mode = SCR_TEXT;
    w->s.signer = 1;
    w->s.text_kind = TK_WORDS;
    w->s.text_prompt = title;
    w->s.text_max = 8;
    w->s.render = entry_render;
    w->s.handle = entry_handle;
    w->s.destroy = entry_destroy;
    memcpy(w->pos, positions, sizeof(int) * (size_t)n);
    w->npos = n;
    w->done = done;
    tb_init(&w->buf, "", 8);
    ui_push(&w->s);
}

/* ================================================================ flow state */

static struct {
    char network[16];
    /* randomness you add (core/seed.py new_mnemonic labels) */
    char dice[201];
    char coins[257];
    char cards[200];
    uint8_t mash[4096];
    int mash_len;
    double bits_dice, bits_coins, bits_cards, bits_mash;
    /* the seed being set up */
    char words[24][9];
    int nwords;
    char pp[VAULT_PP_MAX + 1];
    int store_pp;
    char pin[17];
    /* SETUP flows */
    char dpin[17];
    screen *menu;
    /* camera noise (3DS): a hash of raw frames, gathered before NEW WALLET */
    uint8_t cam[32];
    int has_cam;
} fl;

static void flow_wipe(void) { zero(&fl, sizeof(fl)); }

static void cam_noise_work(void *a) { (void)a; fl.has_cam = plat_cam_noise(fl.cam); }

static void mnemonic(char *out, size_t cap)
{
    out[0] = 0;
    for (int i = 0; i < fl.nwords; i++) {
        strncat(out, fl.words[i], cap - strlen(out) - 1);
        if (i < fl.nwords - 1) strncat(out, " ", cap - strlen(out) - 1);
    }
}

static void words_from_entropy(const uint8_t *ent, int n)
{
    uint16_t idx[24];
    bip39_indices(ent, (uint8_t)n, idx);
    fl.nwords = n;
    for (int i = 0; i < n; i++) bip39_word(idx[i], fl.words[i]);
    zero(idx, sizeof(idx));
}

/* ---------------------------------------------------------------- READY */

static void go_home(void *arg) { (void)arg; flow_wipe(); home_start(); }

static void ready(void)
{
    static char fp[24];
    static const char *L[4];
    snprintf(fp, sizeof(fp), "Fingerprint %s", signer_fingerprint());
    L[0] = "Your wallet is set up."; L[1] = ""; L[2] = fp; L[3] = "Starting in VAULT mode.";
    ui_home_clear();
    ui_push(message_screen("READY!", L, 4, "LEVEL UP", B_LIGHT, go_home, NULL));
}

/* ---------------------------------------------------------------- set PIN */

static int setup_result;
static void do_setup(void *arg)
{
    char m[VAULT_SECRET_MAX + 1];
    (void)arg;
    mnemonic(m, sizeof(m));
    setup_result = signer_setup(fl.pin, m, fl.network, fl.pp, fl.store_pp);
    zero(m, sizeof(m));
    zero(fl.pin, sizeof(fl.pin));
}

static void setup_done(void *arg)
{
    (void)arg;
    if (setup_result == V_OK) { ready(); return; }
    {
        static const char *const L[] = { "The vault couldn't be written.", "Is the SD card full or locked?" };
        ui_push(message_screen("OOPS", L, 2, NULL, B_RED, NULL, NULL));
    }
}

static const char *pin_again(screen *s, const char *pin)
{
    (void)s;
    if (strcmp(pin, fl.pin)) return "PINs don't match";
    ui_pop();                       /* REPEAT PIN */
    ui_pop();                       /* NEW PIN */
    ui_job("SECURING SEED...", do_setup, setup_done, NULL);
    return NULL;
}

static const char *pin_first(screen *s, const char *pin)
{
    (void)s;
    snprintf(fl.pin, sizeof(fl.pin), "%s", pin);
    ui_push(&pin_screen("SET PIN", "REPEAT PIN", "Twice, to be sure", 0, pin_again)->s);
    return NULL;
}

static void set_pin(void)
{
    ui_push(&pin_screen("SET PIN", "NEW PIN", PIN_HINT, 0, pin_first)->s);
}

/* ---------------------------------------------------------------- passphrase */

static void keep_ask(void *a) { (void)a; fl.store_pp = 0; ui_pop(); set_pin(); }
static void keep_store(void *a) { (void)a; fl.store_pp = 1; ui_pop(); set_pin(); }

static const char *pp_second(void *arg, const char *pp)
{
    static const char *const INFO[] = { "Asking each time is safer:", "a stolen card can't open it." };
    menu_item it[2];
    (void)arg;
    if (strcmp(pp, fl.pp)) return "Doesn't match";
    ui_pop();
    ui_pop();
    memset(it, 0, sizeof(it));
    it[0].label = "ASK EVERY UNLOCK"; it[0].action = keep_ask;
    it[1].label = "STORE ENCRYPTED"; it[1].action = keep_store;
    ui_push(menu_screen("KEEP PASSPHRASE?", it, 2, INFO, 2, 1));
    ui_top()->signer = 1;
    return NULL;
}

static const char *pp_first(void *arg, const char *pp)
{
    screen *t;
    (void)arg;
    snprintf(fl.pp, sizeof(fl.pp), "%s", pp);
    t = text_screen("PASSPHRASE", "Type it again:", TK_PASSPHRASE, 1, VAULT_PP_MAX, "", pp_second, NULL);
    t->signer = 1;
    ui_push(t);
    return NULL;
}

static void pp_none(void *a) { (void)a; fl.pp[0] = 0; fl.store_pp = 1; ui_pop(); set_pin(); }

static void pp_add(void *a)
{
    screen *t;
    (void)a;
    t = text_screen("PASSPHRASE", "Optional 25th word:", TK_PASSPHRASE, 1, VAULT_PP_MAX, "", pp_first, NULL);
    t->signer = 1;
    ui_push(t);
}

static void ask_passphrase(void)
{
    static const char *const INFO[] = { "A passphrase makes a whole", "different wallet. Lose it = lose coins." };
    menu_item it[2];
    memset(it, 0, sizeof(it));
    it[0].label = "NO PASSPHRASE"; it[0].action = pp_none;
    it[1].label = "ADD PASSPHRASE"; it[1].action = pp_add;
    ui_push(menu_screen("PASSPHRASE?", it, 2, INFO, 2, 1));
    ui_top()->signer = 1;
}

/* ---------------------------------------------------------------- backup check */

static int quiz_pos[3];
static void show_for_quiz(void);

static void quiz_again(void *a) { (void)a; show_for_quiz(); }

static const char *quiz_check(char words[][9], int n)
{
    int ok = 1;
    (void)n;
    for (int i = 0; i < 3; i++) if (strcmp(words[i], fl.words[quiz_pos[i] - 1])) ok = 0;
    ui_pop();
    if (ok) { ask_passphrase(); return NULL; }
    {
        static const char *const L[] = { "One of those words doesn't match.", "Let's look at your backup again." };
        ui_push(message_screen("NOT QUITE", L, 2, NULL, B_RED, quiz_again, NULL));
    }
    return NULL;
}

static void quiz(void)
{
    uint8_t r[16];
    int k = 0;
    plat_random(r, sizeof(r));
    for (int i = 0; i < 16 && k < 3; i++) {
        int p = r[i] % fl.nwords + 1, dup = 0;
        for (int j = 0; j < k; j++) if (quiz_pos[j] == p) dup = 1;
        if (!dup) quiz_pos[k++] = p;
    }
    for (int p = 1; k < 3; p++) {                 /* (16 bytes always give 3; just in case) */
        int dup = 0;
        for (int j = 0; j < k; j++) if (quiz_pos[j] == p) dup = 1;
        if (!dup) quiz_pos[k++] = p;
    }
    for (int i = 0; i < 2; i++)                   /* sorted, as on the Cardputer */
        for (int j = 0; j < 2 - i; j++)
            if (quiz_pos[j] > quiz_pos[j + 1]) { int t = quiz_pos[j]; quiz_pos[j] = quiz_pos[j + 1]; quiz_pos[j + 1] = t; }
    word_entry("CHECK BACKUP", quiz_pos, 3, quiz_check);
}

static void show_for_quiz(void) { show_words("WRITE DOWN", fl.words, fl.nwords, quiz); }

/* ---------------------------------------------------------------- new wallet */

static void info_lines(const char **out, int *n)
{
    static char l2[64];
    int added = (fl.dice[0] != 0) + (fl.coins[0] != 0) + (fl.cards[0] != 0) + (fl.mash_len != 0);
    double total = fl.bits_dice + fl.bits_coins + fl.bits_cards + fl.bits_mash;
    out[0] = fl.has_cam ? "Mixed in: " DEVICE_UPPER " RNG, CAMERA" : "Mixed in: " DEVICE_UPPER " RNG";
    if (added) snprintf(l2, sizeof(l2), "You added %d source%s: %.0f bits", added, added > 1 ? "s" : "", total);
    else snprintf(l2, sizeof(l2), "Optional: add your own below.");
    out[1] = l2;
    *n = 2;
}

static void refresh_new_menu(void);

/* SHA-256 of the sources, as core/seed.py new_mnemonic does */
static void new_seed(int words)
{
    static const struct { const char *name; } USER[] = { {"button mashing"}, {"card shuffle"}, {"coin flips"} };
    sha256_ctx h;
    uint8_t rnd[32], d[32], out[32];
    sha256_init(&h);
    sha256_update(&h, (const uint8_t *)"czwallet-seed-v2", 16);
    plat_random(rnd, 32);
    sha256_update(&h, rnd, 32);
    sha256((const uint8_t *)fl.dice, (uint16_t)strlen(fl.dice), d);
    sha256_update(&h, (const uint8_t *)"dice", 4); sha256_update(&h, d, 32);
    sha256(fl.cam, fl.has_cam ? 32 : 0, d);                                     /* camera noise, if any */
    sha256_update(&h, (const uint8_t *)"camera", 6); sha256_update(&h, d, 32);
    sha256((const uint8_t *)"", 0, d);
    sha256_update(&h, (const uint8_t *)"chip", 4); sha256_update(&h, d, 32);     /* no chip */
    /* user sources by name, sorted: only the ones added */
    for (unsigned i = 0; i < sizeof(USER) / sizeof(USER[0]); i++) {
        const uint8_t *data = NULL;
        uint16_t len = 0;
        if (i == 0 && fl.mash_len) { data = fl.mash; len = (uint16_t)fl.mash_len; }
        if (i == 1 && fl.cards[0]) { data = (const uint8_t *)fl.cards; len = (uint16_t)strlen(fl.cards); }
        if (i == 2 && fl.coins[0]) { data = (const uint8_t *)fl.coins; len = (uint16_t)strlen(fl.coins); }
        if (!data) continue;
        sha256(data, len, d);
        sha256_update(&h, (const uint8_t *)"user:", 5);
        sha256_update(&h, (const uint8_t *)USER[i].name, (uint16_t)strlen(USER[i].name));
        sha256_update(&h, (const uint8_t *)"", 1);
        sha256_update(&h, d, 32);
    }
    sha256_final(&h, out);
    words_from_entropy(out, words);
    zero(rnd, 32); zero(d, 32); zero(out, 32); zero(&h, sizeof(h));
}

static void start12(void *a) { (void)a; new_seed(12); show_for_quiz(); }
static void start18(void *a) { (void)a; new_seed(18); show_for_quiz(); }
static void start24(void *a) { (void)a; new_seed(24); show_for_quiz(); }

static void dice_info(const char *r, char *out, int cap) { snprintf(out, (size_t)cap, "%d rolls = %.0f bits", (int)strlen(r), strlen(r) * 2.585); }
static const char *dice_ok(void *a, const char *r)
{
    (void)a;
    snprintf(fl.dice, sizeof(fl.dice), "%s", r);
    fl.bits_dice = strlen(r) * 2.585;
    ui_pop();
    refresh_new_menu();
    return NULL;
}
static void add_dice(void *a)
{
    text_opts o = { "123456", dice_info, 0 };
    (void)a;
    ui_push(text_screen_ex("DICE ROLLS", "Roll a die, type each result:", TK_NUMBER, 0, 200, "", dice_ok, NULL, &o));
    ui_top()->signer = 1;
}

static void coin_info(const char *f, char *out, int cap) { snprintf(out, (size_t)cap, "%d flips = %d bits", (int)strlen(f), (int)strlen(f)); }
static const char *coins_ok(void *a, const char *f)
{
    (void)a;
    snprintf(fl.coins, sizeof(fl.coins), "%s", f);
    for (char *c = fl.coins; *c; c++) if (*c >= 'a') *c -= 32;
    fl.bits_coins = (double)strlen(f);
    ui_pop();
    refresh_new_menu();
    return NULL;
}
static void add_coins(void *a)
{
    text_opts o = { "HTht", coin_info, 0 };
    (void)a;
    ui_push(text_screen_ex("COIN FLIPS", "Flip a coin, type H or T:", TK_TEXT, 0, 256, "", coins_ok, NULL, &o));
    ui_top()->signer = 1;
}

/* core/seed.py parse_cards: "AS 7h 10D kc" -> AS 7H TD KC; refuses repeats */
static int parse_cards(const char *text, char out[52][3], const char **err)
{
    char t[200], *p = t;
    int n = 0, spaced;
    size_t k = 0;
    for (const char *s = text; *s && k < sizeof(t) - 1; s++) {
        if (s[0] == '1' && s[1] == '0') { t[k++] = 'T'; s++; continue; }
        t[k++] = (char)(*s >= 'a' && *s <= 'z' ? *s - 32 : *s);
    }
    t[k] = 0;
    while (*p == ' ') p++;
    spaced = strchr(p, ' ') != NULL;
    while (*p) {
        char tok[3] = { 0 };
        int len = 0;
        if (spaced) { while (*p == ' ') p++; if (!*p) break; while (p[len] && p[len] != ' ') len++; }
        else len = p[1] ? 2 : 1;
        if (len != 2 || !strchr("A23456789TJQK", p[0]) || !strchr("SHDC", p[1])) { *err = "Cards like AS 7H TD KC"; return -1; }
        tok[0] = p[0]; tok[1] = p[1];
        for (int i = 0; i < n; i++) if (!strcmp(out[i], tok)) { *err = "A card appears twice"; return -1; }
        if (n >= 52) { *err = "More than a deck"; return -1; }
        memcpy(out[n++], tok, 3);
        p += len;
    }
    if (!n) { *err = "Cards like AS 7H TD KC"; return -1; }
    return n;
}

static double card_bits(int n)
{
    double b = 0;
    for (int i = 0; i < n && i < 52; i++) b += log2(52.0 - i);
    return b;
}

static void card_info(const char *text, char *out, int cap)
{
    char cards[52][3];
    const char *err = NULL;
    int n = parse_cards(text, cards, &err);
    if (n < 0) snprintf(out, (size_t)cap, "Cards like AS 7H TD KC");
    else snprintf(out, (size_t)cap, "%d cards = %.0f bits", n, card_bits(n));
}

static const char *cards_ok(void *a, const char *text)
{
    char cards[52][3];
    const char *err = NULL;
    int n = parse_cards(text, cards, &err);
    (void)a;
    if (n < 0) return err;
    fl.cards[0] = 0;
    for (int i = 0; i < n; i++) {
        strcat(fl.cards, cards[i]);
        if (i < n - 1) strcat(fl.cards, " ");
    }
    fl.bits_cards = card_bits(n);
    ui_pop();
    refresh_new_menu();
    return NULL;
}

static void add_cards(void *a)
{
    text_opts o = { "A23456789TJQKSHDCatjqkshdc10 ", card_info, 0 };
    (void)a;
    ui_push(text_screen_ex("CARD SHUFFLE", "Shuffle well, type cards in order:", TK_TEXT, 0, 160, "", cards_ok, NULL, &o));
    ui_top()->signer = 1;
}

/* ---------------------------------------------------------------- button mashing */

typedef struct {
    screen s;
    int count;
    double bits;
    uint32_t last_keys;
    uint64_t last_t, gap;
} mash_s;

static void mash_render(screen *s, int frame)
{
    mash_s *m = (mash_s *)s;
    double frac = m->bits / 128 > 1 ? 1 : m->bits / 128;
    char line[48], stars[40];
    int k = m->count % 33;
    (void)frame;
    t_canvas();
    t_sky(&SKY_12, 12);
    ui_status_bar(s);
    t_stamp(1);
    t_window(10, 22, W - 11, H - 10, "BUTTON MASHING", B_LIGHT);
    t_text(W / 2, 38, "Press buttons and tap, as", &FONT_BODY, PAL_LIGHT, 1, ALIGN_CENTER);
    t_text(W / 2, 52, "randomly as you can. Vary it.", &FONT_BODY, PAL_LIGHT, 1, ALIGN_CENTER);
    t_bar(30, 74, W - 31, 86, frac, frac >= 1 ? PAL_GOLD : PAL_CYAN, frac >= 1 ? PAL_GOLD_DK : PAL_CYAN_DK, 1);
    snprintf(line, sizeof(line), "%d PRESSES  %.0f BITS", m->count, m->bits > 256 ? 256 : m->bits);
    t_text(W / 2, 96, line, &FONT_BODY, PAL_GOLD, 1, ALIGN_CENTER);
    memset(stars, '*', (size_t)(k > 32 ? 32 : k));
    stars[k > 32 ? 32 : k] = 0;
    t_text(W / 2, 116, stars, &FONT_TINY, PAL_GREY, 1, ALIGN_CENTER);
    t_text(W / 2, 138, BTN_PLUS " DONE   " BTN_MINUS " CANCEL", &FONT_TINY, PAL_LIGHT, 1, ALIGN_CENTER);
}

static void mash_handle(screen *s, const event *e)
{
    mash_s *m = (mash_s *)s;
    uint8_t rec[48];
    plat_motion mo;
    uint64_t now = plat_ticks();
    uint32_t v = (uint32_t)e->kind << 16 | (uint32_t)(e->value & 0xFFFF);
    if (e->kind == EV_HOME) {                     /* + : done */
        if (m->count) {
            fl.bits_mash = m->bits > 256 ? 256 : m->bits;
            ui_pop();
            refresh_new_menu();
        } else {
            ui_pop();
        }
        return;
    }
    if (e->kind == EV_HOTKEY && e->value == '-') {    /* - : cancel */
        zero(fl.mash, sizeof(fl.mash));
        fl.mash_len = 0;
        ui_pop();
        return;
    }
    if (e->kind == EV_TAP) v ^= (uint32_t)(e->x << 8 | e->y) << 1;
    /* what counts most is exactly when (the tick counter) and how the
     * Switch was moving; which button, less: people press in patterns */
    plat_motion_read(&mo);
    memcpy(rec, &v, 4);
    for (int i = 0; i < 8; i++) rec[4 + i] = (uint8_t)(now >> (56 - 8 * i));
    memcpy(rec + 12, &mo, sizeof(mo));
    if (fl.mash_len + 36 <= (int)sizeof(fl.mash)) { memcpy(fl.mash + fl.mash_len, rec, 36); fl.mash_len += 36; }
    zero(rec, sizeof(rec));
    zero(&mo, sizeof(mo));
    m->count++;
    /* 2 bits a press, none for a held button auto-repeating evenly */
    if (m->last_t) {
        uint64_t gap = now - m->last_t, d = gap > m->gap ? gap - m->gap : m->gap - gap;
        int repeat = v == m->last_keys && gap < PLAT_HZ / 1000 * 60 && d < PLAT_HZ / 1000 * 5;   /* 60 ms, 5 ms */
        if (!repeat) m->bits += 2;
        m->gap = gap;
    } else {
        m->bits += 2;
    }
    m->last_keys = v;
    m->last_t = now;
}

static void add_mash(void *a)
{
    mash_s *m = calloc(1, sizeof(*m));
    (void)a;
    zero(fl.mash, sizeof(fl.mash));
    fl.mash_len = 0;
    m->s.title = "BUTTON MASHING";
    m->s.mode = SCR_MENU;
    m->s.signer = 1;
    m->s.render = mash_render;
    m->s.handle = mash_handle;
    ui_push(&m->s);
}

/* ---------------------------------------------------------------- dice only */

static int dice_only_n;
static const int DICE_MIN[3] = { 50, 75, 99 };

static int dmin(void) { return DICE_MIN[(dice_only_n - 12) / 6]; }
static void donly_info(const char *r, char *out, int cap)
{
    snprintf(out, (size_t)cap, "%d/%d rolls = %.0f bits", (int)strlen(r), dmin(), strlen(r) * 2.585);
}

static const char *donly_ok(void *a, const char *r)
{
    static char err[40];
    uint8_t e[32];
    (void)a;
    if ((int)strlen(r) < dmin()) { snprintf(err, sizeof(err), "need at least %d rolls", dmin()); return err; }
    sha256((const uint8_t *)r, (uint16_t)strlen(r), e);
    words_from_entropy(e, dice_only_n);
    zero(e, sizeof(e));
    ui_pop();
    show_for_quiz();
    return NULL;
}

static void donly_pick(void *a)
{
    text_opts o = { "123456", donly_info, 0 };
    static char prompt[40];
    dice_only_n = (int)(intptr_t)a;
    snprintf(prompt, sizeof(prompt), "Type %d+ real dice rolls:", dmin());
    ui_push(text_screen_ex("DICE ONLY", prompt, TK_NUMBER, 0, 300, "", donly_ok, NULL, &o));
    ui_top()->signer = 1;
}

static void donly_menu(void *a)
{
    menu_item it[3];
    (void)a;
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "12 WORDS", donly_pick, (void *)(intptr_t)12, "50+ ROLLS", PAL_GREY, NULL };
    it[1] = (menu_item){ "18 WORDS", donly_pick, (void *)(intptr_t)18, "75+ ROLLS", PAL_GREY, NULL };
    it[2] = (menu_item){ "24 WORDS", donly_pick, (void *)(intptr_t)24, "99+ ROLLS", PAL_GREY, NULL };
    ui_push(menu_screen("DICE ONLY", it, 3, NULL, 0, 1));
    ui_top()->signer = 1;
}

static void dice_only(void *a)
{
    static const char *const L[] = {
        "Your seed comes from your rolls", "and nothing else, so you can", "check it with another tool:",
        "SHA-256 of the rolls as typed.", "Use real dice, roll honestly,", "never pick numbers yourself." };
    (void)a;
    ui_push(message_screen("DICE ONLY", L, 6, NULL, B_LIGHT, donly_menu, NULL));
    ui_top()->signer = 1;
}

/* ---------------------------------------------------------------- the menu */

static char rd[4][16];

static void new_items(menu_item *it)
{
    memset(it, 0, sizeof(menu_item) * 8);
    it[0] = (menu_item){ "12 WORDS", start12, NULL, NULL, 0, NULL };
    it[1] = (menu_item){ "18 WORDS", start18, NULL, NULL, 0, NULL };
    it[2] = (menu_item){ "24 WORDS", start24, NULL, NULL, 0, NULL };
    it[3] = (menu_item){ "ADD DICE ROLLS", add_dice, NULL, NULL, 0, NULL };
    it[4] = (menu_item){ "ADD BUTTON MASHING", add_mash, NULL, NULL, 0, NULL };
    it[5] = (menu_item){ "ADD COIN FLIPS", add_coins, NULL, NULL, 0, NULL };
    it[6] = (menu_item){ "ADD CARD SHUFFLE", add_cards, NULL, NULL, 0, NULL };
    it[7] = (menu_item){ "DICE ONLY", dice_only, NULL, "ADVANCED", PAL_GREY, NULL };
    if (fl.dice[0]) { snprintf(rd[0], 16, "%.0f BITS", fl.bits_dice); it[3].right = rd[0]; it[3].right_color = PAL_GOLD; }
    if (fl.mash_len) { snprintf(rd[1], 16, "%.0f BITS", fl.bits_mash); it[4].right = rd[1]; it[4].right_color = PAL_GOLD; }
    if (fl.coins[0]) { snprintf(rd[2], 16, "%.0f BITS", fl.bits_coins); it[5].right = rd[2]; it[5].right_color = PAL_GOLD; }
    if (fl.cards[0]) { snprintf(rd[3], 16, "%.0f BITS", fl.bits_cards); it[6].right = rd[3]; it[6].right_color = PAL_GOLD; }
}

static void refresh_new_menu(void)
{
    menu_item it[8];
    const char *info[2];
    int n;
    if (!fl.menu) return;
    new_items(it);
    menu_set_items(fl.menu, it, 8);
    info_lines(info, &n);
    menu_set_info(fl.menu, info, n);
}

static void new_menu_destroy(screen *s)
{
    if (fl.menu == s) fl.menu = NULL;
    free(s);
}

void secure_create(const char *network)
{
    menu_item it[8];
    const char *info[2];
    int n;
    flow_wipe();
    snprintf(fl.network, sizeof(fl.network), "%s", network);
    /* a few camera frames are hashed for extra randomness (the Cardputer's
     * "GATHERING RANDOMNESS..."): sensor noise, even in the dark */
    if (camera_available()) ui_job("GATHERING RANDOMNESS...", cam_noise_work, NULL, NULL);
    new_items(it);
    info_lines(info, &n);
    fl.menu = menu_screen("NEW WALLET", it, 8, info, n, 1);
    fl.menu->signer = 1;
    fl.menu->destroy = new_menu_destroy;
    ui_push(fl.menu);
}

/* ---------------------------------------------------------------- restore */

/* SCAN SEEDQR: SeedSigner's Standard SeedQR, 4 digits a word */
static void seedqr_got(const scanned *res, void *a)
{
    uint16_t idx[24] = { 0 };
    int n = (int)(strlen(res->text) / 4), bad = 0;
    if (n != 12 && n != 24) n = 0, bad = 1;
    (void)a;
    for (int i = 0; i < n; i++) {
        idx[i] = (uint16_t)((res->text[4 * i] - '0') * 1000 + (res->text[4 * i + 1] - '0') * 100 +
                            (res->text[4 * i + 2] - '0') * 10 + (res->text[4 * i + 3] - '0'));
        if (idx[i] > 2047) bad = 1;
    }
    if (bad || !bip39_check(idx, (uint8_t)n)) {
        static const char *L1[] = { "not a SeedQR" }, *L2[] = { "SeedQR checksum failed" };
        zero(idx, sizeof(idx));
        ui_push(message_screen("NOT A SEEDQR", bad ? L1 : L2, 1, NULL, B_RED, NULL, NULL));
        return;
    }
    for (int i = 0; i < n; i++) bip39_word(idx[i], fl.words[i]);
    fl.nwords = n;
    zero(idx, sizeof(idx));
    ui_pop();                             /* RESTORE */
    ask_passphrase();
}

static void restore_scan(void *a)
{
    screen *s = scan_screen("SCAN SEEDQR", "POINT AT A SEEDQR", ACCEPT(SC_SEEDQR), seedqr_got, NULL, NULL, NULL);
    (void)a;
    s->signer = 1;
    ui_push(s);
}

static const char *restored(char words[][9], int n)
{
    uint16_t idx[24];
    for (int i = 0; i < n; i++) {
        uint16_t lo, hi;
        bip39_range(words[i], (uint8_t)strlen(words[i]), &lo, &hi);
        idx[i] = lo;
    }
    if (!bip39_check(idx, (uint8_t)n)) { zero(idx, sizeof(idx)); return "Checksum failed: a word is wrong"; }
    zero(idx, sizeof(idx));
    memcpy(fl.words, words, sizeof(fl.words[0]) * (size_t)n);
    fl.nwords = n;
    ui_pop();                             /* the word entry */
    ui_pop();                             /* RESTORE */
    ask_passphrase();
    return NULL;
}

static void restore_n(void *a)
{
    static int pos[24];
    int n = (int)(intptr_t)a;
    for (int i = 0; i < n; i++) pos[i] = i + 1;
    word_entry("RESTORE", pos, n, restored);
}

void secure_restore(const char *network)
{
    static const char *const INFO[] = { "Type 4 letters of each", "word, then Y (space)." };
    menu_item it[4];
    int n = 3;
    flow_wipe();
    snprintf(fl.network, sizeof(fl.network), "%s", network);
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "12 WORDS", restore_n, (void *)(intptr_t)12, NULL, 0, NULL };
    it[1] = (menu_item){ "18 WORDS", restore_n, (void *)(intptr_t)18, NULL, 0, NULL };
    it[2] = (menu_item){ "24 WORDS", restore_n, (void *)(intptr_t)24, NULL, 0, NULL };
    if (camera_available()) it[n++] = (menu_item){ "SCAN SEEDQR", restore_scan, NULL, NULL, 0, NULL };
    ui_push(menu_screen("RESTORE", it, n, INFO, 2, 1));
    ui_top()->signer = 1;
}

/* ================================================================ unlock */

static void game_exit_locked(void) { ui_home_clear(); ui_push(title_screen()); ui_push(locked_screen()); }
static void game_exit_new(void) { ui_home_clear(); ui_push(title_screen()); }

static void after_unlock_fail(int r, screen *pin, int left)
{
    if (r == V_WRONG) { pin_wrong(pin, left); return; }
    if (r == V_WIPED) {
        static const char *const L[] = { "Too many wrong PINs.", "The seed was erased.", "Restore from your words." };
        signer_wipe_device();
        ui_home_clear();
        ui_push(welcome_screen());
        ui_push(message_screen("WIPED", L, 3, NULL, B_RED, NULL, NULL));
        return;
    }
    if (r == V_WIPE_PIN) {
        /* the wipe PIN: just a first start, no word of it */
        signer_wipe_device();
        ui_home_clear();
        ui_push(title_screen());
        return;
    }
    if (r == V_GAME || r == V_GAME_WIPED) {
        /* the game PIN: COIN INVADERS instead of the wallet. Game + wipe has
         * erased everything first; leaving then shows a first start */
        if (r == V_GAME_WIPED) signer_wipe_device();
        ui_home_clear();
        ui_push(arcade_screen(r == V_GAME ? game_exit_locked : game_exit_new));
        return;
    }
    ((pin_s *)pin)->working = NULL;
    if (r == V_BOUND) {
        static const char *SAME[] = { "This vault is tied to the " DEVICE_NAME " it was made on, and this isn't it (or its key can't be read).",
                                      "", "Nothing was counted as a wrong PIN.", "Restore here from your seed words instead." };
        static char other[96];
        static const char *OTHER[] = { other, "", "Nothing was counted as a wrong PIN.", "Restore here from your seed words instead." };
        const char *kind = vault_bound_kind(), *name = !strcmp(kind, "3ds") ? "3DS" : "Switch";
        int same = !strcmp(kind, CONSOLE_KIND);
        static char title[24];
        snprintf(other, sizeof(other), "This vault was made on a %s and is tied to it: it only opens there.", name);
        snprintf(title, sizeof(title), same ? "ANOTHER %s" : "TIED TO A %s", same ? DEVICE_UPPER : (!strcmp(kind, "3ds") ? "3DS" : "SWITCH"));
        ((pin_s *)pin)->working = NULL;
        snprintf(((pin_s *)pin)->error, 48, "Tied to another console");
        ui_push(message_screen(title, same ? SAME : OTHER, 4, NULL, B_RED, NULL, NULL));
        return;
    }
    if (r == V_NOMEM) {
        static char l1[64];
        static const char *L[4];
        snprintf(l1, sizeof(l1), "%u MiB to open. The " DEVICE_NAME " can't spare that.", (unsigned)(vault_needs_kib() / 1024));
        L[0] = "This vault was made on a bigger device: it needs"; L[1] = l1;
        L[2] = "Nothing was counted as a wrong PIN.";
        L[3] = "Restore here from your seed words instead.";
        snprintf(((pin_s *)pin)->error, 48, "Needs more memory than this " DEVICE_NAME " has");
        ui_push(message_screen("TOO BIG HERE", L, 4, NULL, B_RED, NULL, NULL));
        return;
    }
    snprintf(((pin_s *)pin)->error, 48, "%s", r == V_CHIP ? "Needs the Cardputer's secure chip" : "Couldn't read the vault");
}

/* LOGIN COUNTDOWN: the PIN was right, the wallet opens when this reaches
 * zero. Keys can't skip it; + gives up (the PIN is asked again). */
static void cd_render(screen *s, int frame)
{
    int left = signer_login_wait(), m, sec, h;
    char clock[16];
    static const char *const L[] = { "PIN accepted. The wallet opens", "when the countdown ends.",
                                     "Keep the " DEVICE_NAME " on.", "", BTN_PLUS " GIVE UP" };
    (void)frame;
    if (left == 0 && signer_finish_login()) { ui_home_clear(); home_start(); return; }
    if (left < 0) { ui_home_clear(); ui_push(title_screen()); ui_push(locked_screen()); return; }
    screen_bg(s, 1);
    t_window(6, 22, W - 7, H - 6, "LOGIN COUNTDOWN", B_GOLD);
    m = left / 60; sec = left % 60; h = m / 60; m %= 60;
    if (h) snprintf(clock, sizeof(clock), "%d:%02d:%02d", h, m, sec);
    else snprintf(clock, sizeof(clock), "%02d:%02d", m, sec);
    t_text(W / 2, 48, clock, &FONT_BIG, PAL_GOLD, 1, ALIGN_CENTER);
    for (int i = 0; i < 5; i++) t_text(16, 88 + i * 12, L[i], &FONT_BODY, PAL_LIGHT, 1, ALIGN_LEFT);
}

static void cd_handle(screen *s, const event *e)
{
    (void)s;
    if (e->kind == EV_HOME || e->kind == EV_BACK) {
        signer_cancel_login();
        ui_home_clear();
        ui_push(title_screen());
        ui_push(locked_screen());
    }
}

static screen *countdown_screen(void)
{
    screen *s = calloc(1, sizeof(*s));
    s->title = "LOGIN COUNTDOWN";
    s->mode = SCR_MENU;
    s->signer = 1;
    s->render = cd_render;
    s->handle = cd_handle;
    return s;
}

static char unlock_pin[17];
static screen *unlock_scr;

uint32_t unlock_last_ms;      /* the last unlock, PIN in to the wallet open (SETUP › ABOUT) */

static void unlock_run(const char *pp)
{
    int left = 0, r;
    uint64_t t0 = plat_real_ticks();
    pin_working(unlock_scr, "UNLOCKING...");
    r = signer_unlock(unlock_pin, pp, &left);
    zero(unlock_pin, sizeof(unlock_pin));
    if (r == V_OK) {
        ui_home_clear();
        home_start();
        unlock_last_ms = (uint32_t)((plat_real_ticks() - t0) / (PLAT_HZ / 1000));
        return;
    }
    if (r == V_WAIT) { ui_home_clear(); ui_push(title_screen()); ui_push(countdown_screen()); return; }
    after_unlock_fail(r, unlock_scr, left);
}

static const char *unlock_pp(void *a, const char *pp)
{
    (void)a;
    ui_pop();                             /* the passphrase screen */
    unlock_run(pp);
    return NULL;
}

static const char *unlock_got(screen *s, const char *pin)
{
    unlock_scr = s;
    snprintf(unlock_pin, sizeof(unlock_pin), "%s", pin);
    if (signer_passphrase_stored()) unlock_run(NULL);
    else {
        text_opts o = { NULL, NULL, 1 };
        ui_push(text_screen_ex("PASSPHRASE", "Passphrase (empty = none):", TK_PASSPHRASE, 1, VAULT_PP_MAX, "", unlock_pp, NULL, &o));
        ui_top()->signer = 1;
    }
    return NULL;
}

void secure_unlock(void)
{
    ui_push(&pin_screen("UNLOCK", "ENTER PIN", NULL, 1, unlock_got)->s);
}

/* the LOCKED screen (ui/flow.py LockedScreen) */
static void locked_render(screen *s, int frame)
{
    (void)frame;
    t_canvas();
    t_sky(&SKY_12, 12);
    ui_status_bar(s);
    t_window(40, 22, W - 41, 128, "LOCKED", B_LIGHT);
    t_image(&SPR_LOCK_VAULT, W / 2 - 8, 40, 2);
    t_text(W / 2, 66, "A TO UNLOCK", &FONT_BODY, PAL_WHITE, 1, ALIGN_CENTER);
    t_text(W / 2, 84, "Your seed is encrypted on the", &FONT_TINY, PAL_GREY, 1, ALIGN_CENTER);
    t_text(W / 2, 96, "SD card. Only your PIN opens", &FONT_TINY, PAL_GREY, 1, ALIGN_CENTER);
    t_text(W / 2, 108, "it, here or on a Cardputer.", &FONT_TINY, PAL_GREY, 1, ALIGN_CENTER);
    t_text(W / 2, 152, BTN_PLUS " ON THE TITLE: LEAVE THE APP", &FONT_TINY, PAL_DIM, 1, ALIGN_CENTER);
}

static void locked_handle(screen *s, const event *e)
{
    (void)s;
    if (e->kind == EV_SELECT || e->kind == EV_TAP) secure_unlock();
    else if (e->kind == EV_HOME) { ui_home_clear(); ui_push(title_screen()); }
}

screen *locked_screen(void)
{
    screen *s = calloc(1, sizeof(*s));
    s->title = "LOCKED";
    s->mode = SCR_MENU;
    s->render = locked_render;
    s->handle = locked_handle;
    return s;
}

/* ================================================================ SETUP flows */

/* ask your PIN (counts a try), then next(pin) */
static void (*after_pin)(void);
static const char *checked_note;

static const char *check_got(screen *s, const char *pin)
{
    int left = 0, r;
    pin_working(s, "CHECKING PIN...");
    r = signer_check_pin(pin, &left);
    if (r != V_OK) { after_unlock_fail(r, s, left); return NULL; }
    snprintf(fl.pin, sizeof(fl.pin), "%s", pin);
    ((pin_s *)s)->working = NULL;
    ui_pop();
    after_pin();
    return NULL;
}

static void with_pin(const char *title, const char *note, void (*next)(void))
{
    after_pin = next;
    checked_note = note;
    ui_push(&pin_screen(title, "YOUR PIN", note, 1, check_got)->s);
}

static void done_msg(const char *title, const char *const *l, int n, int border)
{
    zero(fl.pin, sizeof(fl.pin));
    zero(fl.dpin, sizeof(fl.dpin));
    if (ui_top() && ui_top()->on_show) ui_top()->on_show(ui_top());   /* the menu under it */
    ui_push(message_screen(title, l, n, NULL, border, NULL, NULL));
}

static void fail_msg(int r)
{
    static const char *L[1];
    L[0] = r == V_IN_USE ? "That PIN is already in use." : r == V_BAD_PIN ? "It must differ from your PIN." : "Couldn't save the vault.";
    zero(fl.pin, sizeof(fl.pin));
    zero(fl.dpin, sizeof(fl.dpin));
    ui_push(message_screen("OOPS", L, 1, NULL, B_RED, NULL, NULL));
}

/* SETUP › LIMITS › ONLINE CAP (core/signer.py set_cap): after your PIN */
static void cap_info(const char *text, char *out, int cap)
{
    char now[32];
    (void)text;
    fmt_sats(signer_cap(NULL), 0, now);
    snprintf(out, (size_t)cap, "Now %s a day. 0 = receive only", now);
}

static const char *cap_ok(void *a, const char *text)
{
    static const char *L[2];
    static char l0[64];
    char c[32];
    long long v = 0;
    (void)a;
    for (const char *p = text; *p; p++) { v = v * 10 + (*p - '0'); if (v > 2100000000000000LL) return "Too big"; }
    if (!*text) return "Type an amount";
    if (!signer_set_cap((int64_t)v)) {
        static const char *const LK[] = { "The spending policy is locked:", "raising the online cap needs", "it unlocked (BYPASS PIN) first." };
        ui_pop();
        done_msg("POLICY LOCKED", LK, 3, B_RED);
        return NULL;
    }
    ui_pop();
    if (v) { fmt_sats(v, 0, c); snprintf(l0, sizeof(l0), "Up to %s sats a day while online.", c); }
    else snprintf(l0, sizeof(l0), "Online mode can only receive.");
    L[0] = l0;
    L[1] = "Bigger payments: sign with " RADIO_OFF_STATE ".";
    done_msg("ONLINE CAP", L, 2, B_GOLD);
    return NULL;
}

static void cap_ask(void)
{
    text_opts o = { "0123456789", cap_info, 0 };
    ui_push(text_screen_ex("ONLINE CAP", "Sats per day:", TK_NUMBER, 0, 16, "", cap_ok, NULL, &o));
}

void secure_online_cap(void) { with_pin("ONLINE CAP", "Your PIN first", cap_ask); }

/* change PIN */
static int job_r;
static void cp_job(void *a) { int l; (void)a; job_r = vault_change_pin(fl.pin, fl.dpin, &l); }
static void cp_done(void *a)
{
    static const char *const L[] = { "PIN changed." };
    (void)a;
    if (job_r == V_OK) done_msg("DONE", L, 1, B_LIGHT); else fail_msg(job_r);
}
static const char *cp_again(screen *s, const char *p2)
{
    (void)s;
    if (strcmp(p2, fl.dpin)) return "PINs don't match";
    ui_pop(); ui_pop();
    ui_job("SAVING...", cp_job, cp_done, NULL);
    return NULL;
}
static const char *cp_first(screen *s, const char *p1)
{
    (void)s;
    if (signer_is_bypass(p1)) return "That PIN is already in use";
    snprintf(fl.dpin, sizeof(fl.dpin), "%s", p1);
    ui_push(&pin_screen("CHANGE PIN", "REPEAT PIN", NULL, 0, cp_again)->s);
    return NULL;
}
static void cp_new(void) { ui_push(&pin_screen("CHANGE PIN", "NEW PIN", PIN_HINT, 0, cp_first)->s); }
void secure_change_pin(void) { with_pin("CHANGE PIN", "Your current PIN first", cp_new); }

/* wipe PIN */
static void wp_job(void *a) { int l; (void)a; job_r = vault_set_wipe_pin(fl.pin, fl.dpin, &l); }
static void wp_done(void *a)
{
    static const char *const L[] = { "Entering it at unlock erases", "everything here: the seed,", "settings. The " DEVICE_NAME " app starts",
                                     "like new. Only your seed words", "bring it back." };
    (void)a;
    if (job_r == V_OK) { signer_note_pins(-1, 1, NULL); done_msg("WIPE PIN ON", L, 5, B_RED); } else fail_msg(job_r);
}
static const char *wp_again(screen *s, const char *w2)
{
    (void)s;
    if (strcmp(w2, fl.dpin)) return "PINs don't match";
    ui_pop(); ui_pop();
    ui_job("SAVING...", wp_job, wp_done, NULL);
    return NULL;
}
static const char *wp_first(screen *s, const char *w1)
{
    (void)s;
    if (!strcmp(w1, fl.pin)) return "Must differ from your PIN";
    if (signer_is_bypass(w1)) return "That PIN is already in use";
    snprintf(fl.dpin, sizeof(fl.dpin), "%s", w1);
    ui_push(&pin_screen("WIPE PIN", "REPEAT IT", NULL, 0, wp_again)->s);
    return NULL;
}
static void wp_new(void) { ui_push(&pin_screen("WIPE PIN", "NEW WIPE PIN", PIN_HINT, 0, wp_first)->s); }
static void wp_clear_job(void *a) { int l; (void)a; job_r = vault_clear_wipe_pin(fl.pin, &l); }
static void wp_clear_done(void *a)
{
    static const char *const L[] = { "No wipe PIN now." };
    (void)a;
    if (job_r == V_OK) { signer_note_pins(-1, 0, NULL); done_msg("WIPE PIN OFF", L, 1, B_LIGHT); } else fail_msg(job_r);
}
static void wp_clear(void) { ui_job("SAVING...", wp_clear_job, wp_clear_done, NULL); }
static void wipe_set(void *a) { (void)a; ui_pop(); with_pin("WIPE PIN", "Your PIN first", wp_new); }
static void wipe_off(void *a) { (void)a; ui_pop(); with_pin("WIPE PIN", "Turn the wipe PIN off", wp_clear); }

void secure_wipe_pin_menu(void)
{
    static const char *const INFO[] = { "A PIN that, entered at unlock,", "erases everything here." };
    menu_item it[2];
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "SET / CHANGE", wipe_set, NULL, NULL, 0, NULL };
    it[1] = (menu_item){ "TURN OFF", wipe_off, NULL, NULL, 0, NULL };
    ui_push(menu_screen("WIPE PIN", it, 2, INFO, 2, 1));
}

/* duress PIN */
static int duress_erase;
static void du_job(void *a)
{
    uint8_t e[16];
    char decoy[VAULT_SECRET_MAX + 1];
    uint16_t idx[12];
    int l;
    (void)a;
    plat_random(e, 16);                       /* a fresh 12-word decoy */
    bip39_indices(e, 12, idx);
    decoy[0] = 0;
    for (int i = 0; i < 12; i++) { char w[9]; bip39_word(idx[i], w); strcat(decoy, w); if (i < 11) strcat(decoy, " "); }
    job_r = vault_set_duress(fl.pin, fl.dpin, decoy, duress_erase, &l);
    zero(e, 16); zero(idx, sizeof(idx)); zero(decoy, sizeof(decoy));
}
static void du_done(void *a)
{
    static const char *const L[] = { "Unlock once with the duress PIN", "and send a small amount to the",
                                     "decoy so it looks lived in.", "Your PIN opens your real wallet." };
    (void)a;
    if (job_r == V_OK) { signer_note_pins(1, -1, NULL); done_msg("DURESS PIN ON", L, 4, B_LIGHT); } else fail_msg(job_r);
}
static void du_save(void *a) { duress_erase = (int)(intptr_t)a; ui_pop(); ui_job("SAVING...", du_job, du_done, NULL); }
static const char *du_again(screen *s, const char *d2)
{
    static const char *const INFO[] = { "Erase: the real seed is gone", "for good. Only your backup", "brings it back." };
    menu_item it[2];
    (void)s;
    if (strcmp(d2, fl.dpin)) return "PINs don't match";
    ui_pop(); ui_pop();
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "OPEN DECOY ONLY", du_save, (void *)(intptr_t)0, NULL, 0, NULL };
    it[1] = (menu_item){ "DECOY + ERASE REAL", du_save, (void *)(intptr_t)1, "", PAL_RED, NULL };
    ui_push(menu_screen("WHEN USED", it, 2, INFO, 3, 1));
    ui_top()->signer = 1;
    return NULL;
}
static const char *du_first(screen *s, const char *d1)
{
    (void)s;
    if (!strcmp(d1, fl.pin)) return "Must differ from your PIN";
    if (signer_is_bypass(d1)) return "That PIN is already in use";
    snprintf(fl.dpin, sizeof(fl.dpin), "%s", d1);
    ui_push(&pin_screen("DURESS PIN", "REPEAT IT", NULL, 0, du_again)->s);
    return NULL;
}
static void du_new(void) { ui_push(&pin_screen("DURESS PIN", "DURESS PIN", PIN_HINT, 0, du_first)->s); }
static void du_clear_job(void *a) { int l; (void)a; job_r = vault_clear_duress(fl.pin, &l); }
static void du_clear_done(void *a)
{
    static const char *const L[] = { "The decoy wallet is gone." };
    (void)a;
    if (job_r == V_OK) { signer_note_pins(0, -1, NULL); done_msg("DURESS PIN OFF", L, 1, B_LIGHT); } else fail_msg(job_r);
}
static void du_clear(void) { ui_job("SAVING...", du_clear_job, du_clear_done, NULL); }
static void duress_set(void *a) { (void)a; ui_pop(); with_pin("DURESS PIN", "Your real PIN first", du_new); }
static void duress_off(void *a) { (void)a; ui_pop(); with_pin("DURESS PIN", "Turn the duress PIN off", du_clear); }

void secure_duress_menu(void)
{
    static const char *const INFO[] = { "If someone forces you to", "unlock, enter the duress PIN:", "it opens a decoy wallet." };
    menu_item it[2];
    memset(it, 0, sizeof(it));
    it[0] = (menu_item){ "SET / CHANGE", duress_set, NULL, NULL, 0, NULL };
    it[1] = (menu_item){ "TURN OFF", duress_off, NULL, NULL, 0, NULL };
    ui_push(menu_screen("DURESS PIN", it, 2, INFO, 3, 1));
}

/* ---- BACKUP › SEEDQR BACKUP (ui/qrscreens.py SeedQRScreen): the seed as a
 * SeedQR, big, with a red guide line every 5 modules so it can be copied by
 * hand onto a SeedQR card. RESTORE › SCAN SEEDQR (or a SeedSigner) reads it.
 * On a 3DS the bottom screen shows it big as well, to scan. */
typedef struct {
    screen s;
    uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(3)];
    int words;
} seedqr_s;

extern uint8_t t_qr_last[qrcodegen_BUFFER_LEN_MAX];
extern unsigned t_qr_count;

static void seedqr_render(screen *s, int frame)
{
    seedqr_s *q = (seedqr_s *)s;
    int n = qrcodegen_getSize(q->qr), mod = (H - 18) / (n + 2), x0 = 8, y0, size, bx;
    char l0[16], l1[16];
    const char *L[10];
    (void)frame;
    if (mod > 5) mod = 5;
    y0 = 14 + ((H - 14) - (n + 2) * mod) / 2;
    size = (n + 2) * mod;
    screen_bg(s, 0);
    t_rect(x0, y0, x0 + size - 1, y0 + size - 1, PAL_WHITE);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++)
            if (qrcodegen_getModule(q->qr, x, y)) {
                int px = x0 + (x + 1) * mod, py = y0 + (y + 1) * mod;
                t_rect(px, py, px + mod - 1, py + mod - 1, PAL_INK);
            }
    for (int k = 0; k <= n; k += 5) {                /* the 5x5 guide grid */
        int gx = x0 + (k + 1) * mod;
        for (int y = y0 + mod; y <= y0 + (n + 1) * mod; y++) t_point(gx, y, PAL_RED);
        t_line_h(x0 + mod, x0 + (n + 1) * mod, gx - x0 + y0, PAL_RED);
    }
    memcpy(t_qr_last, q->qr, sizeof(q->qr));        /* the 3DS's bottom screen: big */
    t_qr_count++;
    bx = x0 + size + 6;
    t_window(bx, 18, W - 5, H - 6, "SEEDQR", B_RED);
    snprintf(l0, sizeof(l0), "%d words,", q->words);
    snprintf(l1, sizeof(l1), "%dx%d grid.", n, n);
    L[0] = l0; L[1] = l1; L[2] = ""; L[3] = "Copy it onto a"; L[4] = "SeedQR card. It";
    L[5] = "IS your seed:"; L[6] = "keep it secret."; L[7] = ""; L[8] = "Red lines = every"; L[9] = "5 squares.";
    for (int i = 0; i < 10; i++)
        t_text(bx + 10, 32 + i * 11, L[i], i > 7 ? &FONT_TINY : &FONT_BODY, i == 5 || i == 6 ? PAL_RED : PAL_LIGHT, 1,
               ALIGN_LEFT);
    t_text(bx + 10, H - 22, "A DONE", &FONT_TINY, PAL_GREY, 1, ALIGN_LEFT);
}

static void seedqr_handle(screen *s, const event *e)
{
    if (e->kind == EV_SELECT || e->kind == EV_BACK || e->kind == EV_HOME) {
        zero(((seedqr_s *)s)->qr, sizeof(((seedqr_s *)s)->qr));
        zero(t_qr_last, sizeof(t_qr_last));
        ui_pop();
    }
}

static void seedqr_destroy(screen *s)
{
    zero(s, sizeof(seedqr_s));
    free(s);
}

static void sq_show(void)
{
    char digits[97];
    int n = 0;
    zero(fl.pin, sizeof(fl.pin));
    if (!signer_seedqr_digits(digits, &n)) return;
    if (n != 12 && n != 24) {
        static char l1[40];
        static const char *L[4];
        snprintf(l1, sizeof(l1), "words; this seed has %d.", n);
        L[0] = "SeedQR is made for 12 or 24"; L[1] = l1; L[2] = "Keep your words (or a split"; L[3] = "backup) instead.";
        ui_push(message_screen("NO SEEDQR", L, 4, NULL, B_LIGHT, NULL, NULL));
        ui_top()->signer = 1;
    } else {
        seedqr_s *q = calloc(1, sizeof(*q));
        uint8_t tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(3)];
        int ver = n == 12 ? 2 : 3;
        if (q) q->words = n;
        if (!q || !qrcodegen_encodeText(digits, tmp, q->qr, qrcodegen_Ecc_LOW, ver, ver, qrcodegen_Mask_AUTO, false)) {
            free(q);
        } else {
            q->s.title = "SEEDQR";
            q->s.mode = SCR_MENU;
            q->s.signer = 1;
            q->s.render = seedqr_render;
            q->s.handle = seedqr_handle;
            q->s.destroy = seedqr_destroy;
            ui_push(&q->s);
        }
        zero(tmp, sizeof(tmp));
    }
    zero(digits, sizeof(digits));
}

void secure_seedqr(void)
{
    if (signer_policy_locked()) {
        static const char *const L[] = { "The spending policy is locked:", "showing the seed needs it", "unlocked (remove the BYPASS PIN)", "first." };
        ui_push(message_screen("POLICY LOCKED", L, 4, NULL, B_RED, NULL, NULL));
        ui_top()->signer = 1;
        return;
    }
    with_pin("SEEDQR", "To show your seed as a QR", sq_show);
}

/* show seed words, after the PIN */
static void sw_show(void)
{
    char words[24][9];
    int n = 0;
    zero(fl.pin, sizeof(fl.pin));
    if (signer_words(words, &n)) show_words("YOUR WORDS", words, n, NULL);
    zero(words, sizeof(words));
}
void secure_show_words(void)
{
    if (signer_policy_locked()) {
        static const char *const L[] = { "The spending policy is locked:", "showing the seed needs it", "unlocked (remove the BYPASS PIN)", "first." };
        ui_push(message_screen("POLICY LOCKED", L, 4, NULL, B_RED, NULL, NULL));
        ui_top()->signer = 1;
        return;
    }
    with_pin("SEED WORDS", "Your PIN to show the words", sw_show);
}

/* wipe the device */
static void wd_go(void)
{
    zero(fl.pin, sizeof(fl.pin));
    signer_wipe_device();
    ui_home_clear();
    ui_push(title_screen());
}
static void wd_really(void *a) { (void)a; with_pin("WIPE", "This erases the seed", wd_go); }
void secure_wipe_device(void)
{
    static const char *const L[] = { "Erases the seed from this " DEVICE_NAME ".", "Only your written words can bring", "the coins back." };
    ui_push(confirm_screen_ex("WIPE DEVICE?", L, 3, wd_really, NULL, NULL, 1, "YES", "NO"));
}

/* ================================================================ phase 6: guards */

/* your PIN, and first the bypass PIN if the policy is locked
 * (ui/secure_flows.py _policy_pins) */
static void (*guard_next)(void);
static const char *guard_title, *guard_note;

static const char *bypass_got(screen *s, const char *bp)
{
    int left = 0, r;
    pin_working(s, "CHECKING...");
    r = signer_check_bypass(bp, &left);
    if (r == V_WIPED) { after_unlock_fail(V_WIPED, s, 0); return NULL; }
    if (r != V_OK) { pin_wrong(s, left); return NULL; }
    ((pin_s *)s)->working = NULL;
    ui_pop();
    with_pin(guard_title, guard_note, guard_next);
    return NULL;
}

void secure_guarded(const char *title, const char *note, void (*next)(void))
{
    guard_next = next;
    guard_title = title;
    guard_note = note;
    if (signer_policy_locked())
        ui_push(&pin_screen(title, "BYPASS PIN", note, 1, bypass_got)->s);
    else
        with_pin(title, note, next);
}

/* the result of a signer change: back to the menu, or why not */
void secure_result(const char *why, const char *title, const char *const *ok_lines, int n)
{
    zero(fl.pin, sizeof(fl.pin));
    zero(fl.dpin, sizeof(fl.dpin));
    if (why) {
        static char line[160];
        static const char *L[1];
        snprintf(line, sizeof(line), "%s", why);
        if (line[0] >= 'a' && line[0] <= 'z') line[0] -= 32;
        L[0] = line;
        ui_push(message_screen("OOPS", L, 1, NULL, B_RED, NULL, NULL));
    } else if (n) {
        ui_push(message_screen(title, ok_lines, n, NULL, B_GOLD, NULL, NULL));
    } else {
        /* back in the menu: show the new values */
        if (ui_top() && ui_top()->on_show) ui_top()->on_show(ui_top());
        return;
    }
    ui_top()->signer = 1;
}

/* BYPASS PIN: set (twice) or remove */
static const char *bp_again(screen *s, const char *b2)
{
    static const char *const L[] = { "Changing the policy now needs", "the bypass PIN, then yours.",
                                     "Seed words can't be shown", "until you remove it.",
                                     "Keep it apart from your PIN." };
    const char *why;
    (void)s;
    if (strcmp(b2, fl.dpin)) return "PINs don't match";
    ui_pop(); ui_pop();
    why = signer_set_bypass(fl.pin, fl.dpin);
    secure_result(why, "POLICY LOCKED", L, 5);
    return NULL;
}

static const char *bp_first(screen *s, const char *b1)
{
    (void)s;
    if (!strcmp(b1, fl.pin)) return "Must differ from your PIN";
    snprintf(fl.dpin, sizeof(fl.dpin), "%s", b1);
    ui_push(&pin_screen("BYPASS PIN", "REPEAT IT", NULL, 0, bp_again)->s);
    return NULL;
}

static void bp_new(void)
{
    /* with_pin cleared the one-shot bypass check: ask again at the end */
    ui_push(&pin_screen("BYPASS PIN", "NEW BYPASS PIN", PIN_HINT, 0, bp_first)->s);
}


void secure_bypass_set(void)
{
    secure_guarded("BYPASS PIN", "Your PIN to finish", bp_new);
}

static void bp_clear_go(void)
{
    static const char *const L[] = { "No bypass PIN now: your PIN", "alone changes the policy." };
    secure_result(signer_clear_bypass(), "POLICY UNLOCKED", L, 2);
}

void secure_bypass_clear(void) { secure_guarded("BYPASS PIN", "Remove the bypass PIN", bp_clear_go); }

/* GAME PIN */
static int game_mode_sel;
static void gp_job(void *a) { int l; (void)a; job_r = vault_set_game_pin(fl.pin, fl.dpin, game_mode_sel ? "game+wipe" : "game", &l); }
static void gp_done(void *a)
{
    static const char *const G[] = { "Entering it at unlock opens", "the game. The wallet stays", "locked and untouched.", "",
                                     "In the game, hold " BTN_PLUS " to get", "back to the lock screen." };
    static const char *const GW[] = { "Entering it at unlock ERASES", "everything here, then opens", "the game. Afterwards it",
                                      "starts like new. Only your", "seed words bring it back." };
    (void)a;
    if (job_r == V_OK) {
        signer_note_pins(-1, -1, game_mode_sel ? "game+wipe" : "game");
        done_msg("GAME PIN ON", game_mode_sel ? GW : G, game_mode_sel ? 5 : 6, game_mode_sel ? B_RED : B_GOLD);
    }
    else fail_msg(job_r);
}
static const char *gp_again(screen *s, const char *g2)
{
    (void)s;
    if (strcmp(g2, fl.dpin)) return "PINs don't match";
    ui_pop(); ui_pop();
    ui_job("SAVING...", gp_job, gp_done, NULL);
    return NULL;
}
static const char *gp_first(screen *s, const char *g1)
{
    (void)s;
    if (!strcmp(g1, fl.pin)) return "Must differ from your PIN";
    if (signer_is_bypass(g1)) return "That PIN is already in use";
    snprintf(fl.dpin, sizeof(fl.dpin), "%s", g1);
    ui_push(&pin_screen("GAME PIN", "REPEAT IT", NULL, 0, gp_again)->s);
    return NULL;
}
static void gp_new(void) { ui_push(&pin_screen("GAME PIN", "NEW GAME PIN", PIN_HINT, 0, gp_first)->s); }
static void gp_clear_job(void *a) { int l; (void)a; job_r = vault_clear_game_pin(fl.pin, &l); }
static void gp_clear_done(void *a)
{
    static const char *const L[] = { "No game PIN now." };
    (void)a;
    if (job_r == V_OK) { signer_note_pins(-1, -1, ""); done_msg("GAME PIN OFF", L, 1, B_LIGHT); } else fail_msg(job_r);
}
static void gp_clear(void) { ui_job("SAVING...", gp_clear_job, gp_clear_done, NULL); }

void secure_game_pin(int mode)
{
    if (mode < 0) { with_pin("GAME PIN", "Turn the game PIN off", gp_clear); return; }
    game_mode_sel = mode;
    with_pin("GAME PIN", mode ? "Your PIN first (game + wipe)" : "Your PIN first (game only)", gp_new);
}

/* LOGIN COUNTDOWN */
static int cd_seconds;
static void cd_set(void)
{
    static char l0[48];
    static const char *L[5];
    int n = 1;
    if (!signer_set_countdown(cd_seconds)) { secure_result("couldn't save it", NULL, NULL, 0); return; }
    if (cd_seconds) snprintf(l0, sizeof(l0), "Login countdown: %d MIN.", cd_seconds / 60);
    else snprintf(l0, sizeof(l0), "Login countdown: OFF.");
    L[0] = l0;
    if (cd_seconds) { L[1] = "After each correct PIN the"; L[2] = "wallet waits this long before"; L[3] = "it opens. Someone forcing you"; L[4] = "to unlock has to wait too."; n = 5; }
    secure_result(NULL, "LOGIN COUNTDOWN", L, n);
}

void secure_set_countdown(int seconds)
{
    static char note[40];
    cd_seconds = seconds;
    if (seconds) snprintf(note, sizeof(note), "Wait %d min after each PIN", seconds / 60);
    else snprintf(note, sizeof(note), "Login countdown: off");
    with_pin("LOGIN COUNTDOWN", note, cd_set);
}
