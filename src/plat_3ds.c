/* Insert Coin - 3DS Edition: the 3DS backend (libctru).
 *
 * Top screen (400x240): the app, the 320x170 canvas 1:1 in the middle.
 * Bottom (touch) screen: the keyboard while typing, the camera's picture
 * while scanning, any QR code big, the title otherwise (sub.c). Both are
 * drawn in software: linear RGBA buffers here, turned into the 3DS's
 * rotated framebuffers at the end of each frame.
 *
 * Buttons (old 3DS: no ZL/ZR, no C-stick):
 *   A OK   B back/DEL   X Y the screen's shortcuts   START = +   SELECT = -
 *   L = ZL (symbols)   R = ZR (TAB: units, scan, first match)
 *   d-pad / circle pad up-down: move; circle pad left-right: text cursor
 *   (New 3DS: ZL / ZR move the cursor too)
 *
 * The rest: PS hardware RNG, the outer camera (CAMU, RGB565 at 400x240),
 * accelerometer + gyro for Sir Signer's field, soc sockets for Electrum,
 * ndsp for the sounds (needs /3ds/dspfirm.cdc, dumped with DSP1; without
 * it the app is silent). On HOME or sleep both screens are blanked first,
 * so the HOME menu's picture of the app shows nothing. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <sys/stat.h>
#include "plat.h"
#include "sha256.h"

/* leave most of the memory to malloc (Argon2, quirc): the linear heap only
 * needs the framebuffers and the sound */
u32 __ctru_linear_heap_size = 10 * 1024 * 1024;

/* the main thread's stack: libctru's default is 32 KiB, and some of the
 * shared code (made for the Switch) keeps big buffers on the stack: the
 * online cap's check alone takes 37 KiB (it crashed SETUP › NETWORK) */
u32 __stacksize__ = 2 * 1024 * 1024;

#define SOC_SIZE 0x100000
static uint32_t mainfb[SCR_W * SCR_H], mainfb_r[SCR_W * SCR_H], subfb[SUB_W * SUB_H];
static int dirty0, dirty1 = SCR_H - 1, last0, last1 = SCR_H - 1, force_full = 2;
static int sub_dirty, have_ps, have_ptm, have_ac, have_soc, have_cam, have_ndsp, have_hidmotion;
static u32 *soc_buf;
static aptHookCookie hook;
static uint8_t touch_was;
static int16_t touch_x, touch_y;

const char *plat_name(void) { return "3DS"; }
const char *plat_data_dir(void) { return "sdmc:/3ds/InsertCoin"; }
const char *plat_sd_root(void) { return "sdmc:"; }
uint32_t plat_kdf_max_kib(void) { return 0; }    /* the vault probes with malloc */

/* SETUP › BRIGHTNESS: both backlights, 1..5 as the HOME menu's (it sets its
 * own again when the app closes) */
/* Argon2 helpers: threads on core 1 (the old 3DS's second core, which an
 * app may use for up to 80% of the time while this runs) and core 2 (New
 * 3DS only: creating it fails elsewhere) */
static Thread helpers[2];
static int nhelpers, limit_set;
static u32 old_limit;
int plat_workers_run(void (*fn)(void *), void *arg)
{
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    if (!limit_set) {             /* once per hash, not at every sync point */
        if (R_FAILED(APT_GetAppCpuTimeLimit(&old_limit))) old_limit = 0;
        APT_SetAppCpuTimeLimit(80);
        limit_set = 1;
    }
    nhelpers = 0;
    for (int core = 1; core <= 2; core++) {
        Thread t = threadCreate((ThreadFunc)fn, arg, 32 * 1024, prio, core, false);
        if (t) helpers[nhelpers++] = t;
    }
    return nhelpers;
}
void plat_workers_wait(void)
{
    for (int i = 0; i < nhelpers; i++) { threadJoin(helpers[i], U64_MAX); threadFree(helpers[i]); }
    nhelpers = 0;
}
uint64_t plat_real_ticks(void) { return plat_ticks(); }
void plat_workers_done(void)
{
    if (limit_set && old_limit) APT_SetAppCpuTimeLimit(old_limit);
    limit_set = 0;
}

