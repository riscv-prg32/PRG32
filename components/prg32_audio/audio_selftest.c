/* Audio self-test scenarios (Phase D increment 15, prg32_audio_selftest.h).
 *
 * The six legacy-engine scenarios that need no input file, moved here
 * unchanged from tests/golden/harness_audio.c so that the host harness and
 * the firmware run the same calls: default instrument notes, PCM samples,
 * every synth waveform, voice allocation, every tracker command, and sample
 * edges. The harness writes their PCM to the golden files and their trace to
 * audio_engine.txt; the firmware hashes the PCM on the board
 * (docs/software/audio_engine.md#board-pcm-self-test). Platform-independent:
 * no FreeRTOS, no ESP-IDF. */
#include "audio_internal.h"
#include "prg32_audio_selftest.h"
#include "prg32_audio_stats.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

/* One output being rendered. */
typedef struct {
    const prg32_audio_selftest_sink_t *sink;
    int16_t *buffer;          /* PRG32_AUDIO_SELFTEST_FRAMES x 2 samples */
    prg32_audio_mode_t mode;
    bool log;                 /* write the trace: mono outputs with a log sink */
} selftest_t;

/* The golden reference engine: the engine rate, 8 voices, master volume 96,
 * no output pins, the default instruments registered. */
static void engine_start(prg32_audio_mode_t mode) {
    prg32_audio_config_t config = {
        .sample_rate = PRG32_AUDIO_ENGINE_RATE,
        .mode = mode,
        .max_voices = PRG32_AUDIO_SELFTEST_VOICES,
        .gpio_bclk = -1,
        .gpio_lrclk = -1,
        .gpio_data = -1,
        .gpio_sd = -1,
    };
    prg32_audio_engine_reset(&config, PRG32_AUDIO_SELFTEST_MASTER_VOLUME);
    g_prg32_audio.initialized = true;
    prg32_audio_restore_defaults();
}

/* One PRG32_AUDIO_SELFTEST_FRAMES buffer after another through
 * prg32_audio_render(), the step every audio task runs; the logical clock
 * counts each as 20 ms. */
static void render(const selftest_t *t, unsigned buffers) {
    size_t channels = t->mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
    for (unsigned i = 0; i < buffers; ++i) {
        prg32_audio_render(t->buffer, PRG32_AUDIO_SELFTEST_FRAMES);
        t->sink->pcm(t->sink->ctx, t->buffer, PRG32_AUDIO_SELFTEST_FRAMES * channels);
    }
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

/* Default instrument (sample 62) through note_on, note_on_pan, and note_off,
 * which runs the release phase. */
static void scenario_default_notes(const selftest_t *t) {
    prg32_audio_note_on(0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200);
    prg32_audio_note_on_pan(1, 31, 67, 180, -40);
    render(t, 25);
    prg32_audio_note_off(0);
    prg32_audio_note_off(1);
    render(t, 15);
}

/* PCM sample playback with pitch, pan, channel volume, and a timed note. */
static void scenario_samples(const selftest_t *t) {
    prg32_audio_play_sample(62, 255, PRG32_AUDIO_PITCH_BASE * 2u);
    prg32_audio_play_sample_pan(62, 128, PRG32_AUDIO_PITCH_BASE / 2u, 63);
    prg32_audio_note(4, PRG32_DEFAULT_INSTRUMENT_ID, 72, 255, 150);
    prg32_audio_set_channel_volume(4, 100);
    render(t, 20);
    prg32_audio_stop_all();
    render(t, 2);
}

/* Every procedural waveform, the filter's cutoff and resonance extremes, all
 * ADSR stages including zero attack and zero release, a release during the
 * attack, a retrigger, and MIDI notes 0 and 127. */
static void scenario_synth(const selftest_t *t) {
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
}

/* Voice allocation: eight samples fill every voice, a ninth takes voice 0;
 * full master volume clips; a note on a channel past the voices is dropped;
 * prg32_audio_note() with an unregistered instrument still times out the
 * note already on its channel. */
static void scenario_voices(const selftest_t *t) {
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
}

/* Every tracker command in one hand-made track: tempo (also 0 and a value
 * below the 30 BPM limit), channel volume and pan, a channel number past the
 * voices, note off, sample playback, an unknown command, and a JUMP back. */
static void scenario_tracker(const selftest_t *t) {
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
}

/* PCM sample edges: a one-shot sample at the highest pitch, a loop inside a
 * sample at pitch 0 (read as the base pitch), pan extremes, and a PCM
 * instrument whose base note is 72 played at notes 12 and 127, with volume 0
 * (the instrument's default) and centre pan (the instrument's default). */
static void scenario_sample_edges(const selftest_t *t) {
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
}

static const struct {
    const char *name;
    void (*run)(const selftest_t *t);
} k_scenarios[PRG32_AUDIO_SELFTEST_SCENARIOS] = {
    {"default_notes", scenario_default_notes},
    {"samples", scenario_samples},
    {"synth", scenario_synth},
    {"voices", scenario_voices},
    {"tracker", scenario_tracker},
    {"sample_edges", scenario_sample_edges},
};

int prg32_audio_selftest_render(const prg32_audio_selftest_sink_t *sink) {
    int16_t *buffer = malloc(PRG32_AUDIO_SELFTEST_FRAMES * 2u * sizeof(int16_t));
    if (!buffer) {
        return PRG32_AUDIO_SELFTEST_ERR_MEMORY;
    }
    static const prg32_audio_mode_t modes[2] = {PRG32_AUDIO_MODE_MONO,
                                                PRG32_AUDIO_MODE_STEREO};
    for (unsigned s = 0; s < PRG32_AUDIO_SELFTEST_SCENARIOS; ++s) {
        for (unsigned m = 0; m < 2u; ++m) {
            selftest_t t = {
                .sink = sink,
                .buffer = buffer,
                .mode = modes[m],
                .log = sink->log != NULL && modes[m] == PRG32_AUDIO_MODE_MONO,
            };
            sink->begin(sink->ctx, k_scenarios[s].name, modes[m]);
            engine_start(modes[m]);
            k_scenarios[s].run(&t);
            sink->end(sink->ctx);
        }
    }
    free(buffer);
    return PRG32_AUDIO_SELFTEST_OK;
}
