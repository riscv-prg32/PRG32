/* Listening session 2026-12-05: the Bach demo exactly as the C6 renders it, to
 * a WAV file for listening on a computer. Build as chord_peaks.c; run
 *   bach_wav <AUD0 block> <out.wav> <master volume> <gain percent>
 * (the session used master 192, gain 100). */
#include "audio_internal.h"
#include <stdio.h>
#include <stdlib.h>
prg32_audio_state_t g_prg32_audio;
void prg32_audio_lock(void) {}
void prg32_audio_unlock(void) {}
void prg32_audio_wait_ms(uint32_t ms) { (void)ms; }
static void le32(FILE *f, uint32_t v) { fputc(v & 255, f); fputc(v >> 8 & 255, f); fputc(v >> 16 & 255, f); fputc(v >> 24, f); }
static void le16(FILE *f, uint16_t v) { fputc(v & 255, f); fputc(v >> 8, f); }
int main(int argc, char **argv) {
    FILE *b = fopen(argv[1], "rb"); fseek(b, 0, SEEK_END); size_t n = (size_t)ftell(b); rewind(b);
    uint8_t *block = malloc(n); fread(block, 1, n, b); fclose(b);
    int master = atoi(argv[3]), gain = atoi(argv[4]);
    prg32_audio_config_t c = {.sample_rate = 22050, .mode = PRG32_AUDIO_MODE_MONO, .max_voices = 8,
                              .gpio_bclk = -1, .gpio_lrclk = -1, .gpio_data = -1, .gpio_sd = -1};
    prg32_audio_engine_reset(&c, (uint8_t)master);
    g_prg32_audio.initialized = true;
    prg32_audio_restore_defaults();
    if (prg32_audio_load_block(block, n) != 0) return 1;
    prg32_audio_play_track(0);
    uint32_t frames = 22050u * 30u / 128u * 128u;
    FILE *o = fopen(argv[2], "wb");
    fputs("RIFF", o); le32(o, 36 + frames * 2); fputs("WAVEfmt ", o); le32(o, 16); le16(o, 1); le16(o, 1);
    le32(o, 22050); le32(o, 44100); le16(o, 2); le16(o, 16); fputs("data", o); le32(o, frames * 2);
    static int16_t buf[128];
    for (uint32_t f = 0; f < frames; f += 128) {
        prg32_audio_render(buf, 128);
        for (int i = 0; i < 128; ++i) le16(o, (uint16_t)(int16_t)((int32_t)buf[i] * gain / 100));
    }
    fclose(o);
    return 0;
}