static int bright_level;
void plat_brightness(int level)
{
    bright_level = level;
    if (level < 1 || level > 5) return;
    if (R_SUCCEEDED(gspLcdInit())) {
        GSPLCD_SetBrightness(GSPLCD_SCREEN_BOTH, (u32)level);
        gspLcdExit();
    }
}

/* The console's own secret, for tying a vault to this 3DS (vault.c):
 *   msed   movable.sed from the console's NAND (its SD-card key; the
 *          Homebrew Launcher under Luma can read it, like FBI does)
 *   devid  the device ID, from the console's one-time-programmable fuses
 *   cfg    the config service's console-unique hash
 * Hashed together under a label. What was readable when the vault was made
 * is recorded in it, and exactly that is needed to open it again. */
static int read_msed(uint8_t *buf, u32 *n)
{
    Handle f;
    int ok;
    if (R_FAILED(FSUSER_OpenFileDirectly(&f, ARCHIVE_NAND_CTR_FS, fsMakePath(PATH_EMPTY, ""),
                                         fsMakePath(PATH_ASCII, "/private/movable.sed"), FS_OPEN_READ, 0)))
        return 0;
    ok = R_SUCCEEDED(FSFILE_Read(f, n, 0, buf, 0x120)) && *n >= 0x120;
    FSFILE_Close(f);
    return ok;
}

int plat_console_key(const char *parts, uint8_t out[32], char *used, int cap)
{
    sha256_ctx h;
    uint8_t msed[0x140];
    u32 n = 0, devid = 0;
    u64 cfg = 0;
    int want_m = !parts || strstr(parts, "msed"), want_d = !parts || strstr(parts, "devid"),
        want_c = !parts || strstr(parts, "cfg"), got_m = 0, got_d = 0, got_c = 0;
    char u[32] = "";
    if (want_m) got_m = read_msed(msed, &n);
    if (want_d) got_d = have_ps && R_SUCCEEDED(PS_GetDeviceId(&devid)) && devid;
    if (want_c && R_SUCCEEDED(cfguInit())) {
        got_c = R_SUCCEEDED(CFGU_GenHashConsoleUnique(0x1C01, &cfg)) && cfg;
        cfguExit();
    }
    if (parts && ((want_m && !got_m) || (want_d && !got_d) || (want_c && !got_c))) goto fail;
    if (!got_m && !got_d) goto fail;            /* the cfg hash alone isn't enough */
    sha256_init(&h);
    sha256_update(&h, (const uint8_t *)"insert-coin-3ds-console-v1", 26);
    if (got_m) { sha256_update(&h, (const uint8_t *)"msed", 4); sha256_update(&h, msed, 0x120); strcat(u, "msed"); }
    if (got_d) { sha256_update(&h, (const uint8_t *)"devid", 5); sha256_update(&h, (const uint8_t *)&devid, 4); strcat(u, *u ? "+devid" : "devid"); }
    if (got_c) { sha256_update(&h, (const uint8_t *)"cfg", 3); sha256_update(&h, (const uint8_t *)&cfg, 8); strcat(u, *u ? "+cfg" : "cfg"); }
    sha256_final(&h, out);
    if (used) snprintf(used, (size_t)cap, "%s", u);
    memset(msed, 0, sizeof(msed));
    memset(&h, 0, sizeof(h));
    devid = 0; cfg = 0;
    return 1;
fail:
    memset(msed, 0, sizeof(msed));
    return 0;
}

static void blank_screens(void)
{
    for (int s = 0; s < 2; s++) {
        u16 w, h;
        u8 *fb;
        for (int b = 0; b < 2; b++) {
            fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
            memset(fb, 0, (size_t)w * h * 4);
            fb = gfxGetFramebuffer(GFX_TOP, GFX_RIGHT, &w, &h);
            memset(fb, 0, (size_t)w * h * 4);
            fb = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &w, &h);
            memset(fb, 0, (size_t)w * h * 4);
            gfxFlushBuffers();
            gfxSwapBuffers();
        }
        (void)s;
    }
}

static void on_apt(APT_HookType t, void *param)
{
    (void)param;
    if (t == APTHOOK_ONSUSPEND || t == APTHOOK_ONSLEEP || t == APTHOOK_ONEXIT) blank_screens();
    if (t == APTHOOK_ONRESTORE || t == APTHOOK_ONWAKEUP) { force_full = 2; sub_dirty = 1; plat_brightness(bright_level); }
}

