/* Insert Coin - Switch Edition: settings.json in the data folder (no
 * secrets: the vault holds those). Grows phase by phase. */
#ifndef IC_SETTINGS_H
#define IC_SETTINGS_H

typedef struct {
    char network[16];        /* "bitcoin", "testnet", "signet" */
    int auto_lock_s;         /* lock after this long without a key; 0 = never */
    int online;              /* MODE: 1 Online (the app connects), 0 Vault */
    char server[300];        /* your Electrum server; "" = the built-in public one */
    int arcade_hi;           /* COIN INVADERS high score */
    int sound;               /* SETUP › SOUND: the fanfare, boops and game sounds */
    int display;             /* SETUP › SCREEN (3DS): 0 FILL, 1 FIT, 2 SHARP (1:1) */
    int brightness;          /* APPEARANCE › BRIGHTNESS: 0 as the system has it, 1..5 */
    /* SETUP › APPEARANCE › BOX COLOR, as the Cardputer's config: */
    int has_box, box[3];     /* box_color: the boxes' colour; none = classic blue */
    int box_custom_on;       /* box_choice == "CUSTOM" */
    int has_custom, custom[3];   /* box_custom: the sliders' colour */
} settings_t;

extern settings_t settings;
void settings_load(void);
void settings_save(void);

#endif
