/* Insert Coin - Switch Edition: reusable screens (ui/widgets.py): menus,
 * messages, yes/no and text entry. Layouts and texts follow the Cardputer
 * app exactly; only the key names in hints are the Switch's. */
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "widgets.h"
#include "kbd.h"

/* ---------------------------------------------------------------- wrapping */

/* wrap_px: words wrapped by pixel width; a word longer than a line is cut */
int wrap_px(const char *text, int max_px, const ic_font *f, char lines[][WRAP_COLS], int maxlines)
{
    int n = 0;
    char cur[WRAP_COLS] = "", word[WRAP_COLS];
    const char *p = text;
    while (*p && n < maxlines) {
        int wl = 0;
        while (*p == ' ') p++;
        if (!*p) break;
        while (*p && *p != ' ' && wl < WRAP_COLS - 1) word[wl++] = *p++;
        word[wl] = 0;
        while (t_width(f, word) > max_px && n < maxlines) {     /* cut a long word */
            int k = (int)strlen(word);
            char head[WRAP_COLS];
            if (cur[0]) { strcpy(lines[n++], cur); cur[0] = 0; }
            while (k > 1) { memcpy(head, word, (size_t)k); head[k] = 0; if (t_width(f, head) <= max_px) break; k--; }
            memcpy(lines[n], word, (size_t)k); lines[n][k] = 0; n++;
            memmove(word, word + k, strlen(word + k) + 1);
        }
        if (n >= maxlines) break;
        {
            char trial[WRAP_COLS * 2];
            if (cur[0]) { strcpy(trial, cur); strcat(trial, " "); strcat(trial, word); }
            else strcpy(trial, word);
            if (cur[0] && t_width(f, trial) > max_px) { strcpy(lines[n++], cur); strcpy(cur, word); }
            else snprintf(cur, WRAP_COLS, "%s", trial);
        }
    }
    if (cur[0] && n < maxlines) strcpy(lines[n++], cur);
    return n;
}

/* ---------------------------------------------------------------- text buffer */

void tb_init(textbuf *b, const char *init, int max_len)
{
    memset(b, 0, sizeof(*b));
    b->max = max_len < TB_MAX ? max_len : TB_MAX;
    if (init) { strncpy(b->text, init, (size_t)b->max); b->len = b->pos = (int)strlen(b->text); }
}

void tb_apply(textbuf *b, const event *e)
{
    if (e->kind == EV_CHAR && b->len < b->max) {
        memmove(b->text + b->pos + 1, b->text + b->pos, (size_t)(b->len - b->pos + 1));
        b->text[b->pos++] = (char)e->value;
        b->len++;
    } else if (e->kind == EV_BACKSPACE && b->pos > 0) {
        memmove(b->text + b->pos - 1, b->text + b->pos, (size_t)(b->len - b->pos + 1));
        b->pos--;
        b->len--;
        b->text[b->len] = 0;
    } else if (e->kind == EV_CURSOR) {
        if (e->value == CUR_LEFT && b->pos > 0) b->pos--;
        if (e->value == CUR_RIGHT && b->pos < b->len) b->pos++;
        if (e->value == CUR_START) b->pos = 0;
        if (e->value == CUR_END) b->pos = b->len;
    } else if (e->kind == EV_CLEAR) {
        tb_wipe(b);
    }
}

void tb_wipe(textbuf *b)
{
    volatile char *p = b->text;
    for (int i = 0; i < TB_MAX + 1; i++) p[i] = 0;
    b->len = b->pos = 0;
}

/* ---------------------------------------------------------------- base */

void screen_bg(screen *s, int hills)
{
    t_canvas();
    t_sky(hills ? &SKY_12 : &SKY_12_FLAT, 12);
    ui_status_bar(s);
}

static void base_handle(screen *s, const event *e)
{
    (void)s;
    if (e->kind == EV_BACK) ui_pop();
    else if (e->kind == EV_HOME) ui_home();
}

/* ---------------------------------------------------------------- menu */

typedef struct {
    screen s;
    menu_item items[MENU_MAX];
    int n, sel, back, ninfo;
    char info[8][WRAP_COLS];
    int top;                    /* list box top, for taps */
} menu_s;

#define LIST_ROW_H 14

