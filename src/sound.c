/* Insert Coin - Switch Edition: sound. See sound.h; the recipes are
 * ui/sound.py's, note for note, at the Switch's 48 kHz. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "sound.h"
#include "settings.h"
#include "plat.h"

#define RATE SOUND_RATE
#define TWO_PI 6.283185307179586
#define UI_LEVEL 0.55

typedef struct { float *s; size_t n, cap; } fbuf;

static void grow(fbuf *b, size_t n)
{
    if (n <= b->n) return;
    if (n > b->cap) {
        size_t c = b->cap ? b->cap : 4096;
        float *ns;
        while (c < n) c *= 2;
        ns = realloc(b->s, c * sizeof(float));
        if (!ns) return;
        b->s = ns;
        b->cap = c;
    }
    memset(b->s + b->n, 0, (n - b->n) * sizeof(float));
    b->n = n;
}

static void blank(fbuf *b, double seconds) { b->n = 0; grow(b, (size_t)(seconds * RATE)); }

static void mix(fbuf *b, double at, const fbuf *x, double gain)
{
    size_t i0 = (size_t)(at * RATE);
    grow(b, i0 + x->n);
    if (b->n < i0 + x->n) return;
    for (size_t i = 0; i < x->n; i++) b->s[i0 + i] += (float)(gain * x->s[i]);
}

static void fade(fbuf *b, double seconds)
{
    size_t n = (size_t)(seconds * RATE);
    if (n > b->n) n = b->n;
    for (size_t i = 0; i < n; i++) b->s[b->n - n + i] *= (float)(1.0 - (double)i / n);
}

/* a small deterministic noise source (the Python uses random.Random(1)) */
static uint32_t nstate = 1;
static double noise(void)
{
    nstate ^= nstate << 13; nstate ^= nstate >> 17; nstate ^= nstate << 5;
    return (double)(nstate % 2000001) / 1000000.0 - 1.0;
}

/* a 2nd-order Butterworth high-pass (one biquad) */
static void highpass(fbuf *x, double cutoff)
{
    double k = tan(M_PI * cutoff / RATE), norm = 1 / (1 + sqrt(2) * k + k * k);
    double b0 = norm, b1 = -2 * norm, b2 = norm, a1 = 2 * (k * k - 1) * norm, a2 = (1 - sqrt(2) * k + k * k) * norm;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (size_t i = 0; i < x->n; i++) {
        double v = x->s[i], y = b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = v; y2 = y1; y1 = y;
        x->s[i] = (float)y;
    }
}

/* one chip voice: pulse or triangle, 2 ms attack, 40 ms release, optional
 * vibrato fading in after 150 ms */
static void voice(fbuf *o, double freq, double dur, int tri, double duty, double vib, double decay)
{
    size_t n = (size_t)(dur * RATE), rel = (size_t)(0.04 * RATE);
    double ph = 0;
    o->n = 0;
    grow(o, n);
    for (size_t i = 0; i < n; i++) {
        double t = (double)i / RATE, f = freq, v, e;
        if (vib) {
            double w = (t - 0.15) / 0.15;
            f *= 1 + vib * sin(TWO_PI * 5.5 * t) * (w < 0 ? 0 : w > 1 ? 1 : w);
        }
        ph = fmod(ph + f / RATE, 1.0);
        v = tri ? 2 * fabs(2 * ph - 1) - 1 : (ph < duty ? 1.0 : -1.0);
        e = (t / 0.002 < 1 ? t / 0.002 : 1) * exp(-t * decay);
        if (i >= n - rel) e *= (double)(n - 1 - i) / (rel - 1);
        o->s[i] = (float)(v * e);
    }
}

static void fanfare(fbuf *out)
{
    static const double lead[5] = { 783.99, 783.99, 880.0, 987.77, 1046.5 };   /* G5 G5 A5 B5 C6 */
    static const double harm[5] = { 659.26, 659.26, 698.46, 783.99, 659.26 };  /* E5 E5 F5 G5 E5 */
    static const double bass[5] = { 196.0, 196.0, 174.61, 196.0, 130.81 };    /* G3 G3 F3 G3 C3 */
    const double step = 0.1;
    fbuf v = { 0 };
    nstate = 1;
    blank(out, 1.5);
    for (int k = 0; k < 5; k++) {
        double at = step * k, d = k == 4 ? 0.9 : step * 0.8, dec = k == 4 ? 1.5 : 0.0;
        voice(&v, lead[k], d, 0, 0.25, k == 4 ? 0.008 : 0.0, dec); mix(out, at, &v, 0.22);
        voice(&v, harm[k], d, 0, 0.5, 0.0, dec); mix(out, at, &v, 0.12);
        voice(&v, bass[k], d, 1, 0.5, 0.0, 0.0); mix(out, at, &v, 0.35);
        v.n = 0; grow(&v, (size_t)(0.05 * RATE));
        for (size_t i = 0; i < v.n; i++) v.s[i] = (float)noise();
        highpass(&v, 7000);
        for (size_t i = 0; i < v.n; i++) v.s[i] *= (float)exp(-(double)i / RATE * 90);
        mix(out, at, &v, 0.25);
    }
    v.n = 0; grow(&v, (size_t)(0.5 * RATE));
    for (size_t i = 0; i < v.n; i++) v.s[i] = (float)noise();
    highpass(&v, 3000);
    for (size_t i = 0; i < v.n; i++) v.s[i] *= (float)exp(-(double)i / RATE * 7);
    mix(out, 4 * step, &v, 0.2);
    fade(out, 0.15);
    free(v.s);
}

