/* Audio self-test scenarios (Phase D increments 15 and 16, prg32_audio_selftest.h).
 *
 * Every scenario the host harness and the firmware both render: the six
 * legacy-engine scenarios that need no input file (increment 15: default
 * instrument notes, PCM samples, every synth waveform, voice allocation,
 * every tracker command, sample edges), and since increment 16 the PCM of
 * the features added since then (16-bit samples, buses, scheduled calls,
 * voice reserves, the per-bus mix with scheduled mix calls, voice handles,
 * the two MOD songs, 32 voices on a 32-voice build), the Bach demo and
 * Blackjack AUD0 tracks, the boards' 128-frame cadence, and the output stage
 * at the ESP32-P4's 16 and 48 kHz. Each was moved here unchanged from
 * tests/golden/harness_audio.c, which writes their PCM to the golden files
 * and keeps its own checks around them; the firmware hashes the PCM on the
 * board (docs/software/audio_engine.md#board-pcm-self-test).
 * Platform-independent: no FreeRTOS, no ESP-IDF. */
#include "audio_internal.h"
#include "prg32_audio_selftest.h"
#include "prg32_audio_stats.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* One output being rendered. */
typedef struct {
    const prg32_audio_selftest_sink_t *sink;
    const prg32_audio_selftest_data_t *data;
    int16_t *buffer;          /* PRG32_AUDIO_SELFTEST_FRAMES x 2 samples */
    prg32_audio_mode_t mode;
    const char *mode_name;    /* "mono" or "stereo" */
    uint32_t piece;           /* frames per prg32_audio_render() call */
    bool log;                 /* write the trace */
} selftest_t;

static size_t channels_of(const selftest_t *t) {
    return t->mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
}

/* The golden reference engine: `rate` (the engine rate, or an output rate
 * that the output stage resamples to), `voices` voices, master volume 96, no
 * output pins, the default instruments registered. */
static void engine_start_with(prg32_audio_mode_t mode, uint32_t rate, uint8_t voices) {
    prg32_audio_config_t config = {
        .sample_rate = rate,
        .mode = mode,
        .max_voices = voices,
        .gpio_bclk = -1,
        .gpio_lrclk = -1,
        .gpio_data = -1,
        .gpio_sd = -1,
    };
    prg32_audio_engine_reset(&config, PRG32_AUDIO_SELFTEST_MASTER_VOLUME);
    g_prg32_audio.initialized = true;
    prg32_audio_restore_defaults();
}

static void engine_start(prg32_audio_mode_t mode) {
    engine_start_with(mode, PRG32_AUDIO_ENGINE_RATE, PRG32_AUDIO_SELFTEST_VOICES);
}

/* `frames` frames through prg32_audio_render(), the step every audio task
 * runs, in calls of at most t->piece frames. */
static void render_frames(const selftest_t *t, uint32_t frames) {
    while (frames > 0u) {
        uint32_t run = frames < t->piece ? frames : t->piece;
        prg32_audio_render(t->buffer, run);
        t->sink->pcm(t->sink->ctx, t->buffer, run * channels_of(t));
        frames -= run;
    }
}

/* PRG32_AUDIO_SELFTEST_FRAMES buffers, which the logical clock counts as
 * 20 ms each. */
static void render(const selftest_t *t, unsigned buffers) {
    render_frames(t, (uint32_t)buffers * PRG32_AUDIO_SELFTEST_FRAMES);
}

static void trace(const selftest_t *t, const char *format, ...) {
    if (!t->log) {
        return;
    }
    char text[256];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    t->sink->log(t->sink->ctx, text);
}

static void trace_voices(const selftest_t *t, const char *label) {
    if (!t->log) {
        return;
    }
    char text[256];
    size_t used = (size_t)snprintf(text, sizeof(text), "%s voices active:", label);
    for (uint8_t ch = 0; ch < g_prg32_audio.max_voices && used < sizeof(text); ++ch) {
        used += (size_t)snprintf(text + used, sizeof(text) - used, " %d",
                                 g_prg32_audio.voices[ch].active ? 1 : 0);
    }
    if (used < sizeof(text)) {
        snprintf(text + used, sizeof(text) - used, "\n");
    }
    t->sink->log(t->sink->ctx, text);
}

/* ---- Legacy engine (increment 15) ---------------------------------------- */

/* Default instrument (sample 62) through note_on, note_on_pan, and note_off,
 * which runs the release phase. */
static int scenario_default_notes(const selftest_t *t) {
    prg32_audio_note_on(0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200);
    prg32_audio_note_on_pan(1, 31, 67, 180, -40);
    render(t, 25);
    prg32_audio_note_off(0);
    prg32_audio_note_off(1);
    render(t, 15);
    return PRG32_AUDIO_SELFTEST_OK;
}

/* PCM sample playback with pitch, pan, channel volume, and a timed note. */
static int scenario_samples(const selftest_t *t) {
    prg32_audio_play_sample(62, 255, PRG32_AUDIO_PITCH_BASE * 2u);
    prg32_audio_play_sample_pan(62, 128, PRG32_AUDIO_PITCH_BASE / 2u, 63);
    prg32_audio_note(4, PRG32_DEFAULT_INSTRUMENT_ID, 72, 255, 150);
    prg32_audio_set_channel_volume(4, 100);
    render(t, 20);
    prg32_audio_stop_all();
    render(t, 2);
    return PRG32_AUDIO_SELFTEST_OK;
}

