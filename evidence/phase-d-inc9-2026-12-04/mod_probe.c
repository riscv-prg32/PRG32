#include "prg32.h"
#include "mod_probe_song.h" /* demo.mod, the golden harness's demo module */

/* Phase D increment 9 probe: the three ABI 1.13 calls through the firmware's
 * ABI table. Results go to save slot 0 (read over the device protocol where
 * the board has it); the host also follows mod_position in /api/runtime.
 *   1. A module cut to 1000 bytes (-2, format) and to 2000 bytes (-3,
 *      truncated); no module playing.
 *   2. Under an SFX reserve of 6: the module's voices on the music bus and
 *      the refusals counted (2 and 2 with 8 voices, 4 and 0 with 32).
 *   3. The demo song once: 4 music voices; the engine milliseconds from the
 *      play to the frame the cartridge sees it stopped (the song ends at
 *      engine ms 10599 in the golden harness, so 10599 plus at most one
 *      cartridge frame).
 *   4. Then the song again with the loop flag until the cartridge is
 *      replaced: the listening sample, and the window in which the host
 *      counts underruns. */

typedef struct {
    uint32_t magic;          /* 'MOD9' */
    uint32_t voices;
    int32_t cut_1000;
    int32_t cut_2000;
    uint32_t position_idle;
    int32_t play_reserved;
    uint32_t music_reserved;
    uint32_t refused_reserved;
    int32_t play;
    uint32_t music;
    uint32_t position_start;
    uint32_t start_ms;
    uint32_t played_ms;
    uint32_t stolen;
    uint32_t overridden;
    uint32_t dropped;
    int32_t replay;
} mod_probe_record_t;

static mod_probe_record_t rec;
static bool done;

void mod_probe_init(void) {
    rec.magic = 0x39444f4du;
    rec.voices = prg32_audio_voice_count();
    rec.cut_1000 = prg32_audio_mod_play(mod_song, 1000, 0);
    rec.cut_2000 = prg32_audio_mod_play(mod_song, 2000, 0);
    rec.position_idle = prg32_audio_mod_position();

    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 6);
    rec.play_reserved = prg32_audio_mod_play(mod_song, sizeof(mod_song), 0);
    rec.music_reserved = prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC);
    rec.refused_reserved = prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED);
    prg32_audio_mod_stop();
    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 0);

    rec.play = prg32_audio_mod_play(mod_song, sizeof(mod_song), 0);
    rec.start_ms = prg32_audio_clock_ms();
    rec.music = prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC);
    rec.position_start = prg32_audio_mod_position();
}

void mod_probe_update(void) {
    if (done || prg32_audio_mod_position() != PRG32_AUDIO_MOD_STOPPED) {
        return;
    }
    done = true;
    rec.played_ms = prg32_audio_clock_ms() - rec.start_ms;
    rec.stolen = prg32_audio_loss_count(PRG32_AUDIO_LOSS_STOLEN);
    rec.overridden = prg32_audio_loss_count(PRG32_AUDIO_LOSS_OVERRIDDEN);
    rec.dropped = prg32_audio_loss_count(PRG32_AUDIO_LOSS_DROPPED);
    rec.replay = prg32_audio_mod_play(mod_song, sizeof(mod_song), PRG32_AUDIO_MOD_LOOP);
    prg32_save_write(0, 1, &rec, sizeof(rec));
}

void mod_probe_draw(void) {
    prg32_gfx_clear(0);
}