static void snd_start(void);
static void snd_stop(void);

void plat_init(void)
{
    osSetSpeedupEnable(true);                    /* a New 3DS: 804 MHz and its L2 cache */
    gfxInitDefault();
    gfxSetScreenFormat(GFX_TOP, GSP_RGBA8_OES);
    gfxSetScreenFormat(GFX_BOTTOM, GSP_RGBA8_OES);
    gfxSetDoubleBuffering(GFX_TOP, true);
    gfxSetDoubleBuffering(GFX_BOTTOM, false);    /* redrawn only when it changes */
    gfxSet3D(true);                              /* the top screen: an eye each */
    aptHook(&hook, on_apt, NULL);
    have_ps = R_SUCCEEDED(psInit());
    have_ptm = R_SUCCEEDED(ptmuInit());
    have_ac = R_SUCCEEDED(acInit());
    have_hidmotion = R_SUCCEEDED(HIDUSER_EnableAccelerometer()) && R_SUCCEEDED(HIDUSER_EnableGyroscope());
    soc_buf = memalign(0x1000, SOC_SIZE);
    have_soc = soc_buf && R_SUCCEEDED(socInit(soc_buf, SOC_SIZE));
    mkdir("sdmc:/3ds", 0777);
    mkdir(plat_data_dir(), 0777);
    snd_start();
    sub_dirty = 1;
}

void plat_exit(void)
{
    memset(mainfb, 0, sizeof(mainfb));
    memset(mainfb_r, 0, sizeof(mainfb_r));
    memset(subfb, 0, sizeof(subfb));
    blank_screens();
    plat_cam_close();
    snd_stop();
    if (have_soc) socExit();
    if (have_hidmotion) { HIDUSER_DisableGyroscope(); HIDUSER_DisableAccelerometer(); }
    if (have_ac) acExit();
    if (have_ptm) ptmuExit();
    if (have_ps) psExit();
    aptUnhook(&hook);
    gfxExit();
}

uint32_t *plat_begin(void) { return mainfb; }
uint32_t *plat_sub_begin(void) { return subfb; }
uint32_t *plat_begin_right(void) { return mainfb_r; }

/* rows to send: this frame's and the last frame's (the top screen is double
 * buffered: the buffer filled now last had what was drawn two frames ago) */
void plat_dirty_rows(int y0, int y1) { dirty0 = y0; dirty1 = y1; }
float plat_3d_level(void) { return osGet3DSliderState(); }   /* 0 on a 2DS */
void plat_sub_end(void) { sub_dirty = 1; }

/* linear RGBA (0xAABBGGRR) -> the 3DS's column-major framebuffer, bottom row
 * first, in GSP_RGBA8_OES (bytes A B G R): a byte swap */
static void blit_rows(gfxScreen_t scr, gfx3dSide_t side, const uint32_t *src, int w, int y0, int y1)
{
    u16 fw, fh;
    uint32_t *fb = (uint32_t *)gfxGetFramebuffer(scr, side, &fw, &fh);
    (void)fh;
    for (int x = 0; x < w; x++) {
        uint32_t *col = fb + x * fw + (fw - 1) - y0;
        const uint32_t *s = src + y0 * w + x;
        for (int y = y0; y <= y1; y++, s += w) *col-- = __builtin_bswap32(*s);
    }
}

static void blit(gfxScreen_t scr, gfx3dSide_t side, const uint32_t *src, int w, int h)
{
    blit_rows(scr, side, src, w, 0, h - 1);
}

void plat_end(void)
{
    {
        int a = dirty0 < last0 ? dirty0 : last0, b = dirty1 > last1 ? dirty1 : last1;
        if (force_full) { a = 0; b = SCR_H - 1; force_full--; }
        if (a < 0) a = 0;
        if (b > SCR_H - 1) b = SCR_H - 1;
        if (a <= b) {
            blit_rows(GFX_TOP, GFX_LEFT, mainfb, SCR_W, a, b);
            blit_rows(GFX_TOP, GFX_RIGHT, mainfb_r, SCR_W, a, b);
        }
        last0 = dirty0; last1 = dirty1;
        dirty0 = 0; dirty1 = SCR_H - 1;       /* not told next time: all of it */
    }
    if (sub_dirty) { blit(GFX_BOTTOM, GFX_LEFT, subfb, SUB_W, SUB_H); sub_dirty = 0; }
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
}

