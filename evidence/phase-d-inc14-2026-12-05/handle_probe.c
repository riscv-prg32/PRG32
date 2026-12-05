#include "prg32.h"

/* Phase D increment 14 probe: the nine ABI 1.15 calls through the firmware's
 * ABI table, then a listening loop. The AUDIO block (handle_probe.json) holds
 * sample 0 (click.raw, a one-shot click), sample 1 (loop.raw, a looped
 * triangle), instrument 0 (the default wave, volume 255), instrument 1 (a
 * filtered triangle) and track 0 (a looped melody on channel 1). Results go to save
 * slot 0, read back over the device protocol or from the saves partition.
 *   1. A handle: playing, its voice's volume, pan and pitch set, stopped;
 *      then five calls on it refused and counted (stale 5).
 *   2. release_sample of block sample 1 while two voices play it: 2; of one never registered: 0; past the
 *      table: -1. Every voice reserved for the music: a handle start -> -2.
 *   3. The case handles are for: a one-shot click ends, play_sample takes its
 *      voice, and voice_stop(click handle) refuses and leaves the new sound.
 *   4. note_handle(..., 200 ms): the handle stops playing about 200 ms later
 *      (the cartridge sees it at its next frame); an unregistered instrument
 *      returns -1.
 *   5. Listening: the track plays while a looped effect started with a handle
 *      fades out and in by voice_set_volume and sweeps by voice_set_pan; every
 *      6 s it restarts with a new handle, and one call on the old handle adds
 *      1 to stale_handles in /api/runtime. Step 2's play_sample on voice 1
 *      left channel 1, the melody's, at volume 120 (finding 4, the shared mix),
 *      so the loop sets it back to 255 and keeps the effect at most 140: the
 *      first build left the melody about 14 dB under the effect, masked on a
 *      board speaker. */

#define EFFECT_PEAK 140u

typedef struct {
    uint32_t magic;            /* 'HND4' */
    uint32_t voices;
    int32_t handle_positive;   /* 1 */
    int32_t playing_after_start;
    int32_t set_results;       /* set_volume + set_pan + set_pitch: 0 */
    int32_t stop_result;
    int32_t playing_after_stop;
    int32_t stale_results;     /* five calls on the stopped handle: -5 */
    uint32_t stale_count;      /* 5 */
    int32_t release_count;     /* 2 */
    int32_t release_unused;    /* 0 */
    int32_t release_past;      /* -1 */
    int32_t refused;           /* -2 */
    int32_t reuse_same_voice;  /* 1: play_sample took the click's voice */
    int32_t reuse_stop;        /* -1 */
    int32_t reuse_kept;        /* 1: the new sound still plays */
    int32_t note_handle_ok;    /* 1 */
    uint32_t note_end_ms;      /* about 200 */
    int32_t unregistered;      /* -1 */
} handle_probe_record_t;

static handle_probe_record_t rec;
static int s_stage;
static int s_click_handle;
static int s_note_handle;
static uint32_t s_note_start;
static int s_effect;
static int s_old_effect;
static uint32_t s_listen_start;
static uint32_t s_restart_at;

void handle_probe_init(void) {
    rec.magic = 0x34444e48u;
    rec.voices = prg32_audio_voice_count();

    int h = prg32_audio_play_sample_handle(62, 160, 1024, -20);
    rec.handle_positive = h > 0;
    rec.playing_after_start = prg32_audio_voice_playing(h);
    rec.set_results = prg32_audio_voice_set_volume(h, 80) + prg32_audio_voice_set_pan(h, 30) +
                      prg32_audio_voice_set_pitch(h, 1536);
    rec.stop_result = prg32_audio_voice_stop(h);
    rec.playing_after_stop = prg32_audio_voice_playing(h);
    rec.stale_results = prg32_audio_voice_stop(h) + prg32_audio_voice_release(h) +
                        prg32_audio_voice_set_volume(h, 1) + prg32_audio_voice_set_pan(h, 1) +
                        prg32_audio_voice_set_pitch(h, 1);
    rec.stale_count = prg32_audio_loss_count(PRG32_AUDIO_LOSS_STALE);

    prg32_audio_play_sample(1, 120, 1024);
    prg32_audio_play_sample(1, 120, 1536);
    rec.release_count = prg32_audio_release_sample(1);
    rec.release_unused = prg32_audio_release_sample(11);
    rec.release_past = prg32_audio_release_sample(64);

    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_MUSIC, (uint8_t)rec.voices);
    rec.refused = prg32_audio_play_sample_handle(62, 100, 1024, 0);
    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_MUSIC, 0);

    s_click_handle = prg32_audio_play_sample_handle(0, 200, 1024, 0);
    s_stage = 0;
}