static int menu_first_visible(menu_s *m, int *top_pad, int *visible)
{
    int first;
    *top_pad = m->s.title ? 12 : 8;
    *visible = (H - 6 - m->top - *top_pad - 6) / LIST_ROW_H;
    if (*visible < 1) *visible = 1;
    first = m->sel - *visible + 1 > 0 ? m->sel - *visible + 1 : 0;
    if (first > (m->n - *visible > 0 ? m->n - *visible : 0)) first = m->n - *visible > 0 ? m->n - *visible : 0;
    if (first > m->sel) first = m->sel;
    return first;
}

static void menu_render(screen *s, int frame)
{
    menu_s *m = (menu_s *)s;
    t_row rows[MENU_MAX];
    char adj[MENU_MAX][48];
    screen_bg(s, 1);
    for (int i = 0; i < m->ninfo; i++) t_text(10, 18 + i * 11, m->info[i], &FONT_BODY, PAL_LIGHT, 1, ALIGN_LEFT);
    m->top = m->ninfo ? 22 + m->ninfo * 11 : 22;
    for (int i = 0; i < m->n; i++) {
        rows[i].left = m->items[i].label;
        rows[i].right = m->items[i].right;
        rows[i].color = m->items[i].right_color;
        if (i == m->sel && m->items[i].adjust) {         /* LEFT/RIGHT change this one */
            snprintf(adj[i], sizeof(adj[i]), "< %s >", m->items[i].right ? m->items[i].right : "");
            rows[i].right = adj[i];
        }
    }
    t_list_view(6, m->top, W - 7, H - 6, rows, m->n, m->sel, frame, s->title, LIST_ROW_H, NULL);
}

static void menu_handle(screen *s, const event *e)
{
    menu_s *m = (menu_s *)s;
    menu_item *it = m->n ? &m->items[m->sel] : NULL;
    if (e->kind == EV_NAV && it && it->adjust && (e->value == NAV_LEFT || e->value == NAV_RIGHT)) {
        it->adjust(it->arg, e->value == NAV_RIGHT ? 1 : -1, it);
    } else if (e->kind == EV_SELECT && it && it->adjust && !it->action) {
        it->adjust(it->arg, 1, it);
    } else if (e->kind == EV_NAV && m->n) {
        if (e->value == NAV_UP) m->sel = (m->sel + m->n - 1) % m->n;
        else if (e->value == NAV_DOWN) m->sel = (m->sel + 1) % m->n;
        else if (e->value == NAV_PGUP) m->sel = m->sel > 6 ? m->sel - 6 : 0;
        else if (e->value == NAV_PGDN) m->sel = m->sel + 6 < m->n ? m->sel + 6 : m->n - 1;
    } else if (e->kind == EV_SELECT && it) {
        if (it->action) it->action(it->arg);
    } else if (e->kind == EV_TAP && m->n) {
        /* a tap on a row: select it; a tap on the selected row: OK */
        int top_pad, visible, first = menu_first_visible(m, &top_pad, &visible);
        for (int i = first; i < m->n && i < first + visible; i++) {
            int y = m->top + top_pad + (i - first) * LIST_ROW_H;
            if (e->x >= 10 && e->x <= W - 15 && e->y >= y - 3 && e->y <= y + 10) {
                if (i == m->sel) {
                    event ok = { EV_SELECT, 0, 0, 0 };
                    menu_handle(s, &ok);
                } else {
                    m->sel = i;
                }
                return;
            }
        }
    } else if (e->kind == EV_BACK && !m->back) {
        return;
    } else {
        base_handle(s, e);
    }
}

screen *menu_screen(const char *title, const menu_item *items, int n,
                    const char *const *info, int ninfo, int back)
{
    menu_s *m = calloc(1, sizeof(*m));
    m->s.title = title;
    m->s.mode = SCR_MENU;
    m->s.render = menu_render;
    m->s.handle = menu_handle;
    m->n = n > MENU_MAX ? MENU_MAX : n;
    if (m->n) memcpy(m->items, items, sizeof(menu_item) * (size_t)m->n);
    m->back = back;
    for (int i = 0; i < ninfo && m->ninfo < 8; i++) {
        char l[8][WRAP_COLS];
        int k = wrap_px(info[i], W - 18, &FONT_BODY, l, 8);
        if (!k) { m->info[m->ninfo++][0] = 0; continue; }
        for (int j = 0; j < k && m->ninfo < 8; j++) strcpy(m->info[m->ninfo++], l[j]);
    }
    return &m->s;
}

