/* tools/jingle.c - writes the title fanfare as a WAV for the 3DS HOME Menu
 * banner (cia/jingle.wav; the banner allows about 3 s). Built and run by
 * `make cia-assets`. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "sound.h"
#include "settings.h"
#include "plat.h"

settings_t settings;
void plat_audio_play(const int16_t *pcm, uint32_t n) { (void)pcm; (void)n; }
void plat_sound_event(const char *name) { (void)name; }
uint64_t plat_ticks(void) { return 0; }

static void put32(FILE *f, uint32_t v) { fputc((int)(v & 255), f); fputc((int)(v >> 8 & 255), f); fputc((int)(v >> 16 & 255), f); fputc((int)(v >> 24), f); }
static void put16(FILE *f, uint16_t v) { fputc(v & 255, f); fputc(v >> 8, f); }

int main(int argc, char **argv)
{
    size_t n, max = SOUND_RATE * 29 / 10, fade = SOUND_RATE / 5;
    const int16_t *pcm = sound_pcm("fanfare", &n);
    FILE *f;
    if (argc < 2 || !pcm || !(f = fopen(argv[1], "wb"))) return 1;
    if (n > max) n = max;
    fwrite("RIFF", 1, 4, f); put32(f, 36 + (uint32_t)n * 2); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 1); put32(f, SOUND_RATE); put32(f, SOUND_RATE * 2); put16(f, 2); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, (uint32_t)n * 2);
    for (size_t i = 0; i < n; i++) {
        double v = pcm[i];
        if (i + fade > n) v = v * (double)(n - i) / (double)fade;
        put16(f, (uint16_t)(int16_t)v);
    }
    fclose(f);
    printf("%s: %.2f s\n", argv[1], (double)n / SOUND_RATE);
    return 0;
}