/* Every procedural waveform, the filter's cutoff and resonance extremes, all
 * ADSR stages including zero attack and zero release, a release during the
 * attack, a retrigger, and MIDI notes 0 and 127. */
static int scenario_synth(const selftest_t *t) {
    static const prg32_instrument_desc_t instruments[] = {
        {PRG32_AUDIO_SYNTH_TRI(15, 0), 220, 0, 0, 0, 255, 10},
        {PRG32_AUDIO_SYNTH_SAW(8, 3), 200, -30, 20, 40, 128, 60},
        {PRG32_AUDIO_SYNTH_PULSE(2, 12, 1), 180, 30, 2, 10, 200, 30},
        {PRG32_AUDIO_SYNTH_PULSE(14, 4, 2), 160, 0, 60, 80, 64, 90},
        {PRG32_AUDIO_SYNTH_NOISE(10, 0), 200, 10, 1, 120, 0, 20},
        {PRG32_AUDIO_SYNTH_TRI(0, 3), 255, 63, 0, 0, 255, 0},
    };
    for (uint16_t i = 0; i < 6; ++i) {
        int result = prg32_audio_register_instrument((uint16_t)(i + 1u), &instruments[i]);
        trace(t, "synth register_instrument(%u, 0x%04x) = %d\n", i + 1u,
              instruments[i].sample_id, result);
    }
    prg32_instrument_desc_t bad = instruments[0];
    int bad_id = prg32_audio_register_instrument(PRG32_AUDIO_MAX_INSTRUMENTS, &bad);
    bad.sample_id = PRG32_AUDIO_MAX_SAMPLES;
    int bad_sample = prg32_audio_register_instrument(7, &bad);
    trace(t, "synth register_instrument(32, tri) = %d\n", bad_id);
    trace(t, "synth register_instrument(7, sample 64) = %d\n", bad_sample);
    prg32_audio_note_on(1, 1, 60, 255);
    prg32_audio_note_on_pan(2, 2, 36, 200, -64);
    prg32_audio_note_on(3, 3, 96, 180);
    prg32_audio_note_on(4, 4, 72, 160);
    prg32_audio_note_on(5, 5, 48, 255);
    prg32_audio_note_on(6, 6, 127, 255);
    prg32_audio_note_on(7, 1, 0, 0);
    render(t, 2);
    prg32_audio_note_off(2);   /* still in its 20-byte attack */
    prg32_audio_note_off(6);   /* zero release: stops at once */
    trace_voices(t, "synth after release in attack and zero release");
    render(t, 10);
    prg32_audio_note_on(3, 3, 84, 255); /* retrigger a playing channel */
    render(t, 20);
    for (uint8_t ch = 1; ch < 8; ++ch) {
        prg32_audio_note_off(ch);
    }
    render(t, 60);
    trace_voices(t, "synth 1.2 s after note_off");
    return PRG32_AUDIO_SELFTEST_OK;
}

/* Voice allocation: eight samples fill every voice, a ninth takes voice 0;
 * full master volume clips; a note on a channel past the voices is dropped;
 * prg32_audio_note() with an unregistered instrument still times out the
 * note already on its channel. */
static int scenario_voices(const selftest_t *t) {
    prg32_audio_set_master_volume(255);
    for (int i = 0; i < 9; ++i) {
        int channel = prg32_audio_play_sample_pan(
            62, 255, (uint16_t)(PRG32_AUDIO_PITCH_BASE * (1u + (unsigned)i % 3u)),
            (int8_t)(i * 16 - 64));
        trace(t, "voices play_sample #%d -> channel %d\n", i, channel);
    }
    render(t, 10);
    prg32_audio_stop_channel(3);
    int reused = prg32_audio_play_sample(62, 255, PRG32_AUDIO_PITCH_BASE);
    int missing = prg32_audio_play_sample(5, 255, PRG32_AUDIO_PITCH_BASE);
    trace(t, "voices after stop_channel(3): play_sample -> channel %d\n", reused);
    trace(t, "voices play_sample(unregistered 5) -> %d\n", missing);
    prg32_audio_stop_all();
    prg32_audio_set_master_volume(PRG32_AUDIO_SELFTEST_MASTER_VOLUME);
    prg32_audio_note_on(8, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200);
    prg32_audio_note_on(2, PRG32_DEFAULT_INSTRUMENT_ID, 64, 200);
    prg32_audio_note(2, 9, 60, 200, 100);
    trace_voices(t, "voices note_on(8) dropped, note(2, unregistered 9)");
    render(t, 10);
    trace_voices(t, "voices 200 ms later");
    return PRG32_AUDIO_SELFTEST_OK;
}

/* Every tracker command in one hand-made track: tempo (also 0 and a value
 * below the 30 BPM limit), channel volume and pan, a channel number past the
 * voices, note off, sample playback, an unknown command, and a JUMP back. */
