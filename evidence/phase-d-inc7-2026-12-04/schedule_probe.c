#include "prg32.h"

/* Phase D increment 7 probe: the four ABI 1.11 calls through the firmware's
 * ABI table. Results go to save slot 0, read back over the device protocol.
 *   init:  fill the queue (32 accepted, the 33rd refused), stop_all (clears
 *          it), then queue a note with a duration, a sample, a note
 *          off, and one late note.
 *   frame 90: record the engine clock, the free voices (7: sample 62,
 *          the default wave, loops and keeps its voice), and the loss counters (1 late, 1 refused,
 *          0 dropped). */

typedef struct {
    uint32_t magic;          /* 'SCH7' */
    uint32_t accepted;       /* of 32 calls into an empty queue */
    int32_t refused;         /* the 33rd call */
    int32_t queued[4];       /* note, sample, note off, late note */
    uint32_t clock_at_init;
    uint32_t clock_at_90;
    uint32_t free_at_90;
    uint32_t late;
    uint32_t queue_full;
    uint32_t dropped;
} schedule_probe_record_t;

static schedule_probe_record_t rec;
static uint32_t frames;

void schedule_probe_init(void) {
    rec.magic = 0x37484353u;
    frames = 0;
    uint32_t t = prg32_audio_clock_ms();
    for (uint32_t i = 0; i < PRG32_AUDIO_SCHEDULE_SLOTS; ++i) {
        rec.accepted += prg32_audio_note_at(t + 60000u, (uint8_t)(i % 8u),
                                            PRG32_DEFAULT_INSTRUMENT_ID, 60, 100, 0) == 0;
    }
    rec.refused = prg32_audio_note_at(t + 60000u, 0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 100, 0);
    prg32_audio_stop_all();

    t = prg32_audio_clock_ms();
    rec.clock_at_init = t;
    rec.queued[0] = prg32_audio_note_at(t + 100u, 1, PRG32_DEFAULT_INSTRUMENT_ID, 64, 140, 200);
    rec.queued[1] = prg32_audio_play_sample_at(t + 150u, 62, 120, 1536, -20);
    rec.queued[2] = prg32_audio_note_off_at(t + 400u, 1);
    rec.queued[3] = prg32_audio_note_at(t - 1u, 2, PRG32_DEFAULT_INSTRUMENT_ID, 67, 140, 50);
}

void schedule_probe_update(void) {
    if (++frames == 90u) {
        rec.clock_at_90 = prg32_audio_clock_ms();
        rec.free_at_90 = prg32_audio_free_voices();
        rec.late = prg32_audio_loss_count(PRG32_AUDIO_LOSS_LATE);
        rec.queue_full = prg32_audio_loss_count(PRG32_AUDIO_LOSS_QUEUE_FULL);
        rec.dropped = prg32_audio_loss_count(PRG32_AUDIO_LOSS_DROPPED);
        prg32_save_write(0, 1, &rec, sizeof(rec));
        prg32_audio_stop_all();
    }
}

void schedule_probe_draw(void) {
    prg32_gfx_clear(0);
}