void menu_set_items(screen *s, const menu_item *items, int n)
{
    menu_s *m = (menu_s *)s;
    m->n = n > MENU_MAX ? MENU_MAX : n;
    if (m->n) memcpy(m->items, items, sizeof(menu_item) * (size_t)m->n);
    if (m->sel >= m->n) m->sel = m->n ? m->n - 1 : 0;
}

int menu_selected(screen *s) { return ((menu_s *)s)->sel; }
void menu_select(screen *s, int i) { menu_s *m = (menu_s *)s; if (i >= 0 && i < m->n) m->sel = i; }

void menu_set_info(screen *s, const char *const *info, int ninfo)
{
    menu_s *m = (menu_s *)s;
    m->ninfo = 0;
    for (int i = 0; i < ninfo && m->ninfo < 8; i++) {
        char l[8][WRAP_COLS];
        int k = wrap_px(info[i], W - 18, &FONT_BODY, l, 8);
        if (!k) { m->info[m->ninfo++][0] = 0; continue; }
        for (int j = 0; j < k && m->ninfo < 8; j++) strcpy(m->info[m->ninfo++], l[j]);
    }
}

/* ---------------------------------------------------------------- message */

typedef struct {
    screen s;
    char lines[24][WRAP_COLS];
    int n, page, pages, border;
    int starts[12];
    const char *big;
    action_fn then;
    void *arg;
    uint64_t born;
} msg_s;

#define MSG_X0 16
#define MSG_Y0 36
#define MSG_LINE 12

static void msg_render(screen *s, int frame)
{
    msg_s *m = (msg_s *)s;
    int y = MSG_Y0, end;
    screen_bg(s, 1);
    t_window(6, 22, W - 7, H - 8, s->title, m->border);
    if (m->big) { t_text(W / 2, y, m->big, &FONT_BIG, PAL_GOLD, 1, ALIGN_CENTER); y += 26; }
    end = m->page + 1 < m->pages ? m->starts[m->page + 1] : m->n;
    for (int i = m->starts[m->page]; i < end; i++) {
        t_text(MSG_X0, y, m->lines[i], &FONT_BODY, PAL_LIGHT, 1, ALIGN_LEFT);
        y += MSG_LINE;
    }
    if (m->pages > 1) {
        char h[32];
        snprintf(h, sizeof(h), "< > PAGE %d/%d", m->page + 1, m->pages);
        t_text(MSG_X0, H - 22, h, &FONT_TINY, PAL_GOLD, 1, ALIGN_LEFT);
    }
    if (frame % 2 == 0)
        t_text(W - 18, H - 22, m->page == m->pages - 1 ? "A OK" : "A NEXT", &FONT_TINY, PAL_GOLD, 1, ALIGN_RIGHT);
#ifdef IC_3DS
    /* SENT!: a burst of coins flying out of the 3D screen (flat with the
     * slider down) for a second and a half */
    if (s->title && !strcmp(s->title, "SENT!")) {
        uint64_t t = ui_ms() - m->born;
        if (t < 1500) {
            static const signed char DIR[12][2] = { { 10, 0 }, { 9, 5 }, { 5, 9 }, { 0, 10 }, { -5, 9 }, { -9, 5 },
                                                    { -10, 0 }, { -9, -5 }, { -5, -9 }, { 0, -10 }, { 5, -9 }, { 9, -5 } };
            int r = (int)(t * 14 / 100);                 /* 0..210 px out */
            for (int i = 0; i < 12; i++) {
                int x = W / 2 + DIR[i][0] * r / 10 - SPR_COIN.w / 2, y = 70 + DIR[i][1] * r / 16 - SPR_COIN.h / 2;
                t_depth(1 + (int)(t * 5 / 1500));        /* nearer and nearer */
                t_image(&SPR_COIN, x, y, 1);
            }
            t_depth(0);
        }
    }
#endif
}

static void msg_handle(screen *s, const event *e)
{
    msg_s *m = (msg_s *)s;
    if (e->kind == EV_NAV && m->pages > 1) {
        int step = e->value == NAV_LEFT || e->value == NAV_UP ? -1 : 1;
        m->page += step;
        if (m->page < 0) m->page = 0;
        if (m->page >= m->pages) m->page = m->pages - 1;
    } else if ((e->kind == EV_SELECT || e->kind == EV_TAP) && m->page < m->pages - 1) {
        m->page++;
    } else if (e->kind == EV_SELECT || e->kind == EV_TAP || e->kind == EV_BACK || e->kind == EV_HOME) {
        action_fn then = m->then;
        void *arg = m->arg;
        ui_pop();
        if (then) then(arg);
    }
}