static int scenario_tracker(const selftest_t *t) {
    static const prg32_audio_event_t commands[] = {
        {0, PRG32_AUDIO_CMD_SET_TEMPO, 200, 0},
        {0, PRG32_AUDIO_CMD_SET_VOLUME, 1, 180},
        {0, PRG32_AUDIO_CMD_SET_PAN, 1, 0xc0},
        {2, PRG32_AUDIO_CMD_NOTE_ON, 1, 64},
        {0, PRG32_AUDIO_CMD_NOTE_ON, 9, 67},
        {3, PRG32_AUDIO_CMD_NOTE_OFF, 1, 0},
        {1, PRG32_AUDIO_CMD_PLAY_SAMPLE, 62, 200},
        {2, PRG32_AUDIO_CMD_SET_TEMPO, 0, 0},
        {1, PRG32_AUDIO_CMD_SET_TEMPO, 10, 0},
        {1, PRG32_AUDIO_CMD_SET_TEMPO, 255, 0},
        {0, 99, 0, 0},
        {1, PRG32_AUDIO_CMD_JUMP, 3, 0},
    };
    static const prg32_audio_event_t jump_self[] = {
        {0, PRG32_AUDIO_CMD_JUMP, 0, 0},
    };
    static const prg32_audio_event_t jump_out[] = {
        {1, PRG32_AUDIO_CMD_NOTE_ON, 0, 60},
        {0, PRG32_AUDIO_CMD_JUMP, 9, 0},
    };
    static const prg32_audio_event_t ends[] = {
        {1, PRG32_AUDIO_CMD_NOTE_ON, 0, 72},
        {0, PRG32_AUDIO_CMD_END, 0, 0},
        {0, PRG32_AUDIO_CMD_NOTE_ON, 0, 48},
    };
    const prg32_instrument_desc_t lead = {
        PRG32_AUDIO_SYNTH_PULSE(8, 10, 1), 200, 0, 3, 20, 180, 15,
    };
    prg32_audio_register_instrument(1, &lead);
    int registered = prg32_audio_register_track(0, commands,
                                                sizeof(commands) / sizeof(commands[0]));
    prg32_audio_register_track(1, jump_self, 1);
    prg32_audio_register_track(2, jump_out, 2);
    prg32_audio_register_track(3, ends, 3);
    int empty = prg32_audio_register_track(4, commands, 0);
    int past = prg32_audio_register_track(PRG32_AUDIO_MAX_TRACKS, commands, 1);
    trace(t, "tracker register_track(0, 12 events) = %d, (4, 0 events) = %d, "
          "(16) = %d\n", registered, empty, past);
    prg32_audio_play_track(5);                     /* not present: ignored */
    prg32_audio_play_track(PRG32_AUDIO_MAX_TRACKS); /* out of range: ignored */
    trace(t, "tracker play_track(5), play_track(16): active %d\n",
          g_prg32_audio.tracker.active ? 1 : 0);
    prg32_audio_play_track(0);
    for (int block = 0; block < 10; ++block) {
        render(t, 20);
        trace(t, "tracker %d ms: active %d index %u tempo %u volume[1] %u "
              "pan[1] %d\n", (block + 1) * 400,
              g_prg32_audio.tracker.active ? 1 : 0,
              (unsigned)g_prg32_audio.tracker.event_index,
              g_prg32_audio.tracker.tempo_bpm,
              g_prg32_audio.channel_volume[1], g_prg32_audio.channel_pan[1]);
    }
    prg32_audio_stop_track();
    prg32_audio_stop_all();

    /* A delta-0 JUMP to itself never waits: each step runs at most 256 events
     * and the next step resumes. */
    prg32_audio_play_track(1);
    render(t, 3);
    trace(t, "tracker jump to itself, 3 buffers: active %d index %u\n",
          g_prg32_audio.tracker.active ? 1 : 0,
          (unsigned)g_prg32_audio.tracker.event_index);
    prg32_audio_play_track(2);
    render(t, 10);
    trace(t, "tracker jump past the end: active %d index %u\n",
          g_prg32_audio.tracker.active ? 1 : 0,
          (unsigned)g_prg32_audio.tracker.event_index);
    prg32_audio_stop_all();
    prg32_audio_play_track(3);
    render(t, 10);
    trace(t, "tracker END: active %d index %u\n",
          g_prg32_audio.tracker.active ? 1 : 0,
          (unsigned)g_prg32_audio.tracker.event_index);
    trace_voices(t, "tracker END");
    return PRG32_AUDIO_SELFTEST_OK;
}

/* PCM sample edges: a one-shot sample at the highest pitch, a loop inside a
 * sample at pitch 0 (read as the base pitch), pan extremes, and a PCM
 * instrument whose base note is 72 played at notes 12 and 127, with volume 0
 * (the instrument's default) and centre pan (the instrument's default). */
