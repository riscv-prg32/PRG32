/* Listening session 2026-12-05: peaks of the level and chord probes through the
 * firmware engine on the host (default instrument, mono, 22050 Hz, 4 s).
 * Build (repository root):
 *   A=components/prg32_audio; cc -std=c11 -O1 -DPRG32_FLASH_RODATA= -Itests/golden/stubs \
 *     -I$A -I$A/include chord_peaks.c $A/audio_mixer.c $A/audio_mod.c $A/audio_schedule.c \
 *     $A/audio_synth.c $A/audio_assets.c $A/audio_tracker.c -o chord_peaks */
#include "audio_internal.h"
#include <stdio.h>
prg32_audio_state_t g_prg32_audio;
void prg32_audio_lock(void) {}
void prg32_audio_unlock(void) {}
void prg32_audio_wait_ms(uint32_t ms) { (void)ms; }
static void run(int master, int voices) {
    prg32_audio_config_t c = {.sample_rate = 22050, .mode = PRG32_AUDIO_MODE_MONO, .max_voices = 8,
                              .gpio_bclk = -1, .gpio_lrclk = -1, .gpio_data = -1, .gpio_sd = -1};
    prg32_audio_engine_reset(&c, (uint8_t)master);
    g_prg32_audio.initialized = true;
    prg32_audio_restore_defaults();
    static const uint8_t notes[4] = {57, 61, 64, 69};
    for (int v = 0; v < voices; ++v) prg32_audio_note(v, PRG32_DEFAULT_INSTRUMENT_ID, notes[v], 127, 6000);
    static int16_t buf[128];
    long clipped = 0, total = 0; int peak = 0;
    for (long f = 0; f < 22050L * 4; f += 128) {
        prg32_audio_render(buf, 128);
        for (int i = 0; i < 128; ++i) { int s = buf[i] < 0 ? -buf[i] : buf[i];
            if (s > peak) peak = s; if (s >= 32767) clipped++; total++; }
    }
    printf("master %3d, %d voice(s): peak %5d, clipped %.2f%%\n", master, voices, peak, 100.0 * clipped / total);
}
int main(void) {
    static const int masters[] = {48, 64, 96, 128, 160, 192, 224, 255};
    run(64, 1); run(128, 1); run(255, 1);
    for (int i = 0; i < 8; ++i) run(masters[i], 4);
    return 0;
}