screen *message_screen(const char *title, const char *const *lines, int n,
                       const char *big, int border, action_fn then, void *arg)
{
    msg_s *m = calloc(1, sizeof(*m));
    int rows, top;
    m->s.title = title;
    m->s.mode = SCR_MENU;
    m->s.render = msg_render;
    m->s.handle = msg_handle;
    m->big = big;
    m->border = border;
    m->then = then;
    m->arg = arg;
    m->born = ui_ms();
    for (int i = 0; i < n && m->n < 24; i++) {
        char l[8][WRAP_COLS];
        int k = wrap_px(lines[i], W - 7 - MSG_X0 - 8, &FONT_BODY, l, 8);
        if (!k) { m->lines[m->n++][0] = 0; continue; }
        for (int j = 0; j < k && m->n < 24; j++) strcpy(m->lines[m->n++], l[j]);
    }
    top = MSG_Y0 + (big ? 26 : 0);
    rows = (H - 26 - top) / MSG_LINE;
    if (rows < 1) rows = 1;
    /* pages; a break goes at a blank line in the bottom half when there is one */
    for (int i = 0; i < m->n && m->pages < 12; ) {
        int cut = m->n - i <= rows ? m->n - i : rows;
        if (m->n - i > rows)
            for (int k = rows; k > rows / 2; k--) if (!m->lines[i + k][0]) { cut = k; break; }
        m->starts[m->pages++] = i;
        i += cut;
        while (i < m->n && !m->lines[i][0]) i++;
    }
    if (!m->pages) m->pages = 1;
    return &m->s;
}

/* ---------------------------------------------------------------- confirm */

typedef struct {
    screen s;
    char lines[12][WRAP_COLS];
    int n, sel, danger;
    const char *labels[2];
    action_fn yes, no;
    void *arg;
} conf_s;

static void conf_render(screen *s, int frame)
{
    conf_s *c = (conf_s *)s;
    int y = 36, lw, bw;
    screen_bg(s, 1);
    t_window(6, 22, W - 7, 118, s->title, c->danger ? B_RED : B_GOLD);
    for (int i = 0; i < c->n && i < 6; i++) { t_text(16, y, c->lines[i], &FONT_BODY, PAL_LIGHT, 1, ALIGN_LEFT); y += 12; }
    lw = (int)strlen(c->labels[0]) > (int)strlen(c->labels[1]) ? (int)strlen(c->labels[0]) : (int)strlen(c->labels[1]);
    bw = 2 * (lw * 8 + 28) + 16;
    if (bw < 113) bw = 113;
    t_menu(W - 7 - bw, 124, W - 7, H - 4, c->labels, 2, c->sel, 2, NULL, frame, B_LIGHT, 14);
}

static void conf_handle(screen *s, const event *e)
{
    conf_s *c = (conf_s *)s;
    if (e->kind == EV_NAV && (e->value == NAV_LEFT || e->value == NAV_RIGHT)) c->sel ^= 1;
    else if (e->kind == EV_TAP && e->y >= 124) {
        int lw = (int)strlen(c->labels[0]) > (int)strlen(c->labels[1]) ? (int)strlen(c->labels[0]) : (int)strlen(c->labels[1]);
        int bw = 2 * (lw * 8 + 28) + 16, x0;
        if (bw < 113) bw = 113;
        x0 = W - 7 - bw;
        if (e->x >= x0) {
            int which = e->x < x0 + 8 + (bw - 16) / 2 ? 0 : 1;
            if (which == c->sel) { event ok = { EV_SELECT, 0, 0, 0 }; conf_handle(s, &ok); }
            else c->sel = which;
        }
    } else if (e->kind == EV_SELECT) {
        action_fn f = c->sel == 0 ? c->yes : c->no;
        void *arg = c->arg;
        ui_pop();
        if (f) f(arg);
    } else base_handle(s, e);
}

screen *confirm_screen_ex(const char *title, const char *const *lines, int n,
                          action_fn on_yes, action_fn on_no, void *arg,
                          int danger, const char *yes, const char *no)
{
    conf_s *c = calloc(1, sizeof(*c));
    c->s.title = title;
    c->s.mode = SCR_MENU;
    c->s.render = conf_render;
    c->s.handle = conf_handle;
    c->sel = 1;
    c->danger = danger;
    c->labels[0] = yes;
    c->labels[1] = no;
    c->yes = on_yes;
    c->no = on_no;
    c->arg = arg;
    for (int i = 0; i < n && c->n < 12; i++) {
        char l[8][WRAP_COLS];
        int k = wrap_px(lines[i], W - 7 - 16 - 8, &FONT_BODY, l, 8);
        if (!k) { c->lines[c->n++][0] = 0; continue; }
        for (int j = 0; j < k && c->n < 12; j++) strcpy(c->lines[c->n++], l[j]);
    }
    return &c->s;
}