uint64_t plat_ticks(void) { return svcGetSystemTick(); }

uint8_t plat_random(void *out, uint32_t n)
{
    if (!have_ps) return 0;
    return R_SUCCEEDED(PS_GenerateRandomBytes(out, n));
}

void plat_motion_read(plat_motion *m)
{
    accelVector a;
    angularRate g;
    memset(m, 0, sizeof(*m));
    if (!have_hidmotion) return;
    hidAccelRead(&a);
    hidGyroRead(&g);
    m->acc[0] = a.x; m->acc[1] = a.y; m->acc[2] = a.z;
    m->gyro[0] = g.x; m->gyro[1] = g.y; m->gyro[2] = g.z;
}

void plat_rumble(uint8_t strong) { (void)strong; }   /* no rumble on a 3DS */

/* the status bar asks every frame: the services are asked at most twice a
 * second (each question is a round trip to another process) */
static uint8_t wifi_status(void)
{
    static uint64_t at;
    static uint8_t up, known;
    u32 st = 0;
    if (known && svcGetSystemTick() - at < PLAT_HZ / 2) return up;
    up = have_ac && R_SUCCEEDED(ACU_GetWifiStatus(&st)) && st != 0;
    at = svcGetSystemTick();
    known = 1;
    return up;
}

uint8_t plat_net_up(void) { return have_soc && wifi_status(); }

uint8_t plat_wireless_on(void) { return wifi_status(); }

void plat_battery(double *frac, int *charging)
{
    static u8 lvl = 5, chg = 0;
    static uint64_t at;
    if (have_ptm && (!at || svcGetSystemTick() - at > PLAT_HZ)) {
        PTMU_GetBatteryLevel(&lvl);
        PTMU_GetBatteryChargeState(&chg);
        at = svcGetSystemTick();
    }
    if (lvl > 5) lvl = 5;
    *frac = lvl / 5.0;
    *charging = chg;
}

/* ---------------------------------------------------------------- input */

static uint32_t map(u32 b)
{
    uint32_t k = 0;
    if (b & KEY_A) k |= K_A;
    if (b & KEY_B) k |= K_B;
    if (b & KEY_X) k |= K_X;
    if (b & KEY_Y) k |= K_Y;
    if (b & KEY_L) k |= K_ZL;
    if (b & KEY_R) k |= K_ZR;
    if (b & KEY_ZL) k |= K_L;
    if (b & KEY_ZR) k |= K_R;
    if (b & KEY_START) k |= K_PLUS;
    if (b & KEY_SELECT) k |= K_MINUS;
    if (b & (KEY_DUP | KEY_CPAD_UP)) k |= K_UP;
    if (b & (KEY_DDOWN | KEY_CPAD_DOWN)) k |= K_DOWN;
    if (b & KEY_DLEFT) k |= K_LEFT;
    if (b & KEY_DRIGHT) k |= K_RIGHT;
    if (b & KEY_CPAD_LEFT) k |= K_L;
    if (b & KEY_CPAD_RIGHT) k |= K_R;
    return k;
}

uint8_t plat_poll(plat_input *in)
{
    memset(in, 0, sizeof(*in));
    if (!aptMainLoop()) return 0;
    hidScanInput();
    in->down = map(hidKeysDown());
    in->held = map(hidKeysHeld());
    in->tick = svcGetSystemTick();
    if (hidKeysHeld() & KEY_TOUCH) {
        touchPosition t;
        hidTouchRead(&t);
        touch_x = (int16_t)t.px;
        touch_y = (int16_t)t.py;
        in->touching = 1;
        in->tsub = 1;
    } else if (touch_was) {
        in->tsub = 1;
        in->tap = 1;
    }
    touch_was = in->touching;
    in->tx = touch_x;
    in->ty = touch_y;
    return 1;
}

