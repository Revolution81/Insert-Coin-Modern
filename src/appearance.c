/* Insert Coin - SETUP › APPEARANCE (ui/appearance.py): the colour of the
 * boxes, how bright the Switch's screen is, and on the 3DS how the top screen
 * shows the picture.
 *
 * (BRIGHTNESS: the Switch's brightness slider. Not on the 3DS, which keeps
 * the console's own setting.)
 *
 * The box colour is a ready-made choice (CLASSIC, EMERALD, GRAPE...) or
 * CUSTOM, mixed with red/green/blue sliders: the top of each box's
 * gradient, the darker bottom worked out from it; too bright for white text
 * and it's toned down (theme.c). Sir Signer's own screens keep the classic
 * blue (ui.c), so they stay recognisable. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "theme.h"
#include "ui.h"
#include "widgets.h"
#include "settings.h"
#include "appearance.h"

#define NPRESET 9
static const char *const PRESET_NAME[NPRESET + 1] = { "CLASSIC", "EMERALD", "GRAPE", "RUBY", "SUNSET", "TEAL",
                                                      "ROSE", "SLATE", "MIDNIGHT", "CUSTOM" };
static const int PRESET[NPRESET][3] = { { 56, 88, 208 }, { 24, 140, 88 }, { 128, 56, 200 }, { 184, 40, 64 },
                                        { 208, 104, 24 }, { 16, 128, 144 }, { 200, 64, 140 }, { 80, 92, 120 },
                                        { 40, 40, 96 } };
#define STEP 8

void appearance_apply(void)
{
    if (!settings.has_box || (settings.box[0] == 56 && settings.box[1] == 88 && settings.box[2] == 208))
        t_set_box_color(0, 0, 0, 1);
    else t_set_box_color(settings.box[0], settings.box[1], settings.box[2], 0);
}

static int color_index(void)
{
    const int *rgb = settings.has_box ? settings.box : PRESET[0];
    if (settings.box_custom_on) return NPRESET;
    for (int i = 0; i < NPRESET; i++)
        if (!memcmp(PRESET[i], rgb, sizeof(PRESET[i]))) return i;
    return NPRESET;
}

static void choose(int i)
{
    if (i == NPRESET) {
        settings.box_custom_on = 1;
        if (settings.has_custom) { settings.has_box = 1; memcpy(settings.box, settings.custom, sizeof(settings.box)); }
    } else {
        settings.box_custom_on = 0;
        settings.has_box = i != 0;
        memcpy(settings.box, PRESET[i], sizeof(settings.box));
    }
    settings_save();
    appearance_apply();
}

/* ---------------------------------------------------------------- the sliders */

typedef struct {
    screen s;
    int ch, rgb[3];
} color_s;

static void color_render(screen *s, int frame)
{
    color_s *c = (color_s *)s;
    static const char *const NAMES[3] = { "RED", "GREEN", "BLUE" };
    static const uint32_t FILLS[3] = { PAL_RED, PAL_GREEN, 0xFFF88C58u };
    char v[8], hex[12];
    t_set_box_color(c->rgb[0], c->rgb[1], c->rgb[2], 0);      /* the boxes change as you go */
    screen_bg(s, 1);
    t_window(8, 20, 311, 132, "BOX COLOR", B_LIGHT);
    for (int i = 0; i < 3; i++) {
        int y = 34 + i * 22, sel = i == c->ch, x0 = 84, x1 = 260, fx;
        if (sel) t_cursor(16, y, frame);
        t_text(28, y, NAMES[i], &FONT_BODY, sel ? PAL_WHITE : PAL_GREY, 1, ALIGN_LEFT);
        t_rect(x0, y - 1, x1, y + 8, PAL_INK);
        t_rect(x0 + 1, y, x1 - 1, y + 7, PAL_BAR_BG);
        fx = x0 + 1 + (x1 - x0 - 2) * c->rgb[i] / 255;
        if (fx > x0 + 1) {
            t_rect(x0 + 1, y, fx - 1, y + 7, FILLS[i]);
            t_line_h(x0 + 1, fx - 1, y, PAL_WHITE);
        }
        if (sel) t_rect(fx - 1, y - 3, fx + 1, y + 10, PAL_WHITE);
        snprintf(v, sizeof(v), "%d", c->rgb[i]);
        t_text(300, y, v, &FONT_BODY, sel ? PAL_WHITE : PAL_GREY, 1, ALIGN_RIGHT);
    }
    {
        uint32_t want = 0xFF000000u | (uint32_t)c->rgb[2] << 16 | (uint32_t)c->rgb[1] << 8 | (uint32_t)c->rgb[0];
        t_text(160, 104, pal_win_top != want ? "TONED DOWN SO TEXT STAYS READABLE" : "SAMPLE TEXT LOOKS LIKE THIS",
               &FONT_TINY, PAL_LIGHT, 1, ALIGN_CENTER);
    }
    snprintf(hex, sizeof(hex), "#%02X%02X%02X", c->rgb[0], c->rgb[1], c->rgb[2]);
    t_text(160, 116, hex, &FONT_BODY, PAL_GOLD, 1, ALIGN_CENTER);
    t_window(8, 138, 311, 166, NULL, B_LIGHT);
    t_text(160, 148, "UP/DOWN PICK  < > ADJUST  A KEEP  B BACK", &FONT_TINY, PAL_GREY, 1, ALIGN_CENTER);
}

