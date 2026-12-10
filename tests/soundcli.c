/* Test tool: the sounds as WAV files (48 kHz mono 16-bit).
 *   soundcli OUTDIR */
#include <stdio.h>
#include <string.h>
#include "sound.h"
#include "settings.h"

void ic_progress(uint16_t step, uint16_t total) { (void)step; (void)total; }

static void put32(FILE *f, uint32_t v) { fputc(v, f); fputc(v >> 8, f); fputc(v >> 16, f); fputc(v >> 24, f); }
static void put16(FILE *f, uint16_t v) { fputc(v, f); fputc(v >> 8, f); }

int main(int argc, char **argv)
{
    static const char *const N[] = { "fanfare", "secret", "ui_move", "game_shot", "game_boom", "game_hit" };
    if (argc != 2) return 2;
    for (int i = 0; i < 6; i++) {
        char p[512];
        size_t n;
        const int16_t *s = sound_pcm(N[i], &n);
        FILE *f;
        snprintf(p, sizeof(p), "%s/%s.wav", argv[1], N[i]);
        if (!(f = fopen(p, "wb"))) return 1;
        fwrite("RIFF", 1, 4, f); put32(f, 36 + (uint32_t)n * 2); fwrite("WAVEfmt ", 1, 8, f);
        put32(f, 16); put16(f, 1); put16(f, 1); put32(f, SOUND_RATE); put32(f, SOUND_RATE * 2); put16(f, 2); put16(f, 16);
        fwrite("data", 1, 4, f); put32(f, (uint32_t)n * 2);
        for (size_t k = 0; k < n; k++) put16(f, (uint16_t)s[k]);
        fclose(f);
        printf("%s %zu\n", N[i], n);
    }
    return 0;
}