/* ---------------------------------------------------------------- camera
 * The outer (right) camera at 400x240, RGB565, received one frame at a
 * time; each is turned to grey for quirc and the viewfinder. */
static Handle cam_recv, cam_err;
static u32 cam_unit;
static u16 *cam_buf;
static int cam_on, cam_receiving;

static int cam_receive(void)
{
    if (cam_recv) { svcCloseHandle(cam_recv); cam_recv = 0; }
    cam_receiving = R_SUCCEEDED(CAMU_SetReceiving(&cam_recv, cam_buf, PORT_CAM1, CAM_W * CAM_H * 2, (s16)cam_unit));
    return cam_receiving;
}

uint8_t plat_cam_open(void)
{
    if (cam_on) return 1;
    if (!have_cam) {
        if (R_FAILED(camInit())) return 0;
        have_cam = 1;
    }
    cam_buf = malloc(CAM_W * CAM_H * 2);
    if (!cam_buf) return 0;
    CAMU_SetSize(SELECT_OUT1, SIZE_CTR_TOP_LCD, CONTEXT_A);
    CAMU_SetOutputFormat(SELECT_OUT1, OUTPUT_RGB_565, CONTEXT_A);
    CAMU_SetFrameRate(SELECT_OUT1, FRAME_RATE_15);
    CAMU_SetNoiseFilter(SELECT_OUT1, true);
    CAMU_SetAutoExposure(SELECT_OUT1, true);
    CAMU_SetAutoWhiteBalance(SELECT_OUT1, true);
    CAMU_SetTrimming(PORT_CAM1, false);
    CAMU_GetMaxBytes(&cam_unit, CAM_W, CAM_H);
    CAMU_SetTransferBytes(PORT_CAM1, cam_unit, CAM_W, CAM_H);
    if (R_FAILED(CAMU_Activate(SELECT_OUT1))) { free(cam_buf); cam_buf = NULL; return 0; }
    CAMU_GetBufferErrorInterruptEvent(&cam_err, PORT_CAM1);
    CAMU_ClearBuffer(PORT_CAM1);
    CAMU_StartCapture(PORT_CAM1);
    cam_on = 1;
    if (!cam_receive()) { plat_cam_close(); return 0; }
    return 1;
}

void plat_cam_close(void)
{
    if (!cam_on) return;
    CAMU_StopCapture(PORT_CAM1);
    {
        bool busy = true;
        for (int i = 0; i < 50 && busy; i++) { if (R_FAILED(CAMU_IsBusy(&busy, PORT_CAM1))) break; svcSleepThread(2000000); }
    }
    CAMU_Activate(SELECT_NONE);
    if (cam_recv) { svcCloseHandle(cam_recv); cam_recv = 0; }
    if (cam_err) { svcCloseHandle(cam_err); cam_err = 0; }
    if (cam_buf) { memset(cam_buf, 0, CAM_W * CAM_H * 2); free(cam_buf); cam_buf = NULL; }
    cam_on = cam_receiving = 0;
    camExit();
    have_cam = 0;
}

/* 1 when a frame is ready in cam_buf; wait up to ns */
static int cam_wait(s64 ns)
{
    if (!cam_on) return -1;
    /* svcWaitSynchronization: 0 when signalled; a timeout is another
     * (non-negative!) result, so R_SUCCEEDED can't tell them apart */
    if (cam_err && svcWaitSynchronization(cam_err, 0) == 0) {             /* overrun: start again */
        CAMU_ClearBuffer(PORT_CAM1);
        CAMU_StartCapture(PORT_CAM1);
        return cam_receive() ? 0 : -1;
    }
    if (!cam_receiving && !cam_receive()) return -1;
    if (svcWaitSynchronization(cam_recv, ns) != 0) return 0;
    cam_receiving = 0;
    return 1;
}

int plat_cam_frame(uint8_t *gray)
{
    int r = cam_wait(0);
    if (r <= 0) return r;
    for (int i = 0; i < CAM_W * CAM_H; i++) {
        u16 p = cam_buf[i];
        int rr = (p >> 11) << 3, gg = ((p >> 5) & 63) << 2, bb = (p & 31) << 3;
        gray[i] = (uint8_t)((rr * 77 + gg * 150 + bb * 29) >> 8);
    }
    cam_receive();
    return 1;
}