static void start_listening(void) {
    prg32_audio_set_channel_volume(1, 255);
    prg32_audio_play_track(0);
    s_effect = prg32_audio_play_sample_handle(62, EFFECT_PEAK, 768, 0);
    s_old_effect = 0;
    s_listen_start = prg32_audio_clock_ms();
    s_restart_at = s_listen_start + 6000u;
    s_stage = 3;
}

void handle_probe_update(void) {
    uint32_t now = prg32_audio_clock_ms();
    if (s_stage == 0) {
        if (prg32_audio_voice_playing(s_click_handle)) {
            return;
        }
        int other = prg32_audio_play_sample(62, 150, 1024);
        rec.reuse_same_voice = other == (s_click_handle & 0xff);
        uint8_t free_before = prg32_audio_free_voices();
        rec.reuse_stop = prg32_audio_voice_stop(s_click_handle);
        rec.reuse_kept = prg32_audio_free_voices() == free_before;
        prg32_audio_stop_channel(other);
        s_note_handle = prg32_audio_note_handle(2, PRG32_DEFAULT_INSTRUMENT_ID, 67, 150, 200);
        s_note_start = now;
        rec.note_handle_ok = s_note_handle > 0;
        rec.unregistered = prg32_audio_note_handle(3, 20, 60, 100, 50);
        s_stage = 1;
        return;
    }
    if (s_stage == 1) {
        if (prg32_audio_voice_playing(s_note_handle)) {
            return;
        }
        rec.note_end_ms = now - s_note_start;
        prg32_save_write(0, 1, &rec, sizeof(rec));
        start_listening();
        return;
    }
    /* Listening: a 3 s fade out and in, a pan sweep, a restart every 6 s. */
    uint32_t t = (now - s_listen_start) % 6000u;
    uint32_t level = t < 3000u ? EFFECT_PEAK - t * EFFECT_PEAK / 3000u
                               : (t - 3000u) * EFFECT_PEAK / 3000u;
    prg32_audio_voice_set_volume(s_effect, (uint8_t)level);
    prg32_audio_voice_set_pan(s_effect, (int8_t)((int)(t * 127u / 6000u) - 64));
    if ((int32_t)(now - s_restart_at) >= 0) {
        s_old_effect = s_effect;
        prg32_audio_voice_stop(s_effect);
        s_effect = prg32_audio_play_sample_handle(62, EFFECT_PEAK, 768, 0);
        prg32_audio_voice_set_volume(s_old_effect, 0); /* stale: counted once */
        s_restart_at = now + 6000u;
    }
}

void handle_probe_draw(void) {
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "PRG32 HANDLE PROBE (PHASE D INC 14)", PRG32_COLOR_WHITE,
                    PRG32_COLOR_BLACK);
    if (s_stage < 3) {
        prg32_gfx_text8(8, 40, "CHECKS...", PRG32_COLOR_YELLOW, PRG32_COLOR_BLACK);
    } else {
        prg32_gfx_text8(8, 40, "THE EFFECT FADES BY ITS HANDLE", PRG32_COLOR_GREEN,
                        PRG32_COLOR_BLACK);
        prg32_gfx_text8(8, 52, "THE MELODY STAYS STEADY", PRG32_COLOR_CYAN, PRG32_COLOR_BLACK);
    }
}
