/* Insert Coin - Switch Edition: the Switch backend (libnx).
 *
 * Software frame buffer (1280x720 RGBA, double buffered), controllers and
 * touch screen, the console's hardware random number generator (csrng),
 * Joy-Con / handheld motion sensors and HD rumble for Sir Signer's field.
 * Screenshots and video capture are switched off while the app runs, and
 * the HOME menu's close is caught so memory is wiped before exit. */
#include <string.h>
#include <stdio.h>
#include <switch.h>
#include <malloc.h>
#include "plat.h"
#include "sha256.h"

static void aud_start(void);
static void aud_stop(void);

static Framebuffer fbs;
static PadState pad;
static HidSixAxisSensorHandle six[3];    /* handheld, Joy-Con pair (L, R) */
static HidVibrationDeviceHandle vib[2][2];
static uint8_t have_csrng, have_nifm, have_vib, have_psm, have_sock, rumble_left;
static uint8_t touch_was;
static int16_t touch_x, touch_y;
static uint32_t *buf;

const char *plat_name(void) { return "Switch"; }
const char *plat_data_dir(void) { return "sdmc:/switch/InsertCoin"; }
const char *plat_sd_root(void) { return "sdmc:"; }

void plat_init(void)
{
    appletLockExit();     /* HOME-menu close comes to us first: we wipe, then go */
    appletSetScreenShotPermission(AppletScreenShotPermission_Disable);
    framebufferCreate(&fbs, nwindowGetDefault(), SCR_W, SCR_H, PIXEL_FORMAT_RGBA_8888, 2);
    framebufferMakeLinear(&fbs);

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();

    hidGetSixAxisSensorHandles(&six[0], 1, HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld);
    hidGetSixAxisSensorHandles(&six[1], 2, HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual);
    for (int i = 0; i < 3; i++) hidStartSixAxisSensor(six[i]);

    have_vib = R_SUCCEEDED(hidInitializeVibrationDevices(vib[0], 2, HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld)) &&
               R_SUCCEEDED(hidInitializeVibrationDevices(vib[1], 2, HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual));
    have_csrng = R_SUCCEEDED(csrngInitialize());
    have_nifm = R_SUCCEEDED(nifmInitialize(NifmServiceType_User));
    have_psm = R_SUCCEEDED(psmInitialize());
    have_sock = R_SUCCEEDED(socketInitializeDefault());
    aud_start();
}

void plat_exit(void)
{
    /* the last frames may have shown secrets: blank both buffers */
    for (int i = 0; i < 2; i++) {
        uint32_t stride;
        uint32_t *p = (uint32_t *)framebufferBegin(&fbs, &stride);
        memset(p, 0, (size_t)stride * SCR_H);
        framebufferEnd(&fbs);
    }
    for (int i = 0; i < 3; i++) hidStopSixAxisSensor(six[i]);
    plat_brightness(0);                         /* the console's own brightness back */
    aud_stop();
    if (have_sock) socketExit();
    if (have_nifm) nifmExit();
    if (have_psm) psmExit();
    if (have_csrng) csrngExit();
    framebufferClose(&fbs);
    appletSetScreenShotPermission(AppletScreenShotPermission_Inherit);
    appletUnlockExit();
}

uint32_t *plat_begin(void)
{
    uint32_t stride;
    buf = (uint32_t *)framebufferBegin(&fbs, &stride);
    return buf;
}

void plat_end(void) { framebufferEnd(&fbs); }
uint32_t *plat_sub_begin(void) { return NULL; }
uint32_t *plat_begin_right(void) { return NULL; }
void plat_dirty_rows(int y0, int y1) { (void)y0; (void)y1; }
float plat_3d_level(void) { return 0; }
void plat_sub_end(void) {}
uint32_t plat_kdf_max_kib(void) { return 0; }
/* SETUP › APPEARANCE › BRIGHTNESS: 1..5 (the system slider at 20%..100%);
 * the console's own setting goes back when the app closes */