screen *confirm_screen(const char *title, const char *const *lines, int n,
                       action_fn on_yes, action_fn on_no, void *arg)
{
    return confirm_screen_ex(title, lines, n, on_yes, on_no, arg, 0, "YES", "NO");
}

/* ---------------------------------------------------------------- text input */

typedef struct {
    screen s;
    const char *prompt;
    textbuf buf;
    text_submit_fn submit;
    void *arg;
    char error[64];
    text_opts o;
    const char *tab_label;
    void (*tab_fn)(screen *s);
} text_s;

void text_set_tab(screen *s, const char *label, void (*fn)(screen *s))
{
    ((text_s *)s)->tab_label = label;
    ((text_s *)s)->tab_fn = fn;
}

void text_set_empty_ok(screen *s, int ok) { ((text_s *)s)->o.empty_ok = ok; }
void text_set_error(screen *s, const char *msg) { snprintf(((text_s *)s)->error, sizeof(((text_s *)s)->error), "%s", msg); }

static void text_render(screen *s, int frame)
{
    text_s *t = (text_s *)s;
    t_canvas();
    t_sky(&SKY_12_FLAT, 12);
    ui_status_bar(s);
    t_window(6, 22, W - 7, 122, s->title, B_LIGHT);
    t_text(18, 36, s->text_prompt, &FONT_BODY, PAL_LIGHT, 1, ALIGN_LEFT);
    t_text_field(16, 50, W - 17, 68, t->buf.text, t->buf.pos, frame, s->text_masked, 1);
    if (kbd_top() < H) {
        /* the keyboard is up: info or error in the one line above it */
        if (t->error[0]) t_text(18, 74, t->error, &FONT_TINY, PAL_RED, 1, ALIGN_LEFT);
        else if (t->o.info) {
            char line[80];
            t->o.info(t->buf.text, line, sizeof(line));
            t_text(18, 73, line, &FONT_BODY, PAL_GOLD, 1, ALIGN_LEFT);
        }
        return;
    }
    if (t->o.info) {
        char line[80], parts[2][WRAP_COLS];
        int n;
        t->o.info(t->buf.text, line, sizeof(line));
        n = wrap_px(line, 36 * 8, &FONT_BODY, parts, 2);
        for (int i = 0; i < n; i++) t_text(18, 78 + i * 12, parts[i], &FONT_BODY, PAL_GOLD, 1, ALIGN_LEFT);
    }
    if (t->error[0]) t_text(18, 106, t->error, &FONT_TINY, PAL_RED, 1, ALIGN_LEFT);
    {
        int x = 10;
        x = t_text(x, 132, BTN_PLUS, &FONT_TINY, PAL_GOLD, 1, ALIGN_LEFT) + 4;
        x = t_text(x, 132, "DONE", &FONT_TINY, PAL_GREY, 1, ALIGN_LEFT) + 14;
        x = t_text(x, 132, "B", &FONT_TINY, PAL_GOLD, 1, ALIGN_LEFT) + 4;
        x = t_text(x, 132, "ERASE / BACK", &FONT_TINY, PAL_GREY, 1, ALIGN_LEFT) + 14;
        if (t->tab_label) {
            x = t_text(x, 132, BTN_ZR, &FONT_TINY, PAL_GOLD, 1, ALIGN_LEFT) + 4;
            t_text(x, 132, t->tab_label, &FONT_TINY, PAL_GREY, 1, ALIGN_LEFT);
        }
    }
}