static void secret(fbuf *out)
{
    static const double notes[8] = { 523.25, 659.26, 783.99, 1046.5, 587.33, 739.99, 880.0, 1174.66 };
    const double step = 0.06;
    double at = step * 8;
    fbuf v = { 0 };
    blank(out, 1.2);
    for (int k = 0; k < 8; k++) {
        voice(&v, notes[k], step * 0.9, 0, 0.125, 0, 0);
        mix(out, step * k, &v, 0.22);
        mix(out, step * k + 0.09, &v, 0.08);              /* echo */
    }
    for (int k = 0; k < 6; k++) {                        /* trill: C7 / D7 */
        voice(&v, k % 2 == 0 ? 2093.0 : 2349.32, 0.04, 0, 0.25, 0, 0);
        mix(out, at + k * 0.045, &v, 0.15);
    }
    voice(&v, 1046.5, 0.35, 0, 0.25, 0.01, 4.0); mix(out, at + 0.27, &v, 0.2);
    voice(&v, 261.63, 0.35, 1, 0.5, 0.0, 4.0); mix(out, at + 0.27, &v, 0.3);
    fade(out, 0.1);
    free(v.s);
}

/* one short, steady note with its 2nd and 3rd harmonics, 2 ms fade-in */
static void note(fbuf *out, double freq, double length)
{
    out->n = 0;
    grow(out, (size_t)(length * RATE));
    for (size_t i = 0; i < out->n; i++) {
        double t = (double)i / RATE, ph = TWO_PI * freq * t;
        double env = (t / 0.002 < 1 ? t / 0.002 : 1) * exp(-t * 60);
        out->s[i] = (float)(env * (sin(ph) + 0.35 * sin(2 * ph) + 0.12 * sin(3 * ph)));
    }
    fade(out, 0.006);
}

/* a short square-ish sweep with some noise (explosions), for the game */
static void sweep(fbuf *out, double f0, double f1, double length, double nz)
{
    size_t n = (size_t)(length * RATE);
    double ph = 0;
    nstate = (uint32_t)(f0 + f1);
    out->n = 0;
    grow(out, n);
    for (size_t i = 0; i < n; i++) {
        double tt = (double)i / n, f = f0 + (f1 - f0) * tt, tone, env;
        ph += TWO_PI * f / RATE;
        tone = sin(ph) >= 0 ? 1.0 : -1.0;
        env = ((double)i / (0.002 * RATE) < 1 ? (double)i / (0.002 * RATE) : 1) * pow(1 - tt, 1.5);
        out->s[i] = (float)(env * ((1 - nz) * tone * 0.6 + nz * (fabs(noise()) * 2 - 1)));
    }
    fade(out, 0.004);
}

/* ---------------------------------------------------------------- the bank */

enum { S_FANFARE, S_SECRET, S_UI, S_SHOT, S_BOOM, S_HIT, S_COUNT };
static const char *const NAMES[S_COUNT] = { "fanfare", "secret", "ui_move", "game_shot", "game_boom", "game_hit" };
static struct { int16_t *pcm; size_t n; } bank[S_COUNT];
static int ready;

static void finish(int id, fbuf *b, double level)
{
    double peak = 1e-9, k;
    for (size_t i = 0; i < b->n; i++) if (fabs(b->s[i]) > peak) peak = fabs(b->s[i]);
    k = level / peak;
    bank[id].pcm = malloc(b->n * sizeof(int16_t) + 2);
    if (!bank[id].pcm) return;
    for (size_t i = 0; i < b->n; i++) {
        double v = b->s[i] * k;
        bank[id].pcm[i] = (int16_t)((v < -1 ? -1 : v > 1 ? 1 : v) * 32000);
    }
    bank[id].n = b->n;
}

void sound_init(void)
{
    fbuf b = { 0 };
    if (ready) return;
    fanfare(&b); finish(S_FANFARE, &b, 0.89);
    secret(&b); finish(S_SECRET, &b, 0.89);
    note(&b, 784.0, 0.035); finish(S_UI, &b, UI_LEVEL);       /* G5: small speakers can't do G3 */
    sweep(&b, 1800, 900, 0.06, 0); finish(S_SHOT, &b, UI_LEVEL);
    sweep(&b, 900, 500, 0.12, 0.7); finish(S_BOOM, &b, UI_LEVEL);
    sweep(&b, 1200, 520, 0.45, 0.5); finish(S_HIT, &b, UI_LEVEL);
    free(b.s);
    ready = 1;
}

static int find(const char *name)
{
    for (int i = 0; i < S_COUNT; i++) if (!strcmp(NAMES[i], name)) return i;
    return S_FANFARE;
}

const int16_t *sound_pcm(const char *name, size_t *n)
{
    int id;
    sound_init();
    id = find(name);
    *n = bank[id].n;
    return bank[id].pcm;
}

void sound_play(const char *name)
{
    int id;
    if (!settings.sound) return;
    sound_init();
    id = find(name);
    plat_sound_event(NAMES[id]);
    if (bank[id].pcm) plat_audio_play(bank[id].pcm, (uint32_t)bank[id].n);
}

void sound_menu(void)
{
    static uint64_t last;
    uint64_t now = plat_ticks();
    if (!settings.sound) return;
    if (last && now - last < 40ull * (PLAT_HZ / 1000)) return;     /* held keys repeat fast */
    last = now;
    sound_play("ui_move");
}