/* core/camera.py frame_noise: SHA-256 of a few raw frames, 0 if they
 * were all the same (no noise to use) */
uint8_t plat_cam_noise(uint8_t out[32])
{
    sha256_ctx h;
    uint8_t d[4][32];
    int was_on = cam_on, got = 0, differ = 0;
    if (!plat_cam_open()) return 0;
    sha256_init(&h);
    sha256_update(&h, (const uint8_t *)"czwallet-camera-noise-v1", 24);
    for (int tries = 0; tries < 40 && got < 4; tries++) {
        if (cam_wait(200000000ll) == 1) {
            if (tries < 6) { cam_receive(); continue; }  /* let exposure settle a little */
            {
                sha256_ctx f;                            /* sha256() takes 64 KB at most */
                const uint8_t *p = (const uint8_t *)cam_buf;
                sha256_init(&f);
                for (uint32_t off = 0; off < CAM_W * CAM_H * 2; off += 32000) sha256_update(&f, p + off, 32000);
                sha256_final(&f, d[got]);
            }
            sha256_update(&h, d[got], 32);
            if (got && memcmp(d[got], d[0], 32)) differ = 1;
            got++;
            cam_receive();
        }
    }
    sha256_final(&h, out);
    if (!was_on) plat_cam_close();
    memset(d, 0, sizeof(d));
    if (got < 2 || !differ) { memset(out, 0, 32); return 0; }
    return 1;
}

/* ---------------------------------------------------------------- sound
 * ndsp, one channel a voice; each sample (sound.c keeps them for good) is
 * copied once into linear memory, where the DSP can read it. */
#define VOICES 8
static ndspWaveBuf wbuf[VOICES];
static struct { const int16_t *src; int16_t *lin; uint32_t n; } snd_cache[48];
static int snd_ncache;

static void snd_start(void)
{
    if (R_FAILED(ndspInit())) return;
    have_ndsp = 1;
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    for (int ch = 0; ch < VOICES; ch++) {
        float mix[12] = { 0 };
        mix[0] = mix[1] = 0.9f;
        ndspChnReset(ch);
        ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
        ndspChnSetRate(ch, 48000.0f);
        ndspChnSetFormat(ch, NDSP_FORMAT_MONO_PCM16);
        ndspChnSetMix(ch, mix);
        memset(&wbuf[ch], 0, sizeof(wbuf[ch]));
        wbuf[ch].status = NDSP_WBUF_DONE;
    }
}

static void snd_stop(void)
{
    if (!have_ndsp) return;
    for (int ch = 0; ch < VOICES; ch++) ndspChnWaveBufClear(ch);
    ndspExit();
    for (int i = 0; i < snd_ncache; i++) linearFree(snd_cache[i].lin);
    snd_ncache = 0;
    have_ndsp = 0;
}

void plat_audio_play(const int16_t *pcm, uint32_t n)
{
    int16_t *lin = NULL;
    if (!have_ndsp || !n) return;
    for (int i = 0; i < snd_ncache; i++)
        if (snd_cache[i].src == pcm && snd_cache[i].n == n) { lin = snd_cache[i].lin; break; }
    if (!lin) {
        if (snd_ncache >= (int)(sizeof(snd_cache) / sizeof(snd_cache[0]))) return;
        lin = linearAlloc(n * sizeof(int16_t));
        if (!lin) return;
        memcpy(lin, pcm, n * sizeof(int16_t));
        DSP_FlushDataCache(lin, n * sizeof(int16_t));
        snd_cache[snd_ncache++] = (typeof(snd_cache[0])){ pcm, lin, n };
    }
    for (int ch = 0; ch < VOICES; ch++)
        if (wbuf[ch].status == NDSP_WBUF_DONE || wbuf[ch].status == NDSP_WBUF_FREE) {
            memset(&wbuf[ch], 0, sizeof(wbuf[ch]));
            wbuf[ch].data_vaddr = lin;
            wbuf[ch].nsamples = n;
            ndspChnWaveBufAdd(ch, &wbuf[ch]);
            return;
        }
}

void plat_sound_event(const char *name) { (void)name; }

/* ---------------------------------------------------------------- entry */
int app_main(void);
int main(void) { return app_main(); }
