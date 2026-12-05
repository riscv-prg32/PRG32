#include "prg32.h"

/* Phase D increment 13 probe: the five ABI 1.14 calls through the firmware's
 * ABI table, then a listening loop. The AUDIO block (mix_probe.json) holds
 * instrument 0 (the default wave, volume 255), instrument 1 (a filtered
 * triangle), track 0 (eight notes on channel 0, one tick apart, then a
 * NOTE_OFF) and track 1 (a melody on channel 1 while SET_VOLUME pulses
 * channel 0 between 30 and 255 every 250 ms, looped). Results go to save
 * slot 0, read back over the device protocol or from the saves partition.
 *   1. set_mix_mode: 2 refused, 1 and 0 accepted.
 *   2. The queue: 32 scheduled channel volumes accepted, a 33rd call (a tempo)
 *      refused and counted; stop_all empties it; a pan for the current
 *      millisecond is counted late.
 *   3. Track 0 with a tempo of 240 scheduled 300 ms after the start: the
 *      NOTE_OFF falls at +622 ms instead of +1000 (the golden harness's
 *      hand-worked times: notes at +1 125 250 312 374 436 498 560). The
 *      cartridge sees it at its first frame after that.
 *   4. Listening: track 1 and a looped effect on channel 0 (voice 0), the mix
 *      mode switching every 4 s. Shared: the effect pumps with the track's
 *      SET_VOLUME (finding 9). Per bus: the effect stays steady. The host
 *      sees mix_mode change in /api/runtime. */

typedef struct {
    uint32_t magic;          /* 'MIX3' */
    uint32_t voices;
    int32_t mode_bad;
    int32_t mode_per_bus;
    int32_t mode_shared;
    uint32_t queued;
    int32_t refused;
    uint32_t queue_full;
    uint32_t queued_after_stop;
    uint32_t late;
    int32_t tempo_queued;
    uint32_t note_off_ms;    /* engine ms from play_track to the frame the note is off */
    uint32_t frames_waited;  /* cartridge frames in that time */
    int32_t effect_voice;
} mix_probe_record_t;

static mix_probe_record_t rec;
static uint32_t s_start;
static bool s_music_seen;
static bool s_listening;
static uint32_t s_switch_at;
static uint8_t s_mode;

void mix_probe_init(void) {
    rec.magic = 0x3358494du;
    rec.voices = prg32_audio_voice_count();
    rec.mode_bad = prg32_audio_set_mix_mode(2);
    rec.mode_per_bus = prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_PER_BUS);
    rec.mode_shared = prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_SHARED);

    uint32_t now = prg32_audio_clock_ms();
    for (uint32_t i = 0; i < PRG32_AUDIO_SCHEDULE_SLOTS; ++i) {
        rec.queued += prg32_audio_set_channel_volume_at(now + 5000u, 7, 255) == 0;
    }
    rec.refused = prg32_audio_set_tempo_at(now + 5000u, 100);
    rec.queue_full = prg32_audio_loss_count(PRG32_AUDIO_LOSS_QUEUE_FULL);
    prg32_audio_stop_all();
    /* After stop_all the queue holds nothing: the 32 calls fit again. */
    for (uint32_t i = 0; i < PRG32_AUDIO_SCHEDULE_SLOTS; ++i) {
        rec.queued_after_stop += prg32_audio_set_channel_volume_at(now + 5000u, 7, 255) == 0;
    }
    prg32_audio_stop_all();
    prg32_audio_set_channel_pan_at(prg32_audio_clock_ms(), 7, 0);
    rec.late = prg32_audio_loss_count(PRG32_AUDIO_LOSS_LATE);

    prg32_audio_play_track(0);
    s_start = prg32_audio_clock_ms();
    rec.tempo_queued = prg32_audio_set_tempo_at(s_start + 300u, 240);
}

static void start_listening(void) {
    prg32_audio_set_tempo(120);
    prg32_audio_play_track(1);
    rec.effect_voice = prg32_audio_play_sample(62, 160, 1536);
    s_mode = PRG32_AUDIO_MIX_SHARED;
    s_switch_at = prg32_audio_clock_ms() + 4000u;
    s_listening = true;
}

void mix_probe_update(void) {
    if (!s_listening) {
        rec.frames_waited++;
        uint8_t music = prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC);
        if (music) {
            s_music_seen = true;
        } else if (s_music_seen) {
            rec.note_off_ms = prg32_audio_clock_ms() - s_start;
            prg32_save_write(0, 1, &rec, sizeof(rec));
            start_listening();
        }
        return;
    }
    uint32_t now = prg32_audio_clock_ms();
    if ((int32_t)(now - s_switch_at) >= 0) {
        s_mode = s_mode == PRG32_AUDIO_MIX_SHARED ? PRG32_AUDIO_MIX_PER_BUS
                                                  : PRG32_AUDIO_MIX_SHARED;
        prg32_audio_set_mix_mode(s_mode);
        if (s_mode == PRG32_AUDIO_MIX_PER_BUS) {
            /* The effect's own level, whatever the track's pulse left. */
            prg32_audio_set_channel_volume(0, 160);
        }
        s_switch_at = now + 4000u;
    }
}

void mix_probe_draw(void) {
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "PRG32 MIX PROBE (PHASE D INC 13)", PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
    if (!s_listening) {
        prg32_gfx_text8(8, 40, "TEMPO TEST...", PRG32_COLOR_YELLOW, PRG32_COLOR_BLACK);
    } else if (s_mode == PRG32_AUDIO_MIX_SHARED) {
        prg32_gfx_text8(8, 40, "MIX SHARED", PRG32_COLOR_YELLOW, PRG32_COLOR_BLACK);
        prg32_gfx_text8(8, 52, "THE EFFECT PUMPS WITH THE TRACK", PRG32_COLOR_CYAN, PRG32_COLOR_BLACK);
    } else {
        prg32_gfx_text8(8, 40, "MIX PER BUS", PRG32_COLOR_GREEN, PRG32_COLOR_BLACK);
        prg32_gfx_text8(8, 52, "THE EFFECT STAYS STEADY", PRG32_COLOR_CYAN, PRG32_COLOR_BLACK);
    }
}