static int scenario_sample_edges(const selftest_t *t) {
    static const uint8_t one_shot[] = {0, 64, 128, 192, 255};
    static const uint8_t ramp[16] = {
        128, 144, 160, 176, 192, 208, 224, 240, 255, 224, 192, 160, 128, 96, 64, 32,
    };
    const prg32_instrument_desc_t pcm = {1, 100, 20, 0, 0, 255, 0};
    int results[7];
    results[0] = prg32_audio_register_sample(0, one_shot, sizeof(one_shot), 0, 0, 0, 0);
    results[1] = prg32_audio_register_sample(1, ramp, sizeof(ramp), 72,
                                             PRG32_AUDIO_SAMPLE_LOOP, 4, 16);
    results[2] = prg32_audio_register_sample(2, ramp, sizeof(ramp), 60,
                                             PRG32_AUDIO_SAMPLE_LOOP, 4, 17);
    results[3] = prg32_audio_register_sample(2, ramp, sizeof(ramp), 60,
                                             PRG32_AUDIO_SAMPLE_LOOP, 8, 8);
    results[4] = prg32_audio_register_sample(2, ramp, 0, 60, 0, 0, 0);
    results[5] = prg32_audio_register_sample(PRG32_AUDIO_MAX_SAMPLES, ramp,
                                             sizeof(ramp), 60, 0, 0, 0);
    results[6] = prg32_audio_register_instrument(2, &pcm);
    trace(t, "sample_edges register: one-shot %d, loop 4..16 %d, loop end past "
          "length %d, empty loop %d, length 0 %d, id 64 %d, instrument %d\n",
          results[0], results[1], results[2], results[3], results[4],
          results[5], results[6]);
    int a = prg32_audio_play_sample(0, 255, 65535);
    int b = prg32_audio_play_sample(1, 255, 0);
    int c = prg32_audio_play_sample_pan(1, 128, 300, -64);
    int d = prg32_audio_play_sample_pan(1, 128, 300, 127); /* clamped to 63 */
    prg32_audio_note_on(5, 2, 12, 0);
    prg32_audio_note_on(6, 2, 127, 255);
    trace(t, "sample_edges play_sample channels %d %d %d %d; voice 5 volume %u "
          "pan %d; voice 3 pan %d\n", a, b, c, d, g_prg32_audio.voices[5].volume,
          g_prg32_audio.voices[5].pan, g_prg32_audio.voices[3].pan);
    render(t, 1);
    trace_voices(t, "sample_edges after 20 ms");
    render(t, 9);
    prg32_audio_note_off(5); /* PCM: stops at once, no release */
    render(t, 5);
    trace_voices(t, "sample_edges after note_off(5)");
    return PRG32_AUDIO_SELFTEST_OK;
}

/* ---- 16-bit samples, buses, scheduled calls, reserves (increments 5-8) --- */

/* 64 signed 16-bit samples, little-endian: a ramp that reaches both limits. */
static uint8_t s_pcm16_ramp[64 * 2];
static bool s_pcm16_ready;

const uint8_t *prg32_audio_selftest_pcm16_ramp(void) {
    if (!s_pcm16_ready) {
        for (int i = 0; i < 64; ++i) {
            int32_t v = i < 32 ? -32768 + i * 2114 : 32767 - (i - 32) * 2114;
            if (i == 0) {
                v = -32768;
            } else if (i == 32) {
                v = 32767;
            }
            uint16_t raw = (uint16_t)(int16_t)v;
            s_pcm16_ramp[i * 2] = (uint8_t)(raw & 0xff);
            s_pcm16_ramp[i * 2 + 1] = (uint8_t)(raw >> 8);
        }
        s_pcm16_ready = true;
    }
    return s_pcm16_ramp;
}

/* Four voices: 16-bit nearest, 16-bit looped and interpolated, 8-bit looped
 * and interpolated, and 16-bit one-shot interpolated (increment 5). */
static int scenario_pcm16(const selftest_t *t) {
    static const uint8_t ramp8[16] = {
        128, 144, 160, 176, 192, 208, 224, 240, 255, 224, 192, 160, 128, 96, 64, 32,
    };
    const uint8_t *ramp16 = prg32_audio_selftest_pcm16_ramp();
    const uint8_t pcm16 = PRG32_AUDIO_SAMPLE_PCM16;
    const uint8_t interp = PRG32_AUDIO_SAMPLE_INTERPOLATE;
    const uint8_t loop = PRG32_AUDIO_SAMPLE_LOOP;
    int r0 = prg32_audio_register_sample(0, ramp16, 64, 60, pcm16, 0, 0);
    int r1 = prg32_audio_register_sample(1, ramp16, 64, 60, pcm16 | interp | loop, 8, 64);
    int r2 = prg32_audio_register_sample(2, ramp8, sizeof(ramp8), 60, interp | loop, 4, 16);
    int r3 = prg32_audio_register_sample(3, ramp16, 64, 60, pcm16 | interp, 0, 0);
    trace(t, "register: 16-bit %d, 16-bit looped interpolated %d, 8-bit looped "
          "interpolated %d, 16-bit one-shot interpolated %d\n", r0, r1, r2, r3);
    prg32_audio_play_sample(0, 255, PRG32_AUDIO_PITCH_BASE);
    prg32_audio_play_sample_pan(1, 200, 1536, -40);
    prg32_audio_play_sample_pan(2, 180, 700, 50);
    prg32_audio_play_sample(3, 255, 300);
    render(t, 20);
    prg32_audio_stop_all();
    render(t, 2);
    return PRG32_AUDIO_SELFTEST_OK;
}

/* Music from the tracker and SFX from cartridge calls, then the two bus
 * volumes changed while both play (increment 6). */
static int scenario_buses(const selftest_t *t) {
    static const prg32_audio_event_t music[] = {
        {0, PRG32_AUDIO_CMD_SET_TEMPO, 180, 0},
        {0, PRG32_AUDIO_CMD_NOTE_ON, 1, 60},
        {0, PRG32_AUDIO_CMD_NOTE_ON, 2, 64},
        {2, PRG32_AUDIO_CMD_NOTE_ON, 1, 67},
        {2, PRG32_AUDIO_CMD_NOTE_ON, 2, 72},
        {2, PRG32_AUDIO_CMD_JUMP, 1, 0},
    };
    const prg32_instrument_desc_t square = {PRG32_AUDIO_SYNTH_PULSE(8, 12, 0), 160, -20, 1, 20, 160, 20};
    const prg32_instrument_desc_t tri = {PRG32_AUDIO_SYNTH_TRI(14, 0), 200, 20, 1, 10, 220, 20};
    prg32_audio_register_instrument(1, &square);
    prg32_audio_register_instrument(2, &tri);
    prg32_audio_register_sample(0, prg32_audio_selftest_pcm16_ramp(), 64, 60,
                                PRG32_AUDIO_SAMPLE_PCM16 | PRG32_AUDIO_SAMPLE_LOOP, 0, 64);
    prg32_audio_register_track(0, music, sizeof(music) / sizeof(music[0]));
    prg32_audio_play_track(0);
    prg32_audio_play_sample_pan(0, 180, 2048, -30);
    render(t, 10);
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_MUSIC, 96);
    render(t, 10);
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_SFX, 40);
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_MUSIC, 255);
    render(t, 10);
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_SFX, 0);
    render(t, 10);
    prg32_audio_stop_track();
    prg32_audio_stop_all();
    return PRG32_AUDIO_SELFTEST_OK;
}