static float bright_before = -1;
void plat_brightness(int level)
{
    if (level < 1 || level > 5) {
        if (level == 0 && bright_before >= 0 && R_SUCCEEDED(lblInitialize())) {
            lblSetCurrentBrightnessSetting(bright_before);
            lblExit();
            bright_before = -1;
        }
        return;
    }
    if (R_SUCCEEDED(lblInitialize())) {
        if (bright_before < 0) lblGetCurrentBrightnessSetting(&bright_before);
        lblSetCurrentBrightnessSetting(level / 5.0f);
        lblExit();
    }
}

/* Argon2 helpers (kdf_mt.c): threads on cores 1 and 2 (an app has cores
 * 0 to 2), so a 64 MiB vault opens about three times sooner */
static Thread helpers[2];
static int nhelpers;
int plat_workers_run(void (*fn)(void *), void *arg)
{
    nhelpers = 0;
    for (int core = 1; core <= 2; core++) {
        if (R_FAILED(threadCreate(&helpers[nhelpers], fn, arg, NULL, 0x10000, 0x2C, core))) continue;
        if (R_FAILED(threadStart(&helpers[nhelpers]))) { threadClose(&helpers[nhelpers]); continue; }
        nhelpers++;
    }
    return nhelpers;
}
uint64_t plat_real_ticks(void) { return plat_ticks(); }
void plat_workers_done(void) {}
void plat_workers_wait(void)
{
    for (int i = 0; i < nhelpers; i++) { threadWaitForExit(&helpers[i]); threadClose(&helpers[i]); }
    nhelpers = 0;
}
/* The console's own secret, for tying a vault to this Switch (vault.c):
 *   devid   the device ID from the fuses (spl)
 *   serial  the serial number (set:cal; printed on the console, so it adds
 *           little, but it's another thing the SD card doesn't have)
 * Hashed together under a label; the parts read are recorded in the vault
 * and exactly those are needed to open it again. */
int plat_console_key(const char *parts, uint8_t out[32], char *used, int cap)
{
    sha256_ctx h;
    u64 devid = 0;
    SetCalSerialNumber sn;
    int want_d = !parts || strstr(parts, "devid"), want_s = !parts || strstr(parts, "serial"), got_d = 0, got_s = 0;
    char u[32] = "";
    memset(&sn, 0, sizeof(sn));
    if (want_d && R_SUCCEEDED(splInitialize())) {
        got_d = R_SUCCEEDED(splGetConfig(SplConfigItem_DeviceId, &devid)) && devid;
        splExit();
    }
    if (want_s && R_SUCCEEDED(setcalInitialize())) {
        got_s = R_SUCCEEDED(setcalGetSerialNumber(&sn)) && sn.number[0];
        setcalExit();
    }
    if (parts && ((want_d && !got_d) || (want_s && !got_s))) return 0;
    if (!got_d) return 0;                        /* the device ID is the part that matters */
    sha256_init(&h);
    sha256_update(&h, (const uint8_t *)"insert-coin-nx-console-v1", 25);
    sha256_update(&h, (const uint8_t *)"devid", 5);
    sha256_update(&h, (const uint8_t *)&devid, 8);
    strcat(u, "devid");
    if (got_s) {
        sha256_update(&h, (const uint8_t *)"serial", 6);
        sha256_update(&h, (const uint8_t *)sn.number, (uint16_t)strnlen(sn.number, sizeof(sn.number)));
        strcat(u, "+serial");
    }
    sha256_final(&h, out);
    if (used) snprintf(used, (size_t)cap, "%s", u);
    devid = 0;
    memset(&sn, 0, sizeof(sn));
    memset(&h, 0, sizeof(h));
    return 1;
}
uint8_t plat_cam_open(void) { return 0; }        /* no camera on the Switch */
int plat_cam_frame(uint8_t *gray) { (void)gray; return -1; }
void plat_cam_close(void) {}
uint8_t plat_cam_noise(uint8_t out[32]) { (void)out; return 0; }

uint64_t plat_ticks(void) { return armGetSystemTick(); }

uint8_t plat_random(void *out, uint32_t n)
{
    if (!have_csrng) return 0;
    return R_SUCCEEDED(csrngGetRandomBytes(out, n));
}

