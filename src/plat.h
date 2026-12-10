/* Insert Coin - Switch and 3DS editions: what the app needs from the machine.
 *
 * Backends: plat_nx.c (the Switch, libnx), plat_3ds.c (the 3DS, libctru)
 * and plat_sim.c (a PC simulator for the play-through tests: scripted
 * input, screen text and screenshots; built for either layout).
 * Everything else is the same code on all of them. */
#ifndef IC_SW_PLAT_H
#define IC_SW_PLAT_H
#include <stdint.h>

#ifdef IC_3DS
/* the top screen: the canvas 1:1 in the middle (40 px either side, 35
 * above and below). The bottom (touch) screen is the second screen: the
 * keyboard while typing, big QR codes, the camera's picture (sub.c). */
#define SCR_W 400
#define SCR_H 240
#define CV_SCALE 1
#define CV_LEFT 40
#define CV_TOP 35
#define PLAT_HZ 268111856ull          /* SYSCLOCK_ARM11 */
#define BTN_PLUS  "START"
#define BTN_MINUS "SELECT"
#define BTN_ZR    "R"
#define BTN_P     "ST"                /* short forms for tight hint lines */
#define BTN_M     "SEL"
#define DEVICE_NAME "3DS"
#define DATA_DIR_SHOWN "/3ds/InsertCoin/"
#define CONSOLE_KIND "3ds"
#define DEVICE_UPPER "3DS"
#define RADIO_TURN_OFF "turn wireless off (the slider, or HOME settings)"
#define RADIO_TURN_OFF_SHORT "turn wireless off"
#define RADIO_OFF_STATE "wireless off"
#else
#define SCR_W 1280
#define SCR_H 720
#define CV_SCALE 4
#define CV_LEFT 0
#define CV_TOP 20
#define PLAT_HZ 19200000ull
#define BTN_PLUS  "+"
#define BTN_MINUS "-"
#define BTN_ZR    "ZR"
#define BTN_P     "+"
#define BTN_M     "-"
#define DEVICE_NAME "Switch"
#define DATA_DIR_SHOWN "/switch/InsertCoin/"
#define CONSOLE_KIND "switch"
#define DEVICE_UPPER "SWITCH"
#define RADIO_TURN_OFF "turn on Airplane Mode"
#define RADIO_TURN_OFF_SHORT "turn on Airplane Mode"
#define RADIO_OFF_STATE "Airplane Mode on"
#endif

/* buttons (bit set) */
#define K_A      (1u << 0)
#define K_B      (1u << 1)
#define K_X      (1u << 2)
#define K_Y      (1u << 3)
#define K_L      (1u << 4)
#define K_R      (1u << 5)
#define K_ZL     (1u << 6)
#define K_ZR     (1u << 7)
#define K_PLUS   (1u << 8)
#define K_MINUS  (1u << 9)
#define K_UP     (1u << 10)
#define K_DOWN   (1u << 11)
#define K_LEFT   (1u << 12)
#define K_RIGHT  (1u << 13)
#define K_DPAD   (K_UP | K_DOWN | K_LEFT | K_RIGHT)

typedef struct {
    uint32_t down;      /* pressed this frame (with key repeat on the d-pad) */
    uint32_t held;
    uint8_t  touching;  /* finger on the screen now */
    uint8_t  tap;       /* finger lifted this frame: a tap at (tx, ty) */
    int16_t  tx, ty;    /* current or last touch position */
    uint8_t  tsub;      /* ... on the second screen (the 3DS's bottom screen) */
    uint64_t tick;      /* time of this frame (system ticks) */
} plat_input;

/* One motion reading (Joy-Con or handheld): accelerometer + gyroscope. */
typedef struct { float acc[3], gyro[3]; } plat_motion;

void      plat_init(void);
void      plat_exit(void);
uint32_t *plat_begin(void);        /* frame buffer to draw into, SCR_W x SCR_H */
void      plat_end(void);          /* show it (waits for vsync) */
/* Poll input once per frame. Returns 0 when the system wants the app to
 * close (the app then wipes and returns). */