static void text_handle(screen *s, const event *e)
{
    text_s *t = (text_s *)s;
    if (e->kind == EV_CHAR && t->o.allowed && !strchr(t->o.allowed, e->value)) {
        return;
    } else if (e->kind == EV_CHAR || e->kind == EV_CURSOR || e->kind == EV_CLEAR) {
        t->error[0] = 0;
        tb_apply(&t->buf, e);
    } else if (e->kind == EV_BACKSPACE) {
        if (!t->buf.len) { ui_pop(); return; }        /* B on an empty field: back */
        t->error[0] = 0;
        tb_apply(&t->buf, e);
    } else if (e->kind == EV_SUBMIT) {
        /* the callback gets a copy: it may close this screen (which wipes the
         * buffer) and still need the text */
        char text[TB_MAX + 1];
        const char *err;
        unsigned g = ui_gen();
        if (!t->buf.len && !t->o.empty_ok) return;
        memcpy(text, t->buf.text, sizeof(text));
        err = t->submit(t->arg, text);
        { volatile char *v = text; for (size_t i = 0; i < sizeof(text); i++) v[i] = 0; }
        if (err && ui_gen() == g) snprintf(t->error, sizeof(t->error), "%s", err);
    } else if (e->kind == EV_TAB && t->tab_fn) {
        t->error[0] = 0;
        t->tab_fn(s);
    } else if (e->kind == EV_CANCEL) {
        ui_pop();
    }
}

static void text_destroy(screen *s)
{
    text_s *t = (text_s *)s;
    tb_wipe(&t->buf);
    free(t);
}

screen *text_screen(const char *title, const char *prompt, int kind, int masked, int max_len,
                    const char *initial, text_submit_fn submit, void *arg)
{
    return text_screen_ex(title, prompt, kind, masked, max_len, initial, submit, arg, NULL);
}

screen *text_screen_ex(const char *title, const char *prompt, int kind, int masked, int max_len,
                       const char *initial, text_submit_fn submit, void *arg, const text_opts *o)
{
    text_s *t = calloc(1, sizeof(*t));
    if (o) t->o = *o;
    t->s.title = title;
    t->s.mode = SCR_TEXT;
    t->s.render = text_render;
    t->s.handle = text_handle;
    t->s.destroy = text_destroy;
    t->s.text_kind = kind;
    t->s.text_masked = masked;
    t->s.text_prompt = prompt;
    t->s.text_max = max_len;
    t->prompt = prompt;
    t->submit = submit;
    t->arg = arg;
    tb_init(&t->buf, initial, max_len);
    return &t->s;
}

/* ---------------------------------------------------------------- busy */

typedef struct { screen s; const char *label; } busy_s;

static void busy_render(screen *s, int frame)
{
    busy_s *b = (busy_s *)s;
    int x0 = 60, x1 = W - 61, pos = (int)(ui_ms() * 120 / 1000 % (uint64_t)(x1 - x0 + 40)) - 40, a, bb;
    (void)frame;
    screen_bg(s, 1);
    t_window(40, 50, W - 41, 120, NULL, B_LIGHT);
    t_text(W / 2, 66, b->label, &FONT_BODY, PAL_WHITE, 1, ALIGN_CENTER);
    t_rect(x0, 88, x1, 98, PAL_INK);
    t_rect(x0 + 1, 89, x1 - 1, 97, PAL_BAR_BG);
    a = x0 + pos > x0 + 1 ? x0 + pos : x0 + 1;
    bb = x0 + pos + 40 < x1 - 1 ? x0 + pos + 40 : x1 - 1;
    if (bb > a) t_rect(a, 89, bb, 97, PAL_GOLD);
}

static void busy_handle(screen *s, const event *e) { (void)s; (void)e; }

void ui_job(const char *label, job_fn work, job_fn done, void *arg)
{
    busy_s *b = calloc(1, sizeof(*b));
    b->s.title = label;
    b->s.mode = SCR_MENU;
    b->s.render = busy_render;
    b->s.handle = busy_handle;
    b->s.signer = ui_top() ? ui_top()->signer : 0;
    b->label = label;
    ui_push(&b->s);
    ui_draw_now();
    if (work) work(arg);
    if (ui_top() == &b->s) ui_pop();
    if (done) done(arg);
}

/* ---------------------------------------------------------------- QR */

typedef struct {
    screen s;
    qr_view v[4];
    char data[4][400];
    int n, view;
} qr_s;

