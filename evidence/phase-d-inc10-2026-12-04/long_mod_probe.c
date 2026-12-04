#include "long_probe_common.h"
#include "long_mod_song.h" /* long_probe_data.py */

/* Phase D increment 10 probe, MOD: sample 1 holds 70000 bytes, which
 * firmware before increment 10 refuses (PRG32_AUDIO_MOD_ERR_SAMPLE). Played
 * at B-3 (period 113, step 93291 / 65536) it stops on frame
 * ceil(70000 x 65536 / 93291) = 49175, 2230.2 engine ms after the start,
 * while the song (64 rows, 7680 ms) still plays. */

void long_mod_probe_init(void) {
    rec.magic = 0x4d474e4cu; /* 'LNGM' */
    start_ms = prg32_audio_clock_ms();
    last_ms = start_ms;
    rec.start = (uint32_t)prg32_audio_mod_play(long_mod_song, sizeof(long_mod_song), 0);
}

void long_mod_probe_update(void) {
    if (done) {
        return;
    }
    uint32_t elapsed = long_tick();
    uint8_t music = prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC);
    if (music > rec.voices) {
        rec.voices = music;
    }
    if (rec.voices > 0 && music == 0) {
        rec.played_ms = elapsed;
        rec.position = prg32_audio_mod_position();
        long_finish();
    } else if (elapsed > LONG_TIMEOUT_MS || (int32_t)rec.start != 0) {
        rec.played_ms = LONG_NOT_SEEN;
        rec.position = prg32_audio_mod_position();
        long_finish();
    }
}

void long_mod_probe_draw(void) {
    long_draw();
}