/* A pattern of 24 calls queued 300 frames in (increment 7): notes with and
 * without a duration, a note off, samples with pan, two calls in the same
 * millisecond on one channel, and calls queued out of time order; 2 s. */
static int scenario_schedule(const selftest_t *t) {
    static const prg32_instrument_desc_t pluck = {
        PRG32_AUDIO_SYNTH_PULSE(6, 11, 1), 190, -10, 1, 30, 120, 25,
    };
    static const uint8_t melody[8] = {60, 64, 67, 72, 71, 67, 64, 62};
    render_frames(t, 300);
    uint32_t now = prg32_audio_clock_ms();
    prg32_audio_register_instrument(1, &pluck);
    prg32_audio_register_sample(0, prg32_audio_selftest_pcm16_ramp(), 64, 60,
                                PRG32_AUDIO_SAMPLE_PCM16 | PRG32_AUDIO_SAMPLE_LOOP, 0, 64);
    for (uint32_t i = 0; i < 8; ++i) {
        prg32_audio_note_at(now + 7u + i * 113u, 1, 1, melody[i], 200, 90);
    }
    for (uint32_t i = 0; i < 6; ++i) {
        prg32_audio_play_sample_at(now + 50u + i * 151u, 0, 150, (uint16_t)(1024u + i * 256u),
                                   (int8_t)(i * 20 - 50));
    }
    prg32_audio_note_at(now + 400u, 2, PRG32_DEFAULT_INSTRUMENT_ID, 48, 220, 0);
    prg32_audio_note_off_at(now + 777u, 2);
    prg32_audio_note_at(now + 333u, 3, 1, 55, 180, 0);   /* same ms, same channel: */
    prg32_audio_note_at(now + 333u, 3, 1, 79, 180, 200); /* the later call wins */
    prg32_audio_note_at(now + 900u, 4, 1, 84, 160, 50);  /* queued before ... */
    prg32_audio_note_at(now + 600u, 4, 1, 36, 160, 50);  /* ... an earlier one */
    prg32_audio_play_sample_at(now + 1u, 0, 120, 2048, 0);
    prg32_audio_note_at(now + 1u, 5, 1, 66, 150, 30);
    prg32_audio_note_at(now + 1200u, 6, 9, 60, 200, 0);  /* unregistered: dropped */
    prg32_audio_note_at(now + 1300u, 1, 1, 60, 200, 300);
    render_frames(t, 2u * PRG32_AUDIO_ENGINE_RATE - 300u);
    return PRG32_AUDIO_SELFTEST_OK;
}

/* Music on a track, effects from the cartridge with two voices reserved
 * (increment 8). */
static int scenario_reserve(const selftest_t *t) {
    static const prg32_audio_event_t music[] = {
        {0, PRG32_AUDIO_CMD_SET_TEMPO, 200, 0},
        {0, PRG32_AUDIO_CMD_NOTE_ON, 0, 48},
        {0, PRG32_AUDIO_CMD_NOTE_ON, 1, 55},
        {0, PRG32_AUDIO_CMD_NOTE_ON, 2, 60},
        {0, PRG32_AUDIO_CMD_NOTE_ON, 3, 64},
        {0, PRG32_AUDIO_CMD_NOTE_ON, 4, 67},
        {0, PRG32_AUDIO_CMD_NOTE_ON, 5, 72},
        {0, PRG32_AUDIO_CMD_NOTE_ON, 6, 76},
        {0, PRG32_AUDIO_CMD_NOTE_ON, 7, 79},
        {2, PRG32_AUDIO_CMD_NOTE_OFF, 1, 0},
        {2, PRG32_AUDIO_CMD_JUMP, 1, 0},
    };
    for (uint8_t i = 1; i < 8; ++i) {
        prg32_audio_register_instrument(i, &g_prg32_audio.instruments[PRG32_DEFAULT_INSTRUMENT_ID].desc);
    }
    prg32_audio_register_sample(0, prg32_audio_selftest_pcm16_ramp(), 64, 60,
                                PRG32_AUDIO_SAMPLE_PCM16 | PRG32_AUDIO_SAMPLE_LOOP, 0, 64);
    prg32_audio_register_track(0, music, sizeof(music) / sizeof(music[0]));
    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 2);
    prg32_audio_play_track(0);
    render(t, 5);
    prg32_audio_play_sample_pan(0, 200, 2048, -40);
    render(t, 5);
    prg32_audio_play_sample_pan(0, 200, 3072, 40);
    render(t, 10);
    prg32_audio_stop_track();
    prg32_audio_stop_all();
    return PRG32_AUDIO_SELFTEST_OK;
}

/* ---- Per-bus mix and voice handles (increments 13 and 14) ---------------- */