static void qr_render(screen *s, int frame)
{
    qr_s *q = (qr_s *)s;
    const qr_view *v = &q->v[q->view];
    int m = t_qr_modules(q->data[q->view]), mod, size, top, x0, x, y = 32;
    char hint[48];
    (void)frame;
    t_canvas();
    t_sky(&SKY_12_FLAT, 12);
    ui_status_bar(s);
    mod = m ? 150 / (m + 4) : 1;
    mod = mod < 1 ? 1 : (mod > 4 ? 4 : mod);
    size = (m + 4) * mod;
    top = 14 + ((H - 14 - size) / 2 > 0 ? (H - 14 - size) / 2 : 0);
    t_qr(q->data[q->view], 6, top, mod, 2);
    x0 = size + 12;
    t_window(x0, 18, W - 5, H - 6, v->title, B_LIGHT);
    x = x0 + 10;
    {
        /* ui/widgets.py paginate: a paragraph with a line too wide is
         * reflowed as one text, so it leaves no one-word orphans */
        int maxw = W - 5 - x - 6, wide = 0;
        char all[400] = "", parts[10][WRAP_COLS];
        for (int i = 0; i < v->nlines; i++) if (t_width(&FONT_BODY, v->lines[i]) > maxw) wide = 1;
        if (wide) {
            int k;
            for (int i = 0; i < v->nlines; i++) { if (i) strcat(all, " "); strncat(all, v->lines[i], sizeof(all) - strlen(all) - 2); }
            k = wrap_px(all, maxw, &FONT_BODY, parts, 10);
            for (int j = 0; j < k && y <= 129; j++, y += 11) t_text(x, y, parts[j], &FONT_BODY, PAL_LIGHT, 1, ALIGN_LEFT);
        } else {
            for (int i = 0; i < v->nlines && y <= 129; i++, y += 11) t_text(x, y, v->lines[i], &FONT_BODY, PAL_LIGHT, 1, ALIGN_LEFT);
        }
    }
    if (q->n > 1) snprintf(hint, sizeof(hint), "A DONE  < > %s", q->v[(q->view + 1) % q->n].tab);
    else snprintf(hint, sizeof(hint), "A DONE");
    t_text(x, 146, hint, &FONT_TINY, PAL_GREY, 1, ALIGN_LEFT);
}

static void qr_handle(screen *s, const event *e)
{
    qr_s *q = (qr_s *)s;
    if ((e->kind == EV_NAV && (e->value == NAV_LEFT || e->value == NAV_RIGHT)) ||
        (e->kind == EV_NAV && e->value == NAV_PGDN) || (e->kind == EV_TAP && e->x > W / 3)) {
        if (q->n > 1) q->view = (q->view + 1) % q->n;
    } else if (e->kind == EV_SELECT || e->kind == EV_BACK || e->kind == EV_HOME) {
        ui_pop();
    }
}

screen *qr_screen(const qr_view *views, int n)
{
    qr_s *q = calloc(1, sizeof(*q));
    q->s.title = views[0].title;
    q->s.mode = SCR_MENU;
    q->s.render = qr_render;
    q->s.handle = qr_handle;
    q->n = n > 4 ? 4 : n;
    for (int i = 0; i < q->n; i++) {
        q->v[i] = views[i];
        snprintf(q->data[i], sizeof(q->data[i]), "%s", views[i].data);
        q->v[i].data = q->data[i];
    }
    return &q->s;
}

/* ---------------------------------------------------------------- BBQr */

int bbqr_encode(const uint8_t *d, size_t len, char ftype, char ***out)
{
    return bbqr_encode_max(d, len, ftype, 140, out);
}

