/* Listening session 2026-12-05. Build as chord_peaks.c; run with the Bach
 * demo's AUD0 block (cartridges/bachdemo: generate_audio.py, then
 * tools/prg32audio_pack.py). Bach demo track 0 through the firmware engine at a master volume: peak and
 * clipped samples (|s| >= 32767), mono and stereo, 60 s at 22050 Hz. */
#include "audio_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
prg32_audio_state_t g_prg32_audio;
void prg32_audio_lock(void) {}
void prg32_audio_unlock(void) {}
void prg32_audio_wait_ms(uint32_t ms) { (void)ms; }
static uint8_t *read_file(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); rewind(f);
    uint8_t *b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
int main(int argc, char **argv) {
    size_t n; uint8_t *block = read_file(argv[1], &n);
    int vols[] = {96, 128, 160, 192, 224};
    for (int m = 0; m < 2; ++m) for (int v = 0; v < 5; ++v) {
        prg32_audio_config_t c = {.sample_rate = 22050, .mode = m ? PRG32_AUDIO_MODE_STEREO : PRG32_AUDIO_MODE_MONO,
                                  .max_voices = 8, .gpio_bclk = -1, .gpio_lrclk = -1, .gpio_data = -1, .gpio_sd = -1};
        prg32_audio_engine_reset(&c, (uint8_t)vols[v]);
        g_prg32_audio.initialized = true;
        prg32_audio_restore_defaults();
        if (prg32_audio_load_block(block, n) != 0) { puts("block rejected"); return 1; }
        prg32_audio_play_track(0);
        static int16_t buf[128 * 2];
        long clipped = 0, total = 0, over_half = 0; int peak = 0;
        for (long f = 0; f < 22050L * 60; f += 128) {
            prg32_audio_render(buf, 128);
            for (int i = 0; i < 128 * (m + 1); ++i) {
                int s = buf[i] < 0 ? -buf[i] : buf[i];
                if (s > peak) peak = s;
                if (s >= 32767) clipped++;
                if (s >= 16384) over_half++;
                total++;
            }
        }
        printf("%s master %3d: peak %5d, clipped %ld of %ld samples (%.3f%%), above half scale %.2f%%\n",
               m ? "stereo" : "mono  ", vols[v], peak, clipped, total, 100.0 * clipped / total, 100.0 * over_half / total);
    }
    return 0;
}