/* The track of the mix pattern and the handle pattern. */
static const prg32_audio_event_t k_pattern_track[] = {
    {0, PRG32_AUDIO_CMD_NOTE_ON, 0, 60},
    {0, PRG32_AUDIO_CMD_NOTE_ON, 1, 64},
    {2, PRG32_AUDIO_CMD_SET_VOLUME, 0, 140},
    {2, PRG32_AUDIO_CMD_NOTE_ON, 0, 67},
    {2, PRG32_AUDIO_CMD_NOTE_OFF, 1, 0},
    {2, PRG32_AUDIO_CMD_SET_PAN, 0, 0xd0},
    {2, PRG32_AUDIO_CMD_JUMP, 0, 0},
};

static const prg32_instrument_desc_t k_pluck = {
    PRG32_AUDIO_SYNTH_PULSE(6, 11, 1), 190, -10, 1, 30, 120, 25,
};

/* A track and two cartridge notes (a PCM and a synth instrument) under fades,
 * pan sweeps, bus volume changes, and tempo changes, in the per-bus mode,
 * queued 300 frames in; 2 s. 28 calls, within the queue's 32. */
static int scenario_mix_schedule(const selftest_t *t) {
    render_frames(t, 300);
    uint32_t now = prg32_audio_clock_ms();
    prg32_audio_register_instrument(1, &k_pluck);
    prg32_audio_register_track(0, k_pattern_track, 7);
    if (prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_PER_BUS) != 0) {
        return PRG32_AUDIO_SELFTEST_ERR_CHECK;
    }
    prg32_audio_play_track(0);
    prg32_audio_note_on(4, PRG32_DEFAULT_INSTRUMENT_ID, 72, 180);
    /* A synth effect: its SFX mix (150) is not the shared one (255). */
    prg32_audio_note_on(5, 1, 76, 150);
    for (uint32_t i = 0; i < 10; ++i) {
        prg32_audio_set_channel_volume_at(now + 30u + i * 97u, 4, (uint8_t)(250u - i * 22u));
        prg32_audio_set_channel_pan_at(now + 45u + i * 101u, 4, (int8_t)(-60 + (int)i * 13));
    }
    for (uint32_t i = 0; i < 6; ++i) {
        prg32_audio_set_bus_volume_at(now + 100u + i * 211u, (uint8_t)(i & 1u),
                                      (uint8_t)(255u - i * 37u));
    }
    prg32_audio_set_tempo_at(now + 400u, 180);
    prg32_audio_set_tempo_at(now + 900u, 90);
    render_frames(t, 2u * PRG32_AUDIO_ENGINE_RATE - 300u);
    return PRG32_AUDIO_SELFTEST_OK;
}

/* Handle calls between buffers over the pattern track on the music bus, 1 s:
 * a sample's volume and pan, another's pitch, a timed note released, a stop,
 * and one call on a handle whose sound ended. */
static int scenario_handles(const selftest_t *t) {
    static const prg32_instrument_desc_t pad = {
        PRG32_AUDIO_SYNTH_TRI(15, 0), 180, 0, 2, 10, 200, 60,
    };
    prg32_audio_register_instrument(1, &k_pluck); /* the track's channel 1 */
    prg32_audio_register_instrument(5, &pad);
    prg32_audio_register_track(0, k_pattern_track, 7);
    prg32_audio_play_track(0);
    render(t, 1);
    int h1 = prg32_audio_play_sample_handle(62, 180, 1024, -40);
    int h2 = prg32_audio_note_handle(5, 5, 72, 160, 600);
    int h3 = prg32_audio_play_sample_handle(62, 120, 1536, 40);
    int results = 0;
    for (unsigned k = 1; k < PRG32_AUDIO_ENGINE_RATE / PRG32_AUDIO_SELFTEST_FRAMES; ++k) {
        switch (k) {
        case 5: results += prg32_audio_voice_set_volume(h1, 60); break;
        case 8: results += prg32_audio_voice_set_pan(h1, 50); break;
        case 10: results += prg32_audio_voice_set_pitch(h3, 768); break;
        case 15: results += prg32_audio_voice_release(h2); break;
        case 20: results += prg32_audio_voice_stop(h3); break;
        case 25: results += prg32_audio_voice_set_volume(h3, 255); break; /* stale */
        case 30: results += prg32_audio_voice_set_pan(h1, -64); break;
        default: break;
        }
        render(t, 1);
    }
    uint32_t stale = prg32_audio_loss_count(PRG32_AUDIO_LOSS_STALE);
    trace(t, "%s: handles 0x%x 0x%x 0x%x; the seven calls return %d in all (one stale), "
          "stale %u\n", t->mode_name, (unsigned)h1, (unsigned)h2, (unsigned)h3, results,
          (unsigned)stale);
    if (h1 <= 0 || h2 <= 0 || h3 <= 0 || results != -1 || stale != 1u) {
        return PRG32_AUDIO_SELFTEST_ERR_CHECK;
    }
    return PRG32_AUDIO_SELFTEST_OK;
}

/* ---- MOD songs, AUD0 tracks, cadences, and 32 voices --------------------- */

static const prg32_audio_selftest_blob_t *blob(const selftest_t *t,
                                               prg32_audio_selftest_data_id_t id) {
    const prg32_audio_selftest_blob_t *b = t->data ? &t->data->blobs[id] : NULL;
    return b && b->bytes && b->size ? b : NULL;
}