void plat_motion_read(plat_motion *m)
{
    HidSixAxisSensorState s;
    int h = (padGetStyleSet(&pad) & HidNpadStyleTag_NpadHandheld) ? 0 : 1;
    memset(m, 0, sizeof(*m));
    memset(&s, 0, sizeof(s));
    if (hidGetSixAxisSensorStates(six[h], &s, 1)) {
        m->acc[0] = s.acceleration.x; m->acc[1] = s.acceleration.y; m->acc[2] = s.acceleration.z;
        m->gyro[0] = s.angular_velocity.x; m->gyro[1] = s.angular_velocity.y; m->gyro[2] = s.angular_velocity.z;
    }
}

static void vibrate(float amp)
{
    HidVibrationValue v[2];
    int h = (padGetStyleSet(&pad) & HidNpadStyleTag_NpadHandheld) ? 0 : 1;
    if (!have_vib) return;
    for (int i = 0; i < 2; i++) {
        v[i].amp_low = amp; v[i].freq_low = 160.0f;
        v[i].amp_high = amp; v[i].freq_high = 320.0f;
    }
    hidSendVibrationValues(vib[h], v, 2);
}

void plat_rumble(uint8_t strong)
{
    vibrate(strong ? 0.7f : 0.35f);
    rumble_left = strong ? 6 : 3;
}

uint8_t plat_wireless_on(void)
{
    bool on = false;
    if (!have_nifm || R_FAILED(nifmIsWirelessCommunicationEnabled(&on))) return 0;
    return on ? 1 : 0;
}

/* ---------------------------------------------------------------- sound
 * audout at 48 kHz stereo: a thread keeps three 20 ms buffers queued and
 * fills each from the voices playing (sound.c's samples), silence between. */
#define AUD_FRAMES 960
#define AUD_BUFS 3
#define AUD_VOICES 8
static struct { const int16_t *pcm; uint32_t n, pos; } aud_v[AUD_VOICES];
static Mutex aud_lock;
static Thread aud_thread;
static volatile int aud_run;
static int have_aud;
static AudioOutBuffer aud_buf[AUD_BUFS];
static int16_t *aud_mem[AUD_BUFS];

static void aud_fill(int16_t *out)
{
    mutexLock(&aud_lock);
    for (int f = 0; f < AUD_FRAMES; f++) {
        int32_t s = 0;
        for (int v = 0; v < AUD_VOICES; v++)
            if (aud_v[v].pcm && aud_v[v].pos < aud_v[v].n) s += aud_v[v].pcm[aud_v[v].pos++];
        if (s > 32767) s = 32767;
        if (s < -32768) s = -32768;
        out[2 * f] = out[2 * f + 1] = (int16_t)s;
    }
    for (int v = 0; v < AUD_VOICES; v++) if (aud_v[v].pcm && aud_v[v].pos >= aud_v[v].n) aud_v[v].pcm = NULL;
    mutexUnlock(&aud_lock);
}

static void aud_main(void *arg)
{
    (void)arg;
    for (int i = 0; i < AUD_BUFS; i++) {
        aud_fill(aud_mem[i]);
        audoutAppendAudioOutBuffer(&aud_buf[i]);
    }
    while (aud_run) {
        AudioOutBuffer *rel = NULL;
        u32 count = 0;
        if (R_FAILED(audoutWaitPlayFinish(&rel, &count, 100000000ull)) || !rel || !count) continue;
        aud_fill((int16_t *)rel->buffer);
        audoutAppendAudioOutBuffer(rel);
    }
}

static void aud_start(void)
{
    size_t size = (AUD_FRAMES * 2 * sizeof(int16_t) + 0xfff) & ~(size_t)0xfff;
    mutexInit(&aud_lock);
    if (R_FAILED(audoutInitialize())) return;
    if (R_FAILED(audoutStartAudioOut())) { audoutExit(); return; }
    for (int i = 0; i < AUD_BUFS; i++) {
        aud_mem[i] = memalign(0x1000, size);
        if (!aud_mem[i]) { audoutStopAudioOut(); audoutExit(); return; }
        memset(aud_mem[i], 0, size);
        aud_buf[i].next = NULL;
        aud_buf[i].buffer = aud_mem[i];
        aud_buf[i].buffer_size = size;
        aud_buf[i].data_size = AUD_FRAMES * 2 * sizeof(int16_t);
        aud_buf[i].data_offset = 0;
    }
    aud_run = 1;
    if (R_FAILED(threadCreate(&aud_thread, aud_main, NULL, NULL, 0x4000, 0x2B, -2)) ||
        R_FAILED(threadStart(&aud_thread))) {
        aud_run = 0;
        audoutStopAudioOut();
        audoutExit();
        return;
    }
    have_aud = 1;
}

