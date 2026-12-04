#include "long_probe_common.h"

/* Phase D increment 10 probe, AUD0: sample 0 of the AUDIO block holds 70000
 * frames. One-shot at the base pitch it stops on frame 70000, 3174.6 engine
 * ms after the start; firmware with 16.16 positions in 32 bits wraps it to
 * its start after frame 65535 and never stops it (finding 10). */

void long_aud_probe_init(void) {
    rec.magic = 0x41474e4cu; /* 'LNGA' */
    start_ms = prg32_audio_clock_ms();
    last_ms = start_ms;
    rec.start = (uint32_t)prg32_audio_play_sample(0, 255, 1024);
    rec.voices = prg32_audio_bus_voices(PRG32_AUDIO_BUS_SFX);
}

void long_aud_probe_update(void) {
    if (done) {
        return;
    }
    uint32_t elapsed = long_tick();
    if (prg32_audio_bus_voices(PRG32_AUDIO_BUS_SFX) == 0) {
        rec.played_ms = elapsed;
        long_finish();
    } else if (elapsed > LONG_TIMEOUT_MS) {
        rec.played_ms = LONG_NOT_SEEN;
        long_finish();
    }
}

void long_aud_probe_draw(void) {
    long_draw();
}