/* A MOD song for 12 s (increments 9 and 12): it ends within them. */
static int mod_song(const selftest_t *t, prg32_audio_selftest_data_id_t id) {
    const prg32_audio_selftest_blob_t *song = blob(t, id);
    if (!song) {
        return PRG32_AUDIO_SELFTEST_ERR_DATA;
    }
    if (prg32_audio_mod_play(song->bytes, (uint32_t)song->size, 0) != 0) {
        return PRG32_AUDIO_SELFTEST_ERR_CHECK;
    }
    render_frames(t, 12u * PRG32_AUDIO_ENGINE_RATE);
    return PRG32_AUDIO_SELFTEST_OK;
}

/* The harness's original 4-channel demo song, which uses most effects. */
static int scenario_mod(const selftest_t *t) {
    return mod_song(t, PRG32_AUDIO_SELFTEST_DATA_MOD_DEMO);
}

/* The harness's 8-channel song with the effects of increment 12. */
static int scenario_mod8(const selftest_t *t) {
    return mod_song(t, PRG32_AUDIO_SELFTEST_DATA_MOD8);
}

/* The harness's 4-channel song that walks its loops with EFx (increment 19). */
static int scenario_modfunk(const selftest_t *t) {
    return mod_song(t, PRG32_AUDIO_SELFTEST_DATA_MOD_FUNK);
}

/* An AUD0 block loaded as the cartridge loader does, then `track` 0 played. */
static int play_block(const selftest_t *t, prg32_audio_selftest_data_id_t id) {
    const prg32_audio_selftest_blob_t *block = blob(t, id);
    if (!block) {
        return PRG32_AUDIO_SELFTEST_ERR_DATA;
    }
    if (prg32_audio_load_block(block->bytes, block->size) != 0) {
        return PRG32_AUDIO_SELFTEST_ERR_CHECK;
    }
    prg32_audio_play_track(0);
    return PRG32_AUDIO_SELFTEST_OK;
}

/* Track 0 of the block for 10 s. */
static int block_track(const selftest_t *t, prg32_audio_selftest_data_id_t id) {
    int rc = play_block(t, id);
    if (rc == PRG32_AUDIO_SELFTEST_OK) {
        render(t, 500);
    }
    return rc;
}

static int scenario_bachdemo(const selftest_t *t) {
    return block_track(t, PRG32_AUDIO_SELFTEST_DATA_BACHDEMO);
}

static int scenario_blackjack(const selftest_t *t) {
    return block_track(t, PRG32_AUDIO_SELFTEST_DATA_BLACKJACK);
}

/* The Bach track in the boards' cadence: 128-frame renders at the engine
 * rate, the ESP32-C6's I2S loop, until 10 s are rendered (1723 blocks). */
static int scenario_c6_cadence(const selftest_t *t) {
    int rc = play_block(t, PRG32_AUDIO_SELFTEST_DATA_BACHDEMO);
    for (uint32_t done = 0; rc == PRG32_AUDIO_SELFTEST_OK &&
                            done < 10u * PRG32_AUDIO_ENGINE_RATE;
         done += PRG32_AUDIO_ENGINE_BLOCK_FRAMES) {
        prg32_audio_render(t->buffer, PRG32_AUDIO_ENGINE_BLOCK_FRAMES);
        t->sink->pcm(t->sink->ctx, t->buffer, PRG32_AUDIO_ENGINE_BLOCK_FRAMES);
    }
    return rc;
}

/* The Bach track through the output stage at `output_rate`, 128 output
 * frames at a time as on the boards, for 10 s of output. */
static int output_stage(const selftest_t *t, uint32_t output_rate) {
    engine_start_with(t->mode, output_rate, PRG32_AUDIO_SELFTEST_VOICES);
    if (g_prg32_audio.output_rate != output_rate) {
        return PRG32_AUDIO_SELFTEST_ERR_CHECK;
    }
    int rc = play_block(t, PRG32_AUDIO_SELFTEST_DATA_BACHDEMO);
    uint32_t frames = 10u * output_rate;
    frames -= frames % PRG32_AUDIO_ENGINE_BLOCK_FRAMES;
    for (uint32_t done = 0; rc == PRG32_AUDIO_SELFTEST_OK && done < frames;
         done += PRG32_AUDIO_ENGINE_BLOCK_FRAMES) {
        prg32_audio_render_output(t->buffer, PRG32_AUDIO_ENGINE_BLOCK_FRAMES);
        t->sink->pcm(t->sink->ctx, t->buffer, PRG32_AUDIO_ENGINE_BLOCK_FRAMES * channels_of(t));
    }
    return rc;
}

/* The ESP32-P4's ES8311 rate until increment 10: low-pass filtered and
 * resampled. */
static int scenario_p4_cadence(const selftest_t *t) {
    return output_stage(t, 16000u);
}

/* The ESP32-P4's ES8311 rate since increment 11: upsampled, no filter. */
static int scenario_p4_48000(const selftest_t *t) {
    return output_stage(t, 48000u);
}

#if CONFIG_PRG32_AUDIO_MAX_VOICES >= 32
/* 32 voices at once (increment 8, 32-voice builds): four detuned chords of 8
 * spread across the stereo field. */
static int scenario_voices32(const selftest_t *t) {
    engine_start_with(t->mode, PRG32_AUDIO_ENGINE_RATE, 32);
    for (uint8_t v = 0; v < 32; ++v) {
        prg32_audio_set_channel_pan(v, (int8_t)((int)v * 4 - 64));
        prg32_audio_note_on(v, PRG32_DEFAULT_INSTRUMENT_ID, (uint8_t)(36 + (v % 8) * 5 + v / 8), 40);
    }
    render(t, 10);
    return PRG32_AUDIO_SELFTEST_OK;
}
#endif