static void color_handle(screen *s, const event *e)
{
    color_s *c = (color_s *)s;
    if (e->kind == EV_NAV) {
        int d = 0;
        switch (e->value) {
        case NAV_UP: c->ch = (c->ch + 2) % 3; break;
        case NAV_DOWN: c->ch = (c->ch + 1) % 3; break;
        case NAV_LEFT: d = -STEP; break;
        case NAV_RIGHT: d = STEP; break;
        case NAV_PGUP: d = -32; break;
        case NAV_PGDN: d = 32; break;
        default: break;
        }
        c->rgb[c->ch] += d;
        if (c->rgb[c->ch] < 0) c->rgb[c->ch] = 0;
        if (c->rgb[c->ch] > 255) c->rgb[c->ch] = 255;
    } else if (e->kind == EV_SELECT) {
        memcpy(settings.custom, c->rgb, sizeof(settings.custom));
        settings.has_custom = 1;
        settings.box_custom_on = 1;
        settings.has_box = 1;
        memcpy(settings.box, c->rgb, sizeof(settings.box));
        settings_save();
        appearance_apply();
        ui_pop();                                 /* back to APPEARANCE, showing the new value */
    } else if (e->kind == EV_BACK) {
        appearance_apply();                       /* leaving without A puts the old colour back */
        ui_pop();
    } else if (e->kind == EV_HOME) {
        appearance_apply();
        ui_home();
    }
}

static screen *color_screen(void)
{
    color_s *c = calloc(1, sizeof(*c));
    const int *from = settings.has_custom ? settings.custom : settings.has_box ? settings.box : PRESET[0];
    memcpy(c->rgb, from, sizeof(c->rgb));
    c->s.title = "BOX COLOR";
    c->s.mode = SCR_MENU;
    c->s.render = color_render;
    c->s.handle = color_handle;
    return &c->s;
}

/* ---------------------------------------------------------------- the menu */

static screen *menu;
static void refresh(screen *s);

static void cycle(void *a, int step, menu_item *it)
{
    (void)a; (void)it;
    choose((color_index() + (step < 0 ? NPRESET : 1)) % (NPRESET + 1));
    refresh(menu);
}

static void color_ok(void *a)
{
    (void)a;
    if (color_index() == NPRESET) ui_push(color_screen());     /* CUSTOM: the sliders */
    else cycle(NULL, 1, NULL);
}

#ifdef IC_3DS
static const char *const DISPLAY_NAME[3] = { "FILL", "FIT", "SHARP" };
static void display_toggle(void *a, int step, menu_item *it)
{
    (void)a;
    settings.display = (settings.display + (step < 0 ? 2 : 1)) % 3;
    settings_save();
    it->right = DISPLAY_NAME[settings.display];
}

#endif

#ifndef IC_3DS
/* not on the 3DS: its brightest level is only the console's own setting,
 * so the 3DS simply keeps what HOME Menu's brightness is set to */
static const char *const BRIGHT_NAME[6] = { "SYSTEM", "1", "2", "3", "4", "5 MAX" };
static void bright_toggle(void *a, int step, menu_item *it)
{
    (void)a;
    settings.brightness = (settings.brightness + (step < 0 ? 5 : 1)) % 6;
    settings_save();
    plat_brightness(settings.brightness);
    it->right = BRIGHT_NAME[settings.brightness];
}
#endif

static void refresh(screen *s)
{
    static const char *const I_PRESET[] = { "< > picks a color: CUSTOM at the", "end lets you mix your own." };
    static const char *const I_CUSTOM[] = { "< > picks a color. On CUSTOM,", "A opens the color sliders." };
    menu_item it[3];
    int n = 0;
    memset(it, 0, sizeof(it));
    it[n++] = (menu_item){ "BOX COLOR", color_ok, NULL, PRESET_NAME[color_index()], PAL_CYAN, cycle };
#ifdef IC_3DS
    it[n++] = (menu_item){ "SCREEN", NULL, NULL, DISPLAY_NAME[settings.display], PAL_GOLD, display_toggle };
#endif
#ifndef IC_3DS
    it[n++] = (menu_item){ "BRIGHTNESS", NULL, NULL, BRIGHT_NAME[settings.brightness], PAL_GOLD, bright_toggle };
#endif
    menu_set_items(s, it, n);
    menu_set_info(s, color_index() == NPRESET ? I_CUSTOM : I_PRESET, 2);
}

void appearance_menu(void)
{
    menu_item one = { "BOX COLOR", color_ok, NULL, "", PAL_CYAN, cycle };
    menu = menu_screen("APPEARANCE", &one, 1, NULL, 0, 1);
    menu->on_show = refresh;
    refresh(menu);
    ui_push(menu);
}
