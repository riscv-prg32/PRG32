#include "prg32.h"

/* Phase D increment 6 end-to-end probe: calls the four ABI 1.10 audio
 * entries through the firmware's ABI table and keeps what they return in
 * save slot 0, read back over the device protocol. */

typedef struct {
    uint32_t magic;          /* 'BUS6' */
    uint32_t free_at_start;
    int32_t channels[9];     /* play_sample x 9 */
    uint32_t free_when_full;
    uint32_t stolen;
    uint32_t overridden;
    uint32_t dropped;
    uint32_t unknown_kind;
} busprobe_record_t;

static busprobe_record_t rec;

void busprobe_init(void) {
    rec.magic = 0x36535542u;
    rec.free_at_start = prg32_audio_free_voices();
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_SFX, 128);
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_MUSIC, 200);
    for (int i = 0; i < 9; ++i) {
        rec.channels[i] = prg32_audio_play_sample(62, 120, 1024);
    }
    rec.free_when_full = prg32_audio_free_voices();
    prg32_audio_stop_all();
    prg32_audio_set_channel_bus(3, PRG32_AUDIO_BUS_MUSIC);
    prg32_audio_note_on(3, PRG32_DEFAULT_INSTRUMENT_ID, 60, 120);
    prg32_audio_set_channel_bus(3, PRG32_AUDIO_BUS_SFX);
    prg32_audio_note_on(3, PRG32_DEFAULT_INSTRUMENT_ID, 64, 120);   /* overrides */
    prg32_audio_note_on(5, 30, 60, 120);                             /* dropped */
    rec.stolen = prg32_audio_loss_count(PRG32_AUDIO_LOSS_STOLEN);
    rec.overridden = prg32_audio_loss_count(PRG32_AUDIO_LOSS_OVERRIDDEN);
    rec.dropped = prg32_audio_loss_count(PRG32_AUDIO_LOSS_DROPPED);
    rec.unknown_kind = prg32_audio_loss_count(7);
    prg32_audio_stop_all();
    prg32_save_write(0, 1, &rec, sizeof(rec));
}

void busprobe_update(void) {}

void busprobe_draw(void) {
    prg32_gfx_clear(0);
}
