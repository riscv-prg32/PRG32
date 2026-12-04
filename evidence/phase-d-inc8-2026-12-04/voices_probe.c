#include "prg32.h"

/* Phase D increment 8 probe: the three ABI 1.12 calls through the firmware's
 * ABI table, then every voice playing for the host to count underruns.
 * Results go to save slot 0, read back over the device protocol.
 *   1. voice_count; reserve on bus 2 and a reserve past the voices refused.
 *   2. Every channel playing music (moved to the music bus), then an SFX
 *      reserve of 2: play_sample x3 takes voices 0 and 1 from the music and
 *      then replaces its own voice 0; a music note on channel 0 is refused.
 *   3. Stress: every voice plays a filtered pulse note (instrument 1 of the
 *      AUDIO block, voices_probe.json) until the cartridge is replaced; the
 *      host reads /api/runtime meanwhile. */

typedef struct {
    uint32_t magic;          /* 'VOX8' */
    uint32_t voices;
    int32_t reserve_bad_bus;
    int32_t reserve_too_many;
    uint32_t music_full;
    int32_t reserve_ok;
    int32_t sfx[3];
    uint32_t music_after;
    uint32_t sfx_after;
    uint32_t stolen;
    uint32_t reserved;
    uint32_t stress_voices;
} voices_probe_record_t;

static voices_probe_record_t rec;

void voices_probe_init(void) {
    rec.magic = 0x38584f56u;
    rec.voices = prg32_audio_voice_count();
    rec.reserve_bad_bus = prg32_audio_reserve_voices(2, 1);
    rec.reserve_too_many = prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, (uint8_t)(rec.voices + 1u));

    for (uint8_t c = 0; c < rec.voices; ++c) {
        prg32_audio_set_channel_bus(c, PRG32_AUDIO_BUS_MUSIC);
        prg32_audio_note_on(c, PRG32_DEFAULT_INSTRUMENT_ID, (uint8_t)(48 + c % 24u), 20);
    }
    rec.music_full = prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC);
    rec.reserve_ok = prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 2);
    for (int i = 0; i < 3; ++i) {
        rec.sfx[i] = prg32_audio_play_sample(62, 20, 1024);
    }
    prg32_audio_note_on(0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 20);
    rec.music_after = prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC);
    rec.sfx_after = prg32_audio_bus_voices(PRG32_AUDIO_BUS_SFX);
    rec.stolen = prg32_audio_loss_count(PRG32_AUDIO_LOSS_STOLEN);
    rec.reserved = prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED);

    prg32_audio_stop_all();
    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 0);
    /* Instrument 1 of voices_probe.json: PRG32_AUDIO_SYNTH_PULSE(6, 10, 1). */
    for (uint8_t c = 0; c < rec.voices; ++c) {
        prg32_audio_note_on(c, 1, (uint8_t)(36 + (c * 7u) % 36u), 14);
    }
    rec.stress_voices = rec.voices - prg32_audio_free_voices();
    prg32_save_write(0, 1, &rec, sizeof(rec));
}

void voices_probe_update(void) {}

void voices_probe_draw(void) {
    prg32_gfx_clear(0);
}