uint8_t   plat_poll(plat_input *in);
uint64_t  plat_ticks(void);        /* free-running counter, PLAT_HZ a second */
uint8_t   plat_random(void *out, uint32_t n);  /* console's hardware RNG; 1 = ok */
void      plat_motion_read(plat_motion *m);
void      plat_rumble(uint8_t strong);         /* a short HD rumble pulse */
/* 1 if Wi-Fi is on (the intro warns), 0 if off or unknown */
uint8_t   plat_wireless_on(void);
uint8_t   plat_net_up(void);         /* connected to the internet */
/* sound: mono 48 kHz samples, mixed with whatever is playing (the samples
 * must stay valid: sound.c keeps them for good) */
void      plat_audio_play(const int16_t *pcm, uint32_t n);
void      plat_sound_event(const char *name);   /* the simulator logs it */
const char *plat_name(void);       /* "Switch", "3DS" or "Simulator" */
/* where settings and the vault live (no trailing slash) */
const char *plat_data_dir(void);
/* the top of the SD card, where Sparrow users often drop files (NULL: none) */
const char *plat_sd_root(void);
/* battery level 0..1 and whether it's charging */
void      plat_battery(double *frac, int *charging);


/* The second screen (the 3DS's bottom screen, 320x240): NULL where there
 * is none. Drawn after the canvas each frame, shown by plat_end. */
#define SUB_W 320
#define SUB_H 240
uint32_t *plat_sub_begin(void);

/* 3D (the 3DS top screen): the right eye's buffer (NULL where there's no
 * 3D) and the 3D slider, 0..1 (0: flat; both eyes get the same picture) */
uint32_t *plat_begin_right(void);
/* the rows of the main screen that changed this frame (y0 > y1: none);
 * not called: all of them */
void      plat_dirty_rows(int y0, int y1);
float     plat_3d_level(void);
void      plat_sub_end(void);        /* it was drawn: show it */

/* The most memory a vault's Argon2 may use here, in KiB (0: no limit
 * known; the vault still checks it can get the memory). Also the cost new
 * vaults are made with: VAULT_M_KIB. */
uint32_t plat_kdf_max_kib(void);

/* More cores for Argon2 (kdf_mt.c): start helpers that each run fn(arg)
 * once (the number started, 0 for none); then wait for them all. */
int  plat_workers_run(void (*fn)(void *), void *arg);
void plat_workers_wait(void);
void plat_workers_done(void);
uint64_t plat_real_ticks(void);            /* real time at PLAT_HZ (the sim's plat_ticks follows its frames) */              /* the hash is over (the 3DS gives core 1's time back) */

/* the screens' backlight (the 3DS: 1..5 as in the HOME menu); 0 leaves it */
void plat_brightness(int level);

/* The console's own secret (the 3DS: from movable.sed, the device ID and
 * the config's console-unique hash; the Switch: its fused device ID and its
 * serial number), for tying a vault to the console it was made on. parts NULL: everything readable, its names put in used
 * ("msed+devid+cfg"); otherwise exactly those parts. 0: not here, or a
 * part couldn't be read. */
int plat_console_key(const char *parts, uint8_t out[32], char *used, int cap);
#ifdef IC_3DS
#define VAULT_M_KIB (16 * 1024)       /* 64 MiB doesn't fit next to the app on an old 3DS */
#define VAULT_T 1                     /* one pass: unlocking took too long at 268 MHz; Argon2's
                                         RFC prefers more memory over more passes anyway, and
                                         the vault is tied to the console */
#else
#define VAULT_M_KIB (64 * 1024)
#define VAULT_T 3
#endif

/* The camera (the 3DS outer camera): grayscale frames, CAM_W x CAM_H.
 * plat_cam_open: 1 if there's one and it started. plat_cam_frame: 1 when a
 * new frame was copied into gray, 0 if none since the last, -1 on error.
 * plat_cam_noise: a hash of a few raw frames (sensor noise) into out[32],
 * 1 if the frames differed (camera on just for that; 0: no camera/noise). */
#define CAM_W 400
#define CAM_H 240
uint8_t plat_cam_open(void);
int     plat_cam_frame(uint8_t *gray);
void    plat_cam_close(void);
uint8_t plat_cam_noise(uint8_t out[32]);

#endif