int bbqr_encode_max(const uint8_t *d, size_t len, char ftype, int max_chars, char ***out)
{
    static const char B32[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567", B36[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    size_t chars = (len * 8 + 4) / 5, step = (size_t)(max_chars - max_chars % 8), k = 0;
    int n = (int)((chars + step - 1) / step);
    char *b32, **f;
    uint32_t acc = 0;
    int bits = 0;
    if (n == 0) n = 1;
    if (n > 1295) return 0;
    b32 = malloc(chars + 1);
    f = calloc((size_t)n, sizeof(char *));
    if (!b32 || !f) { free(b32); free(f); return 0; }
    for (size_t i = 0; i < len; i++) {
        acc = acc << 8 | d[i];
        bits += 8;
        while (bits >= 5) { bits -= 5; b32[k++] = B32[acc >> bits & 31]; }
    }
    if (bits) b32[k++] = B32[acc << (5 - bits) & 31];
    b32[k] = 0;
    for (int i = 0; i < n; i++) {
        size_t at = (size_t)i * step, m = k - at < step ? k - at : step;
        f[i] = malloc(8 + m + 1);
        if (!f[i]) { bbqr_free(f, i); free(b32); return 0; }
        snprintf(f[i], 9, "B$2%c%c%c%c%c", ftype, B36[n / 36], B36[n % 36], B36[i / 36], B36[i % 36]);
        memcpy(f[i] + 8, b32 + at, m);
        f[i][8 + m] = 0;
    }
    free(b32);
    *out = f;
    return n;
}

void bbqr_free(char **f, int n)
{
    if (!f) return;
    for (int i = 0; i < n; i++) free(f[i]);
    free(f);
}

/* ---------------------------------------------------------------- animated QR */

typedef struct {
    screen s;
    char **frames;
    int n, paused;               /* paused: -1 playing, else the frame shown */
    char lines[10][WRAP_COLS];
    int nlines;
} aqr_s;

static int aqr_index(aqr_s *a)
{
    if (a->paused >= 0) return a->paused;
    return (int)(ui_ms() * 2 / 1000 % (uint64_t)a->n);
}

static void aqr_render(screen *s, int frame)
{
    aqr_s *a = (aqr_s *)s;
    int i = aqr_index(a), m = t_qr_modules(a->frames[i]), mod, size, top, x0, x, y = 32;
    int bottom = a->n > 1 ? 114 : 140;
    (void)frame;
    t_canvas();
    t_sky(&SKY_12_FLAT, 12);
    ui_status_bar(s);
    mod = m ? 150 / (m + 4) : 1;
    mod = mod < 1 ? 1 : (mod > 4 ? 4 : mod);
    size = (m + 4) * mod;
    top = 14 + ((H - 14 - size) / 2 > 0 ? (H - 14 - size) / 2 : 0);
    t_qr(a->frames[i], 6, top, mod, 2);
    x0 = size + 12;
    t_window(x0, 18, W - 5, H - 6, s->title, B_LIGHT);
    x = x0 + 10;
    for (int k = 0; k < a->nlines && y + 11 <= bottom; k++, y += 11)
        t_text(x, y, a->lines[k], &FONT_BODY, PAL_LIGHT, 1, ALIGN_LEFT);
    if (a->n > 1) {
        char p[40];
        snprintf(p, sizeof(p), "PART %d/%d%s", i + 1, a->n, a->paused >= 0 ? "  PAUSED" : "");
        t_text(x, 118, p, &FONT_BODY, PAL_GOLD, 1, ALIGN_LEFT);
        t_bar(x, 130, W - 16, 136, (double)(i + 1) / a->n, PAL_GOLD, PAL_GOLD_DK, 0);
        t_text(x, 146, "A DONE  < > STEP", &FONT_TINY, PAL_GREY, 1, ALIGN_LEFT);
    } else {
        t_text(x, 146, "A DONE", &FONT_TINY, PAL_GREY, 1, ALIGN_LEFT);
    }
}

static void aqr_handle(screen *s, const event *e)
{
    aqr_s *a = (aqr_s *)s;
    if (e->kind == EV_NAV && a->n > 1 && e->value <= NAV_RIGHT) {
        int step = e->value == NAV_LEFT || e->value == NAV_UP ? -1 : 1;
        a->paused = (aqr_index(a) + step + a->n) % a->n;
    } else if (e->kind == EV_SELECT || e->kind == EV_BACK || e->kind == EV_HOME) {
        ui_pop();
    }
}

static void aqr_destroy(screen *s)
{
    aqr_s *a = (aqr_s *)s;
    bbqr_free(a->frames, a->n);
    free(a);
}

screen *anim_qr_screen(const char *title, char *const *frames, int n,
                       const char *const *lines, int nlines)
{
    aqr_s *a = calloc(1, sizeof(*a));
    int size, m, mod, maxw;
    a->s.title = title;
    a->s.mode = SCR_MENU;
    a->s.render = aqr_render;
    a->s.handle = aqr_handle;
    a->s.destroy = aqr_destroy;
    a->paused = -1;
    a->frames = calloc((size_t)n, sizeof(char *));
    for (int i = 0; i < n; i++) a->frames[i] = strdup(frames[i]);
    a->n = n;
    m = t_qr_modules(frames[0]);
    mod = m ? 150 / (m + 4) : 1;
    mod = mod < 1 ? 1 : (mod > 4 ? 4 : mod);
    size = (m + 4) * mod;
    maxw = W - 5 - (size + 22) - 6;
    for (int i = 0; i < nlines && a->nlines < 10; i++) {
        char l[8][WRAP_COLS];
        int k = wrap_px(lines[i], maxw, &FONT_BODY, l, 8);
        for (int j = 0; j < k && a->nlines < 10; j++) strcpy(a->lines[a->nlines++], l[j]);
    }
    return &a->s;
}
