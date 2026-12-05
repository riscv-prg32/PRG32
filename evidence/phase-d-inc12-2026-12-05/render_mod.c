/* Phase D increment 12: render a MOD with the firmware engine on the host
 * (8 voices, 22050 Hz, looped) and report its peak, clipped samples, final
 * position and voice losses; the PCM goes to a WAV file.
 *
 *   A=components/prg32_audio G=tests/golden
 *   cc -std=c11 -O2 -DPRG32_FLASH_RODATA= -I$G/stubs -I$A -I$A/include \
 *     evidence/phase-d-inc12-2026-12-05/render_mod.c $A/audio_mixer.c $A/audio_mod.c \
 *     $A/audio_schedule.c $A/audio_synth.c $A/audio_assets.c $A/audio_tracker.c -o render_mod
 *   ./render_mod cartridges/moddemo/build/eight-lanes.mod 96 60 out.wav [mono|stereo] */
#include "audio_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

prg32_audio_state_t g_prg32_audio;
void prg32_audio_lock(void) {}
void prg32_audio_unlock(void) {}
void prg32_audio_wait_ms(uint32_t ms) { (void)ms; }

static void put32(FILE *f, uint32_t v) { fputc(v & 255, f); fputc((v >> 8) & 255, f); fputc((v >> 16) & 255, f); fputc(v >> 24, f); }
static void put16(FILE *f, uint16_t v) { fputc(v & 255, f); fputc(v >> 8, f); }

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "usage\n"); return 1; }
    FILE *in = fopen(argv[1], "rb");
    static uint8_t mod[200000];
    size_t size = fread(mod, 1, sizeof(mod), in);
    fclose(in);
    unsigned master = (unsigned)atoi(argv[2]);
    unsigned seconds = (unsigned)atoi(argv[3]);
    int stereo = argc > 5 && strcmp(argv[5], "stereo") == 0;
    prg32_audio_config_t config = {.sample_rate = 22050, .mode = stereo ? PRG32_AUDIO_MODE_STEREO : PRG32_AUDIO_MODE_MONO,
        .max_voices = 8, .gpio_bclk = -1, .gpio_lrclk = -1, .gpio_data = -1, .gpio_sd = -1};
    prg32_audio_engine_reset(&config, (uint8_t)master);
    g_prg32_audio.initialized = true;
    prg32_audio_restore_defaults();
    int r = prg32_audio_mod_play(mod, (uint32_t)size, PRG32_AUDIO_MOD_LOOP);
    if (r != 0) { printf("play: %d\n", r); return 2; }
    unsigned ch = stereo ? 2 : 1;
    size_t frames = (size_t)seconds * 22050u;
    int16_t *pcm = malloc(frames * ch * 2);
    for (size_t done = 0; done < frames; done += 441) prg32_audio_render(&pcm[done * ch], 441);
    int peak = 0; size_t clipped = 0;
    for (size_t i = 0; i < frames * ch; ++i) {
        int v = abs(pcm[i]); if (v > peak) peak = v;
        clipped += v >= 32767;
    }
    printf("size %zu, master %u, %s: peak %d, clipped %zu of %zu (%.3f %%), position %08x, losses stolen %u overridden %u reserved %u dropped %u\n",
           size, master, stereo ? "stereo" : "mono", peak, clipped, frames * ch, 100.0 * clipped / (frames * ch),
           (unsigned)prg32_audio_mod_position(), (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_STOLEN),
           (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_OVERRIDDEN), (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED),
           (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_DROPPED));
    FILE *w = fopen(argv[4], "wb");
    fwrite("RIFF", 1, 4, w); put32(w, 36 + frames * ch * 2); fwrite("WAVEfmt ", 1, 8, w);
    put32(w, 16); put16(w, 1); put16(w, ch); put32(w, 22050); put32(w, 22050 * ch * 2); put16(w, ch * 2); put16(w, 16);
    fwrite("data", 1, 4, w); put32(w, frames * ch * 2);
    for (size_t i = 0; i < frames * ch; ++i) put16(w, (uint16_t)pcm[i]);
    fclose(w);
    return 0;
}