/* ---- The table ----------------------------------------------------------- */

#define MODE_MONO 1u
#define MODE_STEREO 2u
#define MODE_BOTH (MODE_MONO | MODE_STEREO)

static const struct {
    const char *name;         /* golden files audio_<name>_<mode>.pcm */
    int (*run)(const selftest_t *t);
    uint8_t modes;
    bool log_stereo;          /* also trace the stereo output (else mono only) */
} k_scenarios[PRG32_AUDIO_SELFTEST_SCENARIOS] = {
    {"default_notes", scenario_default_notes, MODE_BOTH, false},
    {"samples", scenario_samples, MODE_BOTH, false},
    {"synth", scenario_synth, MODE_BOTH, false},
    {"voices", scenario_voices, MODE_BOTH, false},
    {"tracker", scenario_tracker, MODE_BOTH, false},
    {"sample_edges", scenario_sample_edges, MODE_BOTH, false},
    {"pcm16", scenario_pcm16, MODE_BOTH, false},
    {"buses", scenario_buses, MODE_BOTH, false},
    {"schedule", scenario_schedule, MODE_BOTH, false},
    {"reserve", scenario_reserve, MODE_BOTH, false},
    {"mix_schedule", scenario_mix_schedule, MODE_BOTH, false},
    {"handles", scenario_handles, MODE_BOTH, true},
    {"mod", scenario_mod, MODE_BOTH, false},
    {"mod8", scenario_mod8, MODE_BOTH, false},
    {"modfunk", scenario_modfunk, MODE_BOTH, false},
    {"bachdemo", scenario_bachdemo, MODE_BOTH, false},
    {"blackjack", scenario_blackjack, MODE_BOTH, false},
    {"bachdemo_c6_cadence", scenario_c6_cadence, MODE_MONO, false},
    {"bachdemo_p4_cadence", scenario_p4_cadence, MODE_MONO, false},
    {"bachdemo_p4_48000", scenario_p4_48000, MODE_MONO, false},
#if CONFIG_PRG32_AUDIO_MAX_VOICES >= 32
    {"voices32", scenario_voices32, MODE_BOTH, false},
#endif
};

unsigned prg32_audio_selftest_count(void) {
    return PRG32_AUDIO_SELFTEST_SCENARIOS;
}

const char *prg32_audio_selftest_name(unsigned index) {
    return index < PRG32_AUDIO_SELFTEST_SCENARIOS ? k_scenarios[index].name : NULL;
}

int prg32_audio_selftest_find(const char *name) {
    for (unsigned i = 0; name && i < PRG32_AUDIO_SELFTEST_SCENARIOS; ++i) {
        if (strcmp(k_scenarios[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static uint8_t mode_bit(prg32_audio_mode_t mode) {
    return mode == PRG32_AUDIO_MODE_STEREO ? MODE_STEREO : MODE_MONO;
}

int prg32_audio_selftest_has_mode(unsigned index, prg32_audio_mode_t mode) {
    return index < PRG32_AUDIO_SELFTEST_SCENARIOS &&
           (k_scenarios[index].modes & mode_bit(mode)) != 0u;
}

int prg32_audio_selftest_render_one(const prg32_audio_selftest_sink_t *sink,
                                    const prg32_audio_selftest_data_t *data,
                                    unsigned index, prg32_audio_mode_t mode,
                                    uint32_t piece_frames) {
    if (!prg32_audio_selftest_has_mode(index, mode) || piece_frames == 0u ||
        piece_frames > PRG32_AUDIO_SELFTEST_FRAMES) {
        return PRG32_AUDIO_SELFTEST_ERR_SCENARIO;
    }
    int16_t *buffer = malloc(PRG32_AUDIO_SELFTEST_FRAMES * 2u * sizeof(int16_t));
    if (!buffer) {
        return PRG32_AUDIO_SELFTEST_ERR_MEMORY;
    }
    bool stereo = mode == PRG32_AUDIO_MODE_STEREO;
    selftest_t t = {
        .sink = sink,
        .data = data,
        .buffer = buffer,
        .mode = mode,
        .mode_name = stereo ? "stereo" : "mono",
        .piece = piece_frames,
        .log = sink->log != NULL && (!stereo || k_scenarios[index].log_stereo),
    };
    sink->begin(sink->ctx, k_scenarios[index].name, mode);
    engine_start(mode);
    int rc = k_scenarios[index].run(&t);
    sink->end(sink->ctx);
    free(buffer);
    return rc;
}

int prg32_audio_selftest_render(const prg32_audio_selftest_sink_t *sink,
                                const prg32_audio_selftest_data_t *data) {
    static const prg32_audio_mode_t modes[2] = {PRG32_AUDIO_MODE_MONO,
                                                PRG32_AUDIO_MODE_STEREO};
    for (unsigned s = 0; s < PRG32_AUDIO_SELFTEST_SCENARIOS; ++s) {
        for (unsigned m = 0; m < 2u; ++m) {
            if (!prg32_audio_selftest_has_mode(s, modes[m])) {
                continue;
            }
            int rc = prg32_audio_selftest_render_one(sink, data, s, modes[m],
                                                     PRG32_AUDIO_SELFTEST_FRAMES);
            if (rc != PRG32_AUDIO_SELFTEST_OK) {
                return rc;
            }
        }
    }
    return PRG32_AUDIO_SELFTEST_OK;
}
