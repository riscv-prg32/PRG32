#include "audio_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
prg32_audio_state_t g_prg32_audio;
void prg32_audio_lock(void) {}
void prg32_audio_unlock(void) {}
void prg32_audio_wait_ms(uint32_t ms) { (void)ms; }
static uint8_t data[70000];
int main(void) {
    prg32_audio_config_t config = {.sample_rate = 22050, .mode = PRG32_AUDIO_MODE_MONO, .max_voices = 8,
                                   .gpio_bclk = -1, .gpio_lrclk = -1, .gpio_data = -1, .gpio_sd = -1};
    prg32_audio_engine_reset(&config, 96);
    g_prg32_audio.initialized = true;
    memset(data, 200, sizeof(data));
    prg32_audio_register_sample(0, data, 70000, 60, 0, 0, 0);
    int ch = prg32_audio_play_sample(0, 255, PRG32_AUDIO_PITCH_BASE);
    static int16_t buf[1000];
    for (unsigned f = 0; f < 140; ++f) {
        prg32_audio_mix_mono(buf, 1000);
        if (f == 64 || f == 65 || f == 69 || f == 70 || f == 139)
            printf("after %u frames: active %d, index %u\n", (f + 1) * 1000,
                   g_prg32_audio.voices[ch].active, (unsigned)(g_prg32_audio.voices[ch].position_fp >> 16));
    }
    return 0;
}