static void aud_stop(void)
{
    if (!have_aud) return;
    aud_run = 0;
    threadWaitForExit(&aud_thread);
    threadClose(&aud_thread);
    audoutStopAudioOut();
    audoutExit();
    for (int i = 0; i < AUD_BUFS; i++) free(aud_mem[i]);
    have_aud = 0;
}

void plat_audio_play(const int16_t *pcm, uint32_t n)
{
    if (!have_aud) return;
    mutexLock(&aud_lock);
    for (int v = 0; v < AUD_VOICES; v++)
        if (!aud_v[v].pcm) { aud_v[v].pcm = pcm; aud_v[v].n = n; aud_v[v].pos = 0; break; }
    mutexUnlock(&aud_lock);
}

void plat_sound_event(const char *name) { (void)name; }

uint8_t plat_net_up(void)
{
    NifmInternetConnectionType type;
    u32 strength;
    NifmInternetConnectionStatus st;
    if (!have_nifm || !have_sock) return 0;
    if (R_FAILED(nifmGetInternetConnectionStatus(&type, &strength, &st))) return 0;
    return st == NifmInternetConnectionStatus_Connected;
}

static uint32_t map(u64 b)
{
    uint32_t k = 0;
    if (b & HidNpadButton_A) k |= K_A;
    if (b & HidNpadButton_B) k |= K_B;
    if (b & HidNpadButton_X) k |= K_X;
    if (b & HidNpadButton_Y) k |= K_Y;
    if (b & HidNpadButton_L) k |= K_L;
    if (b & HidNpadButton_R) k |= K_R;
    if (b & HidNpadButton_ZL) k |= K_ZL;
    if (b & HidNpadButton_ZR) k |= K_ZR;
    if (b & HidNpadButton_Plus) k |= K_PLUS;
    if (b & HidNpadButton_Minus) k |= K_MINUS;
    if (b & HidNpadButton_AnyUp) k |= K_UP;
    if (b & HidNpadButton_AnyDown) k |= K_DOWN;
    if (b & HidNpadButton_AnyLeft) k |= K_LEFT;
    if (b & HidNpadButton_AnyRight) k |= K_RIGHT;
    return k;
}

uint8_t plat_poll(plat_input *in)
{
    HidTouchScreenState ts;
    memset(in, 0, sizeof(*in));
    if (!appletMainLoop()) return 0;
    padUpdate(&pad);
    in->down = map(padGetButtonsDown(&pad));
    in->held = map(padGetButtons(&pad));
    in->tick = armGetSystemTick();
    memset(&ts, 0, sizeof(ts));
    if (hidGetTouchScreenStates(&ts, 1) && ts.count > 0) {
        touch_x = (int16_t)ts.touches[0].x;
        touch_y = (int16_t)ts.touches[0].y;
        in->touching = 1;
    } else if (touch_was) {
        in->tap = 1;
    }
    touch_was = in->touching;
    in->tx = touch_x;
    in->ty = touch_y;
    if (rumble_left && !--rumble_left) vibrate(0.0f);
    return 1;
}

void plat_battery(double *frac, int *charging)
{
    u32 pct = 100;
    PsmChargerType ct = PsmChargerType_Unconnected;
    if (have_psm) { psmGetBatteryChargePercentage(&pct); psmGetChargerType(&ct); }
    *frac = pct / 100.0;
    *charging = ct != PsmChargerType_Unconnected;
}


int app_main(void);
int main(int argc, char **argv) { (void)argc; (void)argv; return app_main(); }
