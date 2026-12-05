/* Golden audio vectors: renders the real firmware audio engine on a host.
 *
 * Compiled with components/prg32_audio/{audio_mixer,audio_mod,audio_schedule,
 * audio_synth,audio_assets,audio_tracker}.c and the stub headers in tests/golden/stubs/. Every scenario
 * calls prg32_audio_render(), the step every audio task runs (QEMU's
 * mix_and_send_buffer() and the I2S loop in components/prg32_audio/audio.c):
 * mix the buffer, stopping at each millisecond boundary while a track or a
 * timed note waits, to step them there. The reference cadence is QEMU's, 441
 * frames at 22050 Hz (20 ms). No wall clock is involved, so the PCM is
 * deterministic.
 *
 * Usage: harness_audio <out_dir> [<name> <AUD0 block file>]...
 * Writes <out_dir>/audio_<scenario>_<mode>.pcm (little-endian int16,
 * interleaved left/right for stereo), and two text traces:
 * audio_engine.txt (results and state of the legacy engine calls the PCM
 * scenarios make, and AUD0 blocks with damaged fields) and audio_clock.txt
 * (the first block's track rendered one frame at a time and in the QEMU, board,
 * and an odd buffer size, under a model of the pre-Phase D ESP32-C6 stepping,
 * and through the output stage at the ESP32-P4's 16 kHz and other output
 * rates). tests/golden/golden.py hashes the files. Exits 4 when the logical
 * clock loses time, a buffer size changes one sample, a tracker event is not
 * on the first frame of its millisecond in the reference schedule below, or
 * the output stage differs by one sample from the reference resampler. */
#include "audio_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

prg32_audio_state_t g_prg32_audio;

void prg32_audio_lock(void) {}
void prg32_audio_unlock(void) {}
/* Only prg32_audio_notes() waits; no scenario calls it. */
void prg32_audio_wait_ms(uint32_t ms) { (void)ms; }

/* The firmware's default master volume (g_default_master_volume in audio.c). */
#define GOLDEN_MASTER_VOLUME 96u

static FILE *g_log; /* audio_engine.txt */

/* The voices every scenario runs with: 8, the ESP32-C6 and QEMU count, so
 * that a build with room for more (golden.py also builds this harness with
 * CONFIG_PRG32_AUDIO_MAX_VOICES=32, the ESP32-P4 count) must render every
 * output byte for byte the same. Only the 32-voice scenario changes it. */
#define HARNESS_LEGACY_VOICES 8u
static uint8_t g_harness_voices = HARNESS_LEGACY_VOICES;

static void engine_start_rate(prg32_audio_mode_t mode, uint32_t sample_rate) {
    prg32_audio_config_t config = {
        .sample_rate = sample_rate,
        .mode = mode,
        .max_voices = g_harness_voices,
        .gpio_bclk = -1,
        .gpio_lrclk = -1,
        .gpio_data = -1,
        .gpio_sd = -1,
    };
    prg32_audio_engine_reset(&config, GOLDEN_MASTER_VOLUME);
    g_prg32_audio.initialized = true;
    prg32_audio_restore_defaults();
}

static void engine_start(prg32_audio_mode_t mode) {
    engine_start_rate(mode, CONFIG_PRG32_AUDIO_SAMPLE_RATE);
}

static void write_pcm(FILE *out, const int16_t *buffer, size_t samples) {
    for (size_t s = 0; s < samples; ++s) {
        uint16_t v = (uint16_t)buffer[s];
        fputc(v & 0xff, out);
        fputc(v >> 8, out);
    }
}

/* One QEMU buffer after another through prg32_audio_render(), the step every
 * audio task runs: 441 frames, which the logical clock counts as 20 ms. */
static void render(FILE *out, prg32_audio_mode_t mode, unsigned buffers) {
    static int16_t buffer[PRG32_AUDIO_MIX_FRAMES * 2];
    size_t channels = mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
    for (unsigned i = 0; i < buffers; ++i) {
        prg32_audio_render(buffer, PRG32_AUDIO_MIX_FRAMES);
        write_pcm(out, buffer, PRG32_AUDIO_MIX_FRAMES * channels);
    }
}

static FILE *open_out(const char *dir, const char *name, const char *mode_name) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/audio_%s_%s.pcm", dir, name, mode_name);
    FILE *out = fopen(path, "wb");
    if (!out) {
        perror(path);
        exit(2);
    }
    return out;
}

/* Default instrument (sample 62) through note_on, note_on_pan, and note_off,
 * which runs the release phase. */
static void scenario_default_notes(const char *dir, prg32_audio_mode_t mode,
                                   const char *mode_name) {
    FILE *out = open_out(dir, "default_notes", mode_name);
    engine_start(mode);
    prg32_audio_note_on(0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200);
    prg32_audio_note_on_pan(1, 31, 67, 180, -40);
    render(out, mode, 25);
    prg32_audio_note_off(0);
    prg32_audio_note_off(1);
    render(out, mode, 15);
    fclose(out);
}

/* PCM sample playback with pitch, pan, channel volume, and a timed note. */
static void scenario_samples(const char *dir, prg32_audio_mode_t mode,
                             const char *mode_name) {
    FILE *out = open_out(dir, "samples", mode_name);
    engine_start(mode);
    prg32_audio_play_sample(62, 255, PRG32_AUDIO_PITCH_BASE * 2u);
    prg32_audio_play_sample_pan(62, 128, PRG32_AUDIO_PITCH_BASE / 2u, 63);
    prg32_audio_note(4, PRG32_DEFAULT_INSTRUMENT_ID, 72, 255, 150);
    prg32_audio_set_channel_volume(4, 100);
    render(out, mode, 20);
    prg32_audio_stop_all();
    render(out, mode, 2);
    fclose(out);
}

static uint8_t *read_file(const char *path, size_t *size) {
    FILE *in = fopen(path, "rb");
    if (!in) {
        perror(path);
        exit(2);
    }
    fseek(in, 0, SEEK_END);
    long len = ftell(in);
    fseek(in, 0, SEEK_SET);
    uint8_t *data = malloc((size_t)len);
    if (!data || fread(data, 1, (size_t)len, in) != (size_t)len) {
        fprintf(stderr, "cannot read %s\n", path);
        exit(2);
    }
    fclose(in);
    *size = (size_t)len;
    return data;
}

/* An AUD0 block loaded as the cartridge loader does, then track 0 for 10 s. */
static void scenario_block(const char *dir, const char *name, const uint8_t *block,
                           size_t size, prg32_audio_mode_t mode,
                           const char *mode_name) {
    FILE *out = open_out(dir, name, mode_name);
    engine_start(mode);
    if (prg32_audio_load_block(block, size) != 0) {
        fprintf(stderr, "AUD0 block %s rejected\n", name);
        exit(3);
    }
    prg32_audio_play_track(0);
    render(out, mode, 500);
    fclose(out);
}

static void fail(const char *message) {
    fprintf(stderr, "audio harness check failed: %s\n", message);
    exit(4);
}

static FILE *open_text(const char *dir, const char *name) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *out = fopen(path, "w");
    if (!out) {
        perror(path);
        exit(2);
    }
    return out;
}

static void log_voices(const char *label) {
    fprintf(g_log, "%s voices active:", label);
    for (uint8_t ch = 0; ch < g_prg32_audio.max_voices; ++ch) {
        fprintf(g_log, " %d", g_prg32_audio.voices[ch].active ? 1 : 0);
    }
    fprintf(g_log, "\n");
}

/* ---- Legacy engine coverage (Phase D inventory) ------------------------- */

/* Every procedural waveform, the filter's cutoff and resonance extremes, all
 * ADSR stages including zero attack and zero release, a release during the
 * attack, a retrigger, and MIDI notes 0 and 127. */
static void scenario_synth(const char *dir, prg32_audio_mode_t mode,
                           const char *mode_name) {
    static const prg32_instrument_desc_t instruments[] = {
        {PRG32_AUDIO_SYNTH_TRI(15, 0), 220, 0, 0, 0, 255, 10},
        {PRG32_AUDIO_SYNTH_SAW(8, 3), 200, -30, 20, 40, 128, 60},
        {PRG32_AUDIO_SYNTH_PULSE(2, 12, 1), 180, 30, 2, 10, 200, 30},
        {PRG32_AUDIO_SYNTH_PULSE(14, 4, 2), 160, 0, 60, 80, 64, 90},
        {PRG32_AUDIO_SYNTH_NOISE(10, 0), 200, 10, 1, 120, 0, 20},
        {PRG32_AUDIO_SYNTH_TRI(0, 3), 255, 63, 0, 0, 255, 0},
    };
    bool log = mode == PRG32_AUDIO_MODE_MONO;
    FILE *out = open_out(dir, "synth", mode_name);
    engine_start(mode);
    for (uint16_t i = 0; i < 6; ++i) {
        int result = prg32_audio_register_instrument((uint16_t)(i + 1u), &instruments[i]);
        if (log) {
            fprintf(g_log, "synth register_instrument(%u, 0x%04x) = %d\n",
                    i + 1u, instruments[i].sample_id, result);
        }
    }
    prg32_instrument_desc_t bad = instruments[0];
    int bad_id = prg32_audio_register_instrument(PRG32_AUDIO_MAX_INSTRUMENTS, &bad);
    bad.sample_id = PRG32_AUDIO_MAX_SAMPLES;
    int bad_sample = prg32_audio_register_instrument(7, &bad);
    if (log) {
        fprintf(g_log, "synth register_instrument(32, tri) = %d\n", bad_id);
        fprintf(g_log, "synth register_instrument(7, sample 64) = %d\n", bad_sample);
    }
    prg32_audio_note_on(1, 1, 60, 255);
    prg32_audio_note_on_pan(2, 2, 36, 200, -64);
    prg32_audio_note_on(3, 3, 96, 180);
    prg32_audio_note_on(4, 4, 72, 160);
    prg32_audio_note_on(5, 5, 48, 255);
    prg32_audio_note_on(6, 6, 127, 255);
    prg32_audio_note_on(7, 1, 0, 0);
    render(out, mode, 2);
    prg32_audio_note_off(2);   /* still in its 20-byte attack */
    prg32_audio_note_off(6);   /* zero release: stops at once */
    if (log) {
        log_voices("synth after release in attack and zero release");
    }
    render(out, mode, 10);
    prg32_audio_note_on(3, 3, 84, 255); /* retrigger a playing channel */
    render(out, mode, 20);
    for (uint8_t ch = 1; ch < 8; ++ch) {
        prg32_audio_note_off(ch);
    }
    render(out, mode, 60);
    if (log) {
        log_voices("synth 1.2 s after note_off");
    }
    fclose(out);
}

/* Voice allocation: eight samples fill every voice, a ninth takes voice 0;
 * full master volume clips; a note on a channel past the voices is dropped;
 * prg32_audio_note() with an unregistered instrument still times out the
 * note already on its channel. */
static void scenario_voices(const char *dir, prg32_audio_mode_t mode,
                            const char *mode_name) {
    bool log = mode == PRG32_AUDIO_MODE_MONO;
    FILE *out = open_out(dir, "voices", mode_name);
    engine_start(mode);
    prg32_audio_set_master_volume(255);
    for (int i = 0; i < 9; ++i) {
        int channel = prg32_audio_play_sample_pan(
            62, 255, (uint16_t)(PRG32_AUDIO_PITCH_BASE * (1u + (unsigned)i % 3u)),
            (int8_t)(i * 16 - 64));
        if (log) {
            fprintf(g_log, "voices play_sample #%d -> channel %d\n", i, channel);
        }
    }
    render(out, mode, 10);
    prg32_audio_stop_channel(3);
    int reused = prg32_audio_play_sample(62, 255, PRG32_AUDIO_PITCH_BASE);
    int missing = prg32_audio_play_sample(5, 255, PRG32_AUDIO_PITCH_BASE);
    if (log) {
        fprintf(g_log, "voices after stop_channel(3): play_sample -> channel %d\n", reused);
        fprintf(g_log, "voices play_sample(unregistered 5) -> %d\n", missing);
    }
    prg32_audio_stop_all();
    prg32_audio_set_master_volume(GOLDEN_MASTER_VOLUME);
    prg32_audio_note_on(8, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200);
    prg32_audio_note_on(2, PRG32_DEFAULT_INSTRUMENT_ID, 64, 200);
    prg32_audio_note(2, 9, 60, 200, 100);
    if (log) {
        log_voices("voices note_on(8) dropped, note(2, unregistered 9)");
    }
    render(out, mode, 10);
    if (log) {
        log_voices("voices 200 ms later");
    }
    fclose(out);
}

/* Every tracker command in one hand-made track: tempo (also 0 and a value
 * below the 30 BPM limit), channel volume and pan, a channel number past the
 * voices, note off, sample playback, an unknown command, and a JUMP back. */
static void scenario_tracker(const char *dir, prg32_audio_mode_t mode,
                             const char *mode_name) {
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
    bool log = mode == PRG32_AUDIO_MODE_MONO;
    FILE *out = open_out(dir, "tracker", mode_name);
    engine_start(mode);
    prg32_audio_register_instrument(1, &lead);
    int registered = prg32_audio_register_track(0, commands,
                                                sizeof(commands) / sizeof(commands[0]));
    prg32_audio_register_track(1, jump_self, 1);
    prg32_audio_register_track(2, jump_out, 2);
    prg32_audio_register_track(3, ends, 3);
    int empty = prg32_audio_register_track(4, commands, 0);
    int past = prg32_audio_register_track(PRG32_AUDIO_MAX_TRACKS, commands, 1);
    if (log) {
        fprintf(g_log, "tracker register_track(0, 12 events) = %d, (4, 0 events) = %d, "
                "(16) = %d\n", registered, empty, past);
    }
    prg32_audio_play_track(5);                     /* not present: ignored */
    prg32_audio_play_track(PRG32_AUDIO_MAX_TRACKS); /* out of range: ignored */
    if (log) {
        fprintf(g_log, "tracker play_track(5), play_track(16): active %d\n",
                g_prg32_audio.tracker.active ? 1 : 0);
    }
    prg32_audio_play_track(0);
    for (int block = 0; block < 10; ++block) {
        render(out, mode, 20);
        if (log) {
            fprintf(g_log, "tracker %d ms: active %d index %u tempo %u volume[1] %u "
                    "pan[1] %d\n", (block + 1) * 400,
                    g_prg32_audio.tracker.active ? 1 : 0,
                    (unsigned)g_prg32_audio.tracker.event_index,
                    g_prg32_audio.tracker.tempo_bpm,
                    g_prg32_audio.channel_volume[1], g_prg32_audio.channel_pan[1]);
        }
    }
    prg32_audio_stop_track();
    prg32_audio_stop_all();

    /* A delta-0 JUMP to itself never waits: each step runs at most 256 events
     * and the next step resumes. */
    prg32_audio_play_track(1);
    render(out, mode, 3);
    if (log) {
        fprintf(g_log, "tracker jump to itself, 3 buffers: active %d index %u\n",
                g_prg32_audio.tracker.active ? 1 : 0,
                (unsigned)g_prg32_audio.tracker.event_index);
    }
    prg32_audio_play_track(2);
    render(out, mode, 10);
    if (log) {
        fprintf(g_log, "tracker jump past the end: active %d index %u\n",
                g_prg32_audio.tracker.active ? 1 : 0,
                (unsigned)g_prg32_audio.tracker.event_index);
    }
    prg32_audio_stop_all();
    prg32_audio_play_track(3);
    render(out, mode, 10);
    if (log) {
        fprintf(g_log, "tracker END: active %d index %u\n",
                g_prg32_audio.tracker.active ? 1 : 0,
                (unsigned)g_prg32_audio.tracker.event_index);
        log_voices("tracker END");
    }
    fclose(out);
}

/* PCM sample edges: a one-shot sample at the highest pitch, a loop inside a
 * sample at pitch 0 (read as the base pitch), pan extremes, and a PCM
 * instrument whose base note is 72 played at notes 12 and 127, with volume 0
 * (the instrument's default) and centre pan (the instrument's default). */
static void scenario_sample_edges(const char *dir, prg32_audio_mode_t mode,
                                  const char *mode_name) {
    static const uint8_t one_shot[] = {0, 64, 128, 192, 255};
    static const uint8_t ramp[16] = {
        128, 144, 160, 176, 192, 208, 224, 240, 255, 224, 192, 160, 128, 96, 64, 32,
    };
    const prg32_instrument_desc_t pcm = {1, 100, 20, 0, 0, 255, 0};
    bool log = mode == PRG32_AUDIO_MODE_MONO;
    FILE *out = open_out(dir, "sample_edges", mode_name);
    engine_start(mode);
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
    if (log) {
        fprintf(g_log, "sample_edges register: one-shot %d, loop 4..16 %d, loop end past "
                "length %d, empty loop %d, length 0 %d, id 64 %d, instrument %d\n",
                results[0], results[1], results[2], results[3], results[4],
                results[5], results[6]);
    }
    int a = prg32_audio_play_sample(0, 255, 65535);
    int b = prg32_audio_play_sample(1, 255, 0);
    int c = prg32_audio_play_sample_pan(1, 128, 300, -64);
    int d = prg32_audio_play_sample_pan(1, 128, 300, 127); /* clamped to 63 */
    prg32_audio_note_on(5, 2, 12, 0);
    prg32_audio_note_on(6, 2, 127, 255);
    if (log) {
        fprintf(g_log, "sample_edges play_sample channels %d %d %d %d; voice 5 volume %u "
                "pan %d; voice 3 pan %d\n", a, b, c, d, g_prg32_audio.voices[5].volume,
                g_prg32_audio.voices[5].pan, g_prg32_audio.voices[3].pan);
    }
    render(out, mode, 1);
    if (log) {
        log_voices("sample_edges after 20 ms");
    }
    render(out, mode, 9);
    prg32_audio_note_off(5); /* PCM: stops at once, no release */
    render(out, mode, 5);
    if (log) {
        log_voices("sample_edges after note_off(5)");
    }
    fclose(out);
}

static void put_u16(uint8_t *at, uint16_t value) { memcpy(at, &value, sizeof(value)); }
static void put_u32(uint8_t *at, uint32_t value) { memcpy(at, &value, sizeof(value)); }

/* prg32_audio_load_block() on copies of a real AUD0 block with one field
 * damaged at a time, each after the intact block was loaded. A block refused
 * by the header checks leaves the assets loaded before it; one refused while
 * its tracks are copied leaves only the default instruments. */
static void scenario_block_validation(const char *name, const uint8_t *block,
                                      size_t size) {
    const prg32_audio_block_header_t *header = (const prg32_audio_block_header_t *)block;
    uint8_t *copy = malloc(size);
    if (!copy) {
        exit(2);
    }
    static const char *const cases[] = {
        "intact", "shorter than header", "magic", "version 2", "header_size 39",
        "block_size past the data", "65 samples", "33 instruments", "17 tracks",
        "instruments past the end", "events after data", "data past the end",
        "track events past the section", "sample data past the end",
    };
    engine_start(PRG32_AUDIO_MODE_MONO);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        memcpy(copy, block, size);
        size_t length = size;
        bool applicable = true;
        switch (i) {
        case 1: length = sizeof(prg32_audio_block_header_t) - 1u; break;
        case 2: copy[0] = 'X'; break;
        case 3: put_u16(copy + 4, 2); break;
        case 4: put_u16(copy + 6, 39); break;
        case 5: put_u32(copy + 36, (uint32_t)size + 1u); break;
        case 6: put_u16(copy + 8, PRG32_AUDIO_MAX_SAMPLES + 1u); break;
        case 7: put_u16(copy + 10, PRG32_AUDIO_MAX_INSTRUMENTS + 1u); break;
        case 8: put_u16(copy + 12, PRG32_AUDIO_MAX_TRACKS + 1u); break;
        case 9:
            applicable = header->instrument_count > 0;
            put_u32(copy + 20, header->block_size - 4u);
            break;
        case 10: put_u32(copy + 28, header->data_offset + 4u); break;
        case 11: put_u32(copy + 32, header->block_size + 4u); break;
        case 12:
            applicable = header->track_count > 0;
            if (applicable) {
                put_u32(copy + header->tracks_offset + 4u, 0x7fffffffu);
            }
            break;
        case 13:
            applicable = header->sample_count > 0;
            if (applicable) {
                put_u32(copy + header->samples_offset, header->block_size);
            }
            break;
        default: break;
        }
        if (!applicable) {
            fprintf(g_log, "aud0 %s %s: not applicable\n", name, cases[i]);
            continue;
        }
        int result = prg32_audio_load_block(copy, length);
        fprintf(g_log, "aud0 %s %s: %d, instrument 0 %d, instrument 1 %d, track 0 %d\n",
                name, cases[i], result, g_prg32_audio.instruments[0].present ? 1 : 0,
                g_prg32_audio.instruments[1].present ? 1 : 0,
                g_prg32_audio.tracks[0].present ? 1 : 0);
    }
    free(copy);
}

/* ---- Logical audio clock across cadences --------------------------------- */

#define CLOCK_MAX_EVENTS 4096u
#define CLOCK_SECONDS 10u

typedef struct {
    const char *name;
    uint32_t sample_rate;
    size_t frames;       /* per buffer */
    uint32_t legacy_ms;  /* nonzero: model of the old ESP32-C6 task */
    /* The first frame each event acts on: exact in the one-frame cadence,
     * the buffer's first frame in the legacy model. */
    uint64_t event_frame[CLOCK_MAX_EVENTS];
    uint32_t events;     /* events run before the first JUMP back */
    uint64_t frames_total;
    uint64_t clock_ms;
    unsigned buffers;
    int16_t *pcm;        /* every frame rendered (logical-clock cadences) */
} clock_run_t;

/* Plays track 0 of the block for CLOCK_SECONDS of rendered audio in one
 * cadence and records, for every event, the first frame it acts on. Since
 * increment 4 the tracker steps after the frames that complete a millisecond,
 * so an event that runs during a one-frame render acts on the next frame. The
 * legacy model steps the tracker and timed notes by `legacy_ms` per buffer
 * before mixing it, the whole milliseconds the old ESP32-C6 task counted for
 * a buffer, and keeps no remainder. */
static void clock_run(const char *dir, clock_run_t *run, const char *block_name,
                      const uint8_t *block, size_t size) {
    static int16_t buffer[PRG32_AUDIO_MIX_FRAMES * 2];
    FILE *out = NULL;
    if (!run->legacy_ms && strcmp(run->name, "c6") == 0) {
        char name[256];
        snprintf(name, sizeof(name), "%s_%s_cadence", block_name, run->name);
        out = open_out(dir, name, "mono");
    }
    engine_start_rate(PRG32_AUDIO_MODE_MONO, run->sample_rate);
    if (prg32_audio_load_block(block, size) != 0) {
        fprintf(stderr, "AUD0 block %s rejected\n", block_name);
        exit(3);
    }
    prg32_audio_play_track(0);
    uint64_t total_frames = (uint64_t)CLOCK_SECONDS * run->sample_rate;
    if (!run->legacy_ms) {
        run->pcm = calloc((size_t)total_frames + PRG32_AUDIO_MIX_FRAMES, sizeof(int16_t));
        if (!run->pcm) {
            fail("out of memory");
        }
    }
    bool jumped = false;
    while (run->frames_total < total_frames) {
        uint32_t before = g_prg32_audio.tracker.event_index;
        uint64_t acts_on = run->frames_total;
        if (run->legacy_ms) {
            prg32_audio_tracker_step(run->legacy_ms);
            prg32_audio_voices_step(run->legacy_ms);
            prg32_audio_mix_mono(buffer, run->frames);
            run->clock_ms += run->legacy_ms;
        } else {
            /* The milliseconds this render added, from the remainder before and
             * after: frames x 1000 + before = elapsed x rate + after. */
            uint64_t before_rest = g_prg32_audio.clock_remainder;
            prg32_audio_render(buffer, run->frames);
            uint64_t after_rest = g_prg32_audio.clock_remainder;
            if (after_rest >= run->sample_rate) {
                fail("the clock remainder is not below the sample rate");
            }
            run->clock_ms += ((uint64_t)run->frames * 1000u + before_rest - after_rest) /
                             run->sample_rate;
            uint64_t expected_ms =
                (run->frames_total + run->frames) * 1000u / run->sample_rate;
            if (run->clock_ms != expected_ms) {
                fail("the logical audio clock lost or gained time");
            }
            memcpy(&run->pcm[run->frames_total], buffer, run->frames * sizeof(int16_t));
            if (out) {
                write_pcm(out, buffer, run->frames);
            }
            acts_on = run->frames_total + run->frames;
        }
        uint32_t after = g_prg32_audio.tracker.event_index;
        if (after < before) {
            jumped = true;
        }
        for (uint32_t i = before; !jumped && i < after && i < CLOCK_MAX_EVENTS; ++i) {
            run->event_frame[i] = acts_on;
            run->events = i + 1u;
        }
        run->frames_total += run->frames;
        run->buffers++;
    }
    if (out) {
        fclose(out);
    }
}

/* The reference schedule, written from the tracker rules rather than from the
 * firmware's stepping: ticks are counted from the start of the track, a tick
 * lasting 60000 / (bpm x 4) whole milliseconds at the tempo in force when it
 * starts; an event runs at the end of the last tick of its delta, and the
 * events before the first wait run at millisecond 1 (the tracker steps only
 * when time has passed). An event at millisecond m acts on frame
 * ceil(m x rate / 1000), the first frame of that millisecond. Stops at the
 * first JUMP back, as clock_run() does. Returns the number of events. */
static uint32_t reference_schedule(uint32_t rate, uint64_t *frame, uint32_t max_events) {
    const prg32_audio_track_slot_t *track = &g_prg32_audio.tracks[0];
    uint32_t bpm = 120;
    uint64_t tick_base_ms = 0;
    uint32_t index = 0;
    uint32_t count = 0;
    uint64_t limit_ms = (uint64_t)CLOCK_SECONDS * 1000u;
    while (index < track->event_count && count < max_events) {
        const prg32_audio_event_t *event = &track->events[index];
        uint64_t at_ms = tick_base_ms > 0 ? tick_base_ms : 1u;
        if (at_ms > limit_ms) {
            break;
        }
        frame[count++] = (at_ms * rate + 999u) / 1000u;
        index++;
        if (event->command == PRG32_AUDIO_CMD_SET_TEMPO) {
            bpm = event->arg0 ? event->arg0 : 120u;
            bpm = bpm < 30u ? 30u : (bpm > 300u ? 300u : bpm);
        } else if (event->command == PRG32_AUDIO_CMD_JUMP) {
            uint32_t target = ((uint32_t)event->arg1 << 8) | event->arg0;
            if (target <= index - 1u) {
                break;
            }
            index = target;
        } else if (event->command == PRG32_AUDIO_CMD_END) {
            break;
        }
        tick_base_ms += (uint64_t)event->delta_ticks * (60000u / (bpm * 4u));
    }
    return count;
}

/* ---- Output stage: one engine rate, resampled at the output ----------- */

/* The reference resampler, written from the specification rather than from
 * the firmware's incremental code: output frame k of channel c is
 *   n = floor(k x in / out), r = (k x in) mod out, w = floor(r x 65536 / out)
 *   y = x[n] + floor((x[n + 1] - x[n]) x w / 65536)
 * where x is the engine stream at the engine rate. */
static int16_t reference_output(const int16_t *x, size_t channels, uint64_t k,
                                size_t c, uint32_t in, uint32_t out) {
    uint64_t n = k * in / out;
    uint64_t r = k * in % out;
    int64_t w = (int64_t)((r << 16) / out);
    int64_t a = x[n * channels + c];
    int64_t b = x[(n + 1u) * channels + c];
    int64_t d = (b - a) * w;
    /* Floor division by 65536, written without relying on `>>` of a
     * negative value. */
    int64_t q = d >= 0 ? d / 65536 : -((-d + 65535) / 65536);
    return (int16_t)(a + q);
}

/* The reference anti-aliasing filter: a direct convolution over the whole
 * engine stream, x[n] = 0 before the start,
 *   y[n] = clamp16(floor((sum over i of h[i] x[n - i] + 16384) / 32768))
 * with the taps of the largest band in audio_output_fir.h that is not above
 * the output rate (the lowest band's below it); none at or above the engine
 * rate. Written apart from the firmware's ring buffer. */
static const int16_t *reference_fir(uint32_t output_rate) {
    if (output_rate >= PRG32_AUDIO_ENGINE_RATE) {
        return NULL;
    }
    size_t chosen = 0;
    for (size_t b = 0; b < PRG32_AUDIO_OUTPUT_FIR_BANDS; ++b) {
        if (prg32_audio_output_fir_band[b] <= output_rate) {
            chosen = b;
        }
    }
    return prg32_audio_output_fir[chosen];
}

static void reference_filter(const int16_t *x, int16_t *y, uint64_t frames,
                             size_t channels, const int16_t *h) {
    for (uint64_t n = 0; n < frames; ++n) {
        for (size_t c = 0; c < channels; ++c) {
            int64_t sum = 0;
            for (uint64_t i = 0; i < PRG32_AUDIO_OUTPUT_FIR_TAPS && i <= n; ++i) {
                sum += (int64_t)h[i] * x[(n - i) * channels + c];
            }
            int64_t v = sum + 16384;
            int64_t q = v >= 0 ? v / 32768 : -((-v + 32767) / 32768);
            if (q > INT16_MAX) {
                q = INT16_MAX;
            } else if (q < INT16_MIN) {
                q = INT16_MIN;
            }
            y[n * channels + c] = (int16_t)q;
        }
    }
}

typedef struct {
    const char *name;
    uint32_t output_rate;
    prg32_audio_mode_t mode;
    uint32_t seconds;
    bool record;            /* write the output as a vector */
} output_run_t;

/* Plays track 0 through prg32_audio_render_output() at an output rate, 128
 * output frames per buffer as on the boards, and checks every output sample
 * against the reference resampler applied to the engine stream rendered in
 * 128-frame blocks (the ESP32-C6 cadence). */
static void output_run(const char *dir, FILE *text, const output_run_t *run,
                       const char *block_name, const uint8_t *block, size_t size) {
    const size_t block_frames = PRG32_AUDIO_ENGINE_BLOCK_FRAMES;
    size_t channels = run->mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
    uint64_t out_frames = (uint64_t)run->seconds * run->output_rate;
    out_frames -= out_frames % block_frames;
    uint64_t engine_needed = out_frames * PRG32_AUDIO_ENGINE_RATE / run->output_rate + 2u;
    uint64_t engine_frames = engine_needed + block_frames - engine_needed % block_frames;

    /* The engine stream, in the board's 128-frame blocks. */
    int16_t *x = malloc((size_t)engine_frames * channels * sizeof(int16_t));
    if (!x) {
        fail("out of memory");
    }
    engine_start_rate(run->mode, PRG32_AUDIO_ENGINE_RATE);
    if (prg32_audio_load_block(block, size) != 0) {
        fail("AUD0 block rejected");
    }
    prg32_audio_play_track(0);
    for (uint64_t f = 0; f < engine_frames; f += block_frames) {
        prg32_audio_render(&x[f * channels], block_frames);
    }
    const int16_t *h = reference_fir(run->output_rate);
    if (h) {
        int16_t *y = malloc((size_t)engine_frames * channels * sizeof(int16_t));
        if (!y) {
            fail("out of memory");
        }
        reference_filter(x, y, engine_frames, channels, h);
        free(x);
        x = y;
    }

    /* The same track through the output stage. */
    engine_start_rate(run->mode, run->output_rate);
    if (g_prg32_audio.config.sample_rate != PRG32_AUDIO_ENGINE_RATE ||
        g_prg32_audio.output_rate != run->output_rate) {
        fail("the engine does not run at the engine rate");
    }
    if (prg32_audio_load_block(block, size) != 0) {
        fail("AUD0 block rejected");
    }
    prg32_audio_play_track(0);
    FILE *out = NULL;
    if (run->record) {
        char name[256];
        snprintf(name, sizeof(name), "%s_%s", block_name, run->name);
        out = open_out(dir, name, channels == 2u ? "stereo" : "mono");
    }
    static int16_t buffer[PRG32_AUDIO_MIX_FRAMES * 2];
    uint64_t mismatches = 0;
    int32_t peak = 0;
    for (uint64_t k0 = 0; k0 < out_frames; k0 += block_frames) {
        prg32_audio_render_output(buffer, block_frames);
        if (out) {
            write_pcm(out, buffer, block_frames * channels);
        }
        for (size_t i = 0; i < block_frames; ++i) {
            for (size_t c = 0; c < channels; ++c) {
                int16_t want = reference_output(x, channels, k0 + i, c,
                                                PRG32_AUDIO_ENGINE_RATE,
                                                run->output_rate);
                int16_t got = buffer[i * channels + c];
                if (got != want) {
                    mismatches++;
                }
                int32_t v = got < 0 ? -(int32_t)got : got;
                if (v > peak) {
                    peak = v;
                }
            }
        }
    }
    if (out) {
        fclose(out);
    }
    if (mismatches) {
        fprintf(stderr, "%s: %llu samples differ from the reference resampler\n",
                run->name, (unsigned long long)mismatches);
        fail("the output stage differs from the reference resampler");
    }
    /* The engine ran in whole 128-frame blocks, at most two blocks ahead of
     * the last output position (one block of lookahead, one partly used). */
    uint64_t rendered = g_prg32_audio.rendered_frames;
    uint64_t last_position = (out_frames - 1u) * PRG32_AUDIO_ENGINE_RATE / run->output_rate;
    if (rendered % block_frames != 0 || rendered < last_position + 2u ||
        rendered > last_position + 2u + 2u * block_frames) {
        fail("the output stage rendered the wrong number of engine frames");
    }
    fprintf(text, "%s: %s at %u Hz, %s, %u s: %llu output frames from %llu engine "
            "frames in %llu blocks, peak %d, 0 samples differ from the reference resampler\n",
            run->name, channels == 2u ? "stereo" : "mono", run->output_rate,
            h ? "low-pass filtered" : "no filter",
            run->seconds, (unsigned long long)out_frames, (unsigned long long)rendered,
            (unsigned long long)(rendered / block_frames), (int)peak);
    free(x);
}

/* A mode change while resampling: the resampler restarts from a fresh engine
 * block with the new layout, and its output stays within the 16-bit range of
 * what the engine produced (checked by AddressSanitizer for the buffers). */
static void output_mode_switch(FILE *text, const uint8_t *block, size_t size) {
    static int16_t buffer[PRG32_AUDIO_MIX_FRAMES * 2];
    engine_start_rate(PRG32_AUDIO_MODE_MONO, 16000);
    if (prg32_audio_load_block(block, size) != 0) {
        fail("AUD0 block rejected");
    }
    prg32_audio_play_track(0);
    for (int i = 0; i < 20; ++i) {
        prg32_audio_render_output(buffer, PRG32_AUDIO_MIX_FRAMES);
    }
    uint64_t before = g_prg32_audio.rendered_frames;
    g_prg32_audio.config.mode = PRG32_AUDIO_MODE_STEREO;
    prg32_audio_render_output(buffer, PRG32_AUDIO_MIX_FRAMES);
    if (g_prg32_audio.resampler.channels != 2u) {
        fail("the resampler did not restart after the mode change");
    }
    fprintf(text, "mode change mono -> stereo at 16000 Hz: resampler restarted, "
            "%llu engine frames rendered by the next output buffer\n",
            (unsigned long long)(g_prg32_audio.rendered_frames - before));
}

static void scenario_output(const char *dir, FILE *text, const char *block_name,
                            const uint8_t *block, size_t size) {
    static const output_run_t runs[] = {
        /* The ESP32-P4's ES8311 rate until increment 10; recorded. */
        {.name = "p4_cadence", .output_rate = 16000, .mode = PRG32_AUDIO_MODE_MONO,
         .seconds = 10, .record = true},
        /* The ESP32-P4's ES8311 rate since increment 11, upsampled with no
         * filter; recorded. */
        {.name = "p4_48000", .output_rate = 48000, .mode = PRG32_AUDIO_MODE_MONO,
         .seconds = 10, .record = true},
        {.name = "out48000", .output_rate = 48000, .mode = PRG32_AUDIO_MODE_STEREO,
         .seconds = 2},
        {.name = "out16000", .output_rate = 16000, .mode = PRG32_AUDIO_MODE_STEREO,
         .seconds = 2},
        {.name = "out8000", .output_rate = 8000, .mode = PRG32_AUDIO_MODE_MONO,
         .seconds = 2},
        {.name = "out12000", .output_rate = 12000, .mode = PRG32_AUDIO_MODE_STEREO,
         .seconds = 2},
        {.name = "out44100", .output_rate = 44100, .mode = PRG32_AUDIO_MODE_STEREO,
         .seconds = 2},
    };
    fprintf(text, "output stage: engine at %u Hz in %u-frame blocks, resampled; "
            "128 output frames per buffer\n",
            PRG32_AUDIO_ENGINE_RATE, (unsigned)PRG32_AUDIO_ENGINE_BLOCK_FRAMES);
    for (size_t r = 0; r < sizeof(runs) / sizeof(runs[0]); ++r) {
        output_run(dir, text, &runs[r], block_name, block, size);
    }

    /* At the engine rate the output stage is the engine itself. */
    static int16_t a[PRG32_AUDIO_MIX_FRAMES], b[PRG32_AUDIO_MIX_FRAMES];
    prg32_audio_state_t *saved = malloc(sizeof(*saved));
    if (!saved) {
        fail("out of memory");
    }
    engine_start_rate(PRG32_AUDIO_MODE_MONO, PRG32_AUDIO_ENGINE_RATE);
    if (prg32_audio_load_block(block, size) != 0) {
        fail("AUD0 block rejected");
    }
    prg32_audio_play_track(0);
    for (int i = 0; i < 200; ++i) {
        *saved = g_prg32_audio;
        prg32_audio_render(a, PRG32_AUDIO_MIX_FRAMES);
        g_prg32_audio = *saved;
        prg32_audio_render_output(b, PRG32_AUDIO_MIX_FRAMES);
        if (memcmp(a, b, sizeof(a)) != 0) {
            fail("the output stage changed the PCM at the engine rate");
        }
    }
    free(saved);
    fprintf(text, "22050 Hz output: identical to the engine for 200 buffers\n");
    output_mode_switch(text, block, size);
}

static void scenario_clock(const char *dir, const char *block_name,
                           const uint8_t *block, size_t size) {
    static clock_run_t runs[] = {
        /* Every frame its own render: the exact event frames. */
        {.name = "frame", .sample_rate = 22050, .frames = 1},
        {.name = "qemu", .sample_rate = 22050, .frames = 441},
        /* The engine on both boards: 128-frame blocks at the engine rate. The
         * ESP32-P4 then resamples them (scenario_output). */
        {.name = "c6", .sample_rate = 22050, .frames = 128},
        /* A size that no millisecond boundary divides. */
        {.name = "odd", .sample_rate = 22050, .frames = 97},
        {.name = "legacy_c6_model", .sample_rate = 22050, .frames = 128, .legacy_ms = 5},
    };
    enum { FRAME = 0, LEGACY = 4, RUNS = 5 };
    static uint64_t reference[CLOCK_MAX_EVENTS];
    FILE *text = open_text(dir, "audio_clock.txt");
    fprintf(text, "track 0 of %s, %u s of rendered audio per cadence\n",
            block_name, CLOCK_SECONDS);
    for (size_t r = 0; r < RUNS; ++r) {
        clock_run(dir, &runs[r], block_name, block, size);
        fprintf(text, "%s: %u Hz, %u frames per buffer, %s: %u buffers, %llu frames, "
                "%llu ms, %u events\n", runs[r].name, runs[r].sample_rate,
                (unsigned)runs[r].frames,
                runs[r].legacy_ms ? "tracker stepped 5 ms per buffer (no clock)"
                                  : "logical clock",
                runs[r].buffers, (unsigned long long)runs[r].frames_total,
                (unsigned long long)runs[r].clock_ms, runs[r].events);
    }

    /* Sample-accurate events: the buffer size changes no sample. */
    const clock_run_t *exact = &runs[FRAME];
    for (size_t r = 1; r < LEGACY; ++r) {
        uint64_t common = runs[r].frames_total < exact->frames_total
                              ? runs[r].frames_total : exact->frames_total;
        uint64_t differ = 0;
        for (uint64_t f = 0; f < common; ++f) {
            if (runs[r].pcm[f] != exact->pcm[f]) {
                differ++;
            }
        }
        if (differ != 0) {
            fail("the PCM depends on the buffer size");
        }
        fprintf(text, "%s against frame: %llu frames compared, 0 samples differ\n",
                runs[r].name, (unsigned long long)common);
    }

    /* Every event on the frame the tracker rules give. The schedule walks the
     * block loaded by the last run's engine start. */
    engine_start_rate(PRG32_AUDIO_MODE_MONO, exact->sample_rate);
    prg32_audio_load_block(block, size);
    uint32_t expected = reference_schedule(exact->sample_rate, reference, CLOCK_MAX_EVENTS);
    uint32_t checked = exact->events < expected ? exact->events : expected;
    if (checked == 0) {
        fail("no tracker event ran");
    }
    for (uint32_t i = 0; i < checked; ++i) {
        if (exact->event_frame[i] != reference[i]) {
            fprintf(stderr, "event %u: frame %llu, reference %llu\n", i,
                    (unsigned long long)exact->event_frame[i],
                    (unsigned long long)reference[i]);
            fail("a tracker event is not on the frame of its millisecond");
        }
    }
    fprintf(text, "events against the reference schedule: %u checked, every one on the "
            "first frame of its millisecond\n", checked);

    fprintf(text, "event: engine ms (every cadence), legacy_c6_model ms\n");
    const clock_run_t *legacy = &runs[LEGACY];
    for (uint32_t i = 0; i < exact->events; i += 100u) {
        uint64_t us = exact->event_frame[i] * 1000000u / exact->sample_rate;
        fprintf(text, "%u: %llu.%03llu", i, (unsigned long long)(us / 1000u),
                (unsigned long long)(us % 1000u));
        if (i < legacy->events) {
            uint64_t lus = legacy->event_frame[i] * 1000000u / legacy->sample_rate;
            fprintf(text, " %llu.%03llu\n", (unsigned long long)(lus / 1000u),
                    (unsigned long long)(lus % 1000u));
        } else {
            fprintf(text, " -\n");
        }
    }
    uint32_t last = legacy->events ? legacy->events - 1u : 0u;
    if (legacy->events && last < exact->events && exact->event_frame[last] > 0) {
        fprintf(text, "legacy_c6_model: event %u at %llu ms of audio against %llu ms on the "
                "logical clock: the track takes %llu/1000 of its time\n", last,
                (unsigned long long)(legacy->event_frame[last] * 1000u / legacy->sample_rate),
                (unsigned long long)(exact->event_frame[last] * 1000u / exact->sample_rate),
                (unsigned long long)(legacy->event_frame[last] * 1000u /
                                     exact->event_frame[last]));
    }
    for (size_t r = 0; r < RUNS; ++r) {
        free(runs[r].pcm);
        runs[r].pcm = NULL;
    }
    scenario_output(dir, text, block_name, block, size);
    fclose(text);
}

/* ---- 16-bit samples and interpolation (Phase D increment 5) ------------- */

/* 64 signed 16-bit samples, little-endian: a ramp that reaches both limits. */
static uint8_t g_pcm16_data[64 * 2];

static void pcm16_fill(void) {
    for (int i = 0; i < 64; ++i) {
        int32_t v = i < 32 ? -32768 + i * 2114 : 32767 - (i - 32) * 2114;
        if (i == 0) {
            v = -32768;
        } else if (i == 32) {
            v = 32767;
        }
        uint16_t raw = (uint16_t)(int16_t)v;
        g_pcm16_data[i * 2] = (uint8_t)(raw & 0xff);
        g_pcm16_data[i * 2 + 1] = (uint8_t)(raw >> 8);
    }
}

static int64_t floor_div(int64_t a, int64_t b) {
    int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) {
        q--;
    }
    return q;
}

/* The reference, written from the specification rather than from the
 * mixer: the value of sample i (8-bit: (u - 128) x 256; 16-bit: two
 * little-endian bytes), then, with interpolation, y = a + floor((b - a) x
 * floor(frac / 2) / 32768), b being sample i + 1, loop_start past the end of
 * the loop, or a past the end of a one-shot sample; then the gains: voice,
 * channel, bus (256, an identity, at the default bus volume), and master. */
static int32_t reference_value(const uint8_t *data, bool pcm16, uint32_t i) {
    if (pcm16) {
        return (int16_t)(uint16_t)(data[i * 2] | (data[i * 2 + 1] << 8));
    }
    return ((int32_t)data[i] - 128) * 256;
}

static uint64_t reference_voice(const uint8_t *data, uint32_t length, bool pcm16,
                                bool interpolate, bool loop, uint32_t loop_start,
                                uint32_t loop_end, uint16_t pitch, uint8_t master,
                                int64_t bus_gain, const int16_t *got, size_t frames) {
    uint64_t step = ((uint64_t)pitch << 16) / 1024u;
    uint64_t pos = 0;
    bool active = true;
    uint64_t differ = 0;
    for (size_t k = 0; k < frames; ++k) {
        int64_t y = 0;
        if (active) {
            uint32_t i = (uint32_t)(pos >> 16);
            if (i >= length) {
                active = false;
            } else {
                int64_t a = reference_value(data, pcm16, i);
                y = a;
                if (interpolate) {
                    uint32_t n = i + 1u;
                    if (loop && n >= loop_end) {
                        n = loop_start;
                    } else if (n >= length) {
                        n = i;
                    }
                    int64_t b = reference_value(data, pcm16, n);
                    int64_t w = (int64_t)((pos & 0xffffu) / 2u);
                    y = a + floor_div((b - a) * w, 32768);
                }
                y = floor_div(y * 255, 256);
                y = floor_div(y * 255, 256);
                y = floor_div(y * bus_gain, 256);
                y = floor_div(y * master, 512);
                pos += step;
                if (loop) {
                    while (pos >= ((uint64_t)loop_end << 16)) {
                        pos -= (uint64_t)(loop_end - loop_start) << 16;
                    }
                }
            }
        }
        if (y > 32767) {
            y = 32767;
        } else if (y < -32768) {
            y = -32768;
        }
        if (got[k] != (int16_t)y) {
            differ++;
        }
    }
    return differ;
}

/* One voice alone, mono, every frame against the reference. */
static void pcm16_check(FILE *text, const char *label, uint16_t id, const uint8_t *data,
                        uint32_t length, uint8_t flags, uint32_t loop_start,
                        uint32_t loop_end, uint16_t pitch) {
    static int16_t got[PRG32_AUDIO_MIX_FRAMES * 10];
    engine_start(PRG32_AUDIO_MODE_MONO);
    if (prg32_audio_register_sample(id, data, length, 60, flags, loop_start, loop_end) != 0) {
        fail("register_sample refused a valid sample");
    }
    prg32_audio_play_sample(id, 255, pitch);
    for (int b = 0; b < 10; ++b) {
        prg32_audio_render(&got[b * PRG32_AUDIO_MIX_FRAMES], PRG32_AUDIO_MIX_FRAMES);
    }
    uint64_t differ = reference_voice(
        data, length, (flags & PRG32_AUDIO_SAMPLE_PCM16) != 0,
        (flags & PRG32_AUDIO_SAMPLE_INTERPOLATE) != 0,
        (flags & PRG32_AUDIO_SAMPLE_LOOP) != 0, loop_start, loop_end, pitch,
        g_prg32_audio.master_volume, 256, got, PRG32_AUDIO_MIX_FRAMES * 10);
    fprintf(text, "%s: pitch %u, %u frames, %llu samples differ from the reference\n",
            label, pitch, PRG32_AUDIO_MIX_FRAMES * 10, (unsigned long long)differ);
    if (differ != 0) {
        fail("a 16-bit or interpolated sample differs from the reference");
    }
}

/* AUD0 blocks with one sample, to check that a 16-bit sample's data must hold
 * two bytes per sample. */
static int pcm16_block(uint32_t length, uint8_t flags) {
    static uint8_t block[68];
    memset(block, 0, sizeof(block));
    memcpy(block, "AUD0", 4);
    put_u16(block + 4, 1);        /* version */
    put_u16(block + 6, 40);       /* header size */
    put_u16(block + 8, 1);        /* samples */
    put_u32(block + 16, 40);      /* samples offset */
    put_u32(block + 20, 60);      /* instruments */
    put_u32(block + 24, 60);      /* tracks */
    put_u32(block + 28, 60);      /* events */
    put_u32(block + 32, 60);      /* data: 8 bytes */
    put_u32(block + 36, 68);      /* block size */
    put_u32(block + 40, 0);       /* sample offset */
    put_u32(block + 44, length);
    put_u16(block + 56, 60);      /* base note */
    block[58] = flags;
    return prg32_audio_load_block(block, sizeof(block));
}

static void scenario_pcm16(const char *dir, FILE *text, prg32_audio_mode_t mode,
                           const char *mode_name) {
    static const uint8_t ramp8[16] = {
        128, 144, 160, 176, 192, 208, 224, 240, 255, 224, 192, 160, 128, 96, 64, 32,
    };
    const uint8_t pcm16 = PRG32_AUDIO_SAMPLE_PCM16;
    const uint8_t interp = PRG32_AUDIO_SAMPLE_INTERPOLATE;
    const uint8_t loop = PRG32_AUDIO_SAMPLE_LOOP;
    FILE *out = open_out(dir, "pcm16", mode_name);
    engine_start(mode);
    int r0 = prg32_audio_register_sample(0, g_pcm16_data, 64, 60, pcm16, 0, 0);
    int r1 = prg32_audio_register_sample(1, g_pcm16_data, 64, 60, pcm16 | interp | loop, 8, 64);
    int r2 = prg32_audio_register_sample(2, ramp8, sizeof(ramp8), 60, interp | loop, 4, 16);
    int r3 = prg32_audio_register_sample(3, g_pcm16_data, 64, 60, pcm16 | interp, 0, 0);
    if (mode == PRG32_AUDIO_MODE_MONO) {
        fprintf(text, "register: 16-bit %d, 16-bit looped interpolated %d, 8-bit looped "
                "interpolated %d, 16-bit one-shot interpolated %d\n", r0, r1, r2, r3);
    }
    prg32_audio_play_sample(0, 255, PRG32_AUDIO_PITCH_BASE);
    prg32_audio_play_sample_pan(1, 200, 1536, -40);
    prg32_audio_play_sample_pan(2, 180, 700, 50);
    prg32_audio_play_sample(3, 255, 300);
    render(out, mode, 20);
    prg32_audio_stop_all();
    render(out, mode, 2);
    fclose(out);
}

static void scenario_pcm16_checks(const char *dir) {
    static const uint8_t ramp8[16] = {
        128, 144, 160, 176, 192, 208, 224, 240, 255, 224, 192, 160, 128, 96, 64, 32,
    };
    FILE *text = open_text(dir, "audio_pcm16.txt");
    scenario_pcm16(dir, text, PRG32_AUDIO_MODE_MONO, "mono");
    scenario_pcm16(dir, text, PRG32_AUDIO_MODE_STEREO, "stereo");
    const uint8_t pcm16 = PRG32_AUDIO_SAMPLE_PCM16;
    const uint8_t interp = PRG32_AUDIO_SAMPLE_INTERPOLATE;
    const uint8_t loop = PRG32_AUDIO_SAMPLE_LOOP;
    pcm16_check(text, "16-bit, nearest", 0, g_pcm16_data, 64, pcm16, 0, 0, 1024);
    pcm16_check(text, "16-bit, nearest, looped", 0, g_pcm16_data, 64, pcm16 | loop, 8, 64, 1536);
    pcm16_check(text, "16-bit, interpolated, looped", 0, g_pcm16_data, 64,
                pcm16 | interp | loop, 8, 64, 1536);
    pcm16_check(text, "16-bit, interpolated, one-shot", 0, g_pcm16_data, 64,
                pcm16 | interp, 0, 0, 300);
    pcm16_check(text, "8-bit, interpolated, looped", 0, ramp8, 16, interp | loop, 4, 16, 700);
    pcm16_check(text, "8-bit, interpolated, at the base pitch", 0, ramp8, 16,
                interp | loop, 4, 16, 1024);
    pcm16_check(text, "16-bit, interpolated, highest pitch", 0, g_pcm16_data, 64,
                pcm16 | interp | loop, 0, 64, 65535);

    engine_start(PRG32_AUDIO_MODE_MONO);
    int fits = pcm16_block(4, pcm16);
    int past = pcm16_block(5, pcm16);
    int eight = pcm16_block(5, 0);
    int huge = pcm16_block(0xffffffffu, pcm16);
    fprintf(text, "load_block, 8 data bytes: 4 16-bit samples %d, 5 16-bit samples %d, "
            "5 8-bit samples %d, 0xffffffff 16-bit samples %d\n", fits, past, eight, huge);
    if (fits != 0 || past != -1 || eight != 0 || huge != -1) {
        fail("a 16-bit sample's data is not checked at two bytes per sample");
    }
    fclose(text);
}

/* ---- Buses and lost voices (Phase D increment 6) ------------------------ */

static void buses_expect(FILE *text, const char *label, uint32_t stolen,
                         uint32_t overridden, uint32_t dropped) {
    uint32_t got[3] = {
        prg32_audio_loss_count(PRG32_AUDIO_LOSS_STOLEN),
        prg32_audio_loss_count(PRG32_AUDIO_LOSS_OVERRIDDEN),
        prg32_audio_loss_count(PRG32_AUDIO_LOSS_DROPPED),
    };
    fprintf(text, "%s: stolen %u, overridden %u, dropped %u, free voices %u\n", label,
            (unsigned)got[0], (unsigned)got[1], (unsigned)got[2],
            (unsigned)prg32_audio_free_voices());
    if (got[0] != stolen || got[1] != overridden || got[2] != dropped) {
        fail("a lost voice was not counted, or counted wrongly");
    }
}

/* The bus gain against the reference: one looped 16-bit voice alone, mono,
 * every frame, with the reference's gain v + floor(v / 128). */
static void buses_gain_check(FILE *text, uint8_t volume) {
    static int16_t got[PRG32_AUDIO_MIX_FRAMES * 4];
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_register_sample(0, g_pcm16_data, 64, 60,
                                PRG32_AUDIO_SAMPLE_PCM16 | PRG32_AUDIO_SAMPLE_LOOP, 0, 64);
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_SFX, volume);
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_MUSIC, 0); /* must not touch SFX */
    prg32_audio_play_sample(0, 255, 1536);
    for (int b = 0; b < 4; ++b) {
        prg32_audio_render(&got[b * PRG32_AUDIO_MIX_FRAMES], PRG32_AUDIO_MIX_FRAMES);
    }
    uint64_t differ = reference_voice(g_pcm16_data, 64, true, false, true, 0, 64, 1536,
                                      g_prg32_audio.master_volume,
                                      (int64_t)volume + volume / 128, got,
                                      PRG32_AUDIO_MIX_FRAMES * 4);
    fprintf(text, "SFX bus volume %u: %u frames, %llu samples differ from the reference\n",
            volume, PRG32_AUDIO_MIX_FRAMES * 4, (unsigned long long)differ);
    if (differ != 0) {
        fail("the bus gain differs from the reference");
    }
}

/* A synth note rendered on the music bus at volume 255 equals the same note
 * on the SFX bus (unity), and at volume 0 is silent. */
static void buses_synth_check(FILE *text) {
    static int16_t sfx[PRG32_AUDIO_MIX_FRAMES * 4];
    static int16_t music[PRG32_AUDIO_MIX_FRAMES * 4];
    const prg32_instrument_desc_t saw = {PRG32_AUDIO_SYNTH_SAW(8, 3), 200, 0, 2, 10, 200, 30};
    int16_t *outs[3] = {sfx, music, music};
    uint8_t volumes[3] = {255, 255, 0};
    uint64_t differ = 0;
    uint64_t loud = 0;
    for (int run = 0; run < 3; ++run) {
        engine_start(PRG32_AUDIO_MODE_MONO);
        prg32_audio_register_instrument(3, &saw);
        if (run > 0) {
            prg32_audio_set_channel_bus(2, PRG32_AUDIO_BUS_MUSIC);
            prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_MUSIC, volumes[run]);
        }
        prg32_audio_note_on(2, 3, 57, 220);
        for (int b = 0; b < 4; ++b) {
            prg32_audio_render(&outs[run][b * PRG32_AUDIO_MIX_FRAMES], PRG32_AUDIO_MIX_FRAMES);
        }
        for (size_t k = 0; k < PRG32_AUDIO_MIX_FRAMES * 4u; ++k) {
            if (run == 1 && music[k] != sfx[k]) {
                differ++;
            }
            if (run == 2 && music[k] != 0) {
                loud++;
            }
        }
    }
    fprintf(text, "synth on the music bus: at 255 %llu samples differ from the SFX bus, "
            "at 0 %llu samples not silent\n", (unsigned long long)differ,
            (unsigned long long)loud);
    if (differ != 0 || loud != 0) {
        fail("the music bus does not scale a synth voice");
    }
}

/* Music from the tracker and SFX from cartridge calls, then the two bus
 * volumes changed while both play. */
static void scenario_buses(const char *dir, prg32_audio_mode_t mode, const char *mode_name) {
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
    FILE *out = open_out(dir, "buses", mode_name);
    engine_start(mode);
    prg32_audio_register_instrument(1, &square);
    prg32_audio_register_instrument(2, &tri);
    prg32_audio_register_sample(0, g_pcm16_data, 64, 60,
                                PRG32_AUDIO_SAMPLE_PCM16 | PRG32_AUDIO_SAMPLE_LOOP, 0, 64);
    prg32_audio_register_track(0, music, sizeof(music) / sizeof(music[0]));
    prg32_audio_play_track(0);
    prg32_audio_play_sample_pan(0, 180, 2048, -30);
    render(out, mode, 10);
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_MUSIC, 96);
    render(out, mode, 10);
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_SFX, 40);
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_MUSIC, 255);
    render(out, mode, 10);
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_SFX, 0);
    render(out, mode, 10);
    prg32_audio_stop_track();
    prg32_audio_stop_all();
    fclose(out);
}

static void scenario_buses_checks(const char *dir) {
    FILE *text = open_text(dir, "audio_buses.txt");
    scenario_buses(dir, PRG32_AUDIO_MODE_MONO, "mono");
    scenario_buses(dir, PRG32_AUDIO_MODE_STEREO, "stereo");

    /* Power-on settings. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    int defaults = g_prg32_audio.bus_volume[PRG32_AUDIO_BUS_MUSIC] == 255 &&
                   g_prg32_audio.bus_volume[PRG32_AUDIO_BUS_SFX] == 255;
    for (uint8_t ch = 0; ch < CONFIG_PRG32_AUDIO_MAX_VOICES; ++ch) {
        defaults = defaults && g_prg32_audio.channel_bus[ch] == PRG32_AUDIO_BUS_SFX;
    }
    fprintf(text, "power-on: bus volumes 255, every channel on the SFX bus: %s\n",
            defaults ? "yes" : "no");
    if (!defaults) {
        fail("the buses do not start at unity on the SFX bus");
    }
    buses_expect(text, "power-on", 0, 0, 0);

    /* Finding 1: nine samples on eight voices; the ninth takes voice 0. */
    int channels[9];
    for (int i = 0; i < 9; ++i) {
        channels[i] = prg32_audio_play_sample(62, 200, PRG32_AUDIO_PITCH_BASE);
    }
    fprintf(text, "play_sample x 9 -> channels %d %d %d %d %d %d %d %d %d\n", channels[0],
            channels[1], channels[2], channels[3], channels[4], channels[5], channels[6],
            channels[7], channels[8]);
    if (channels[7] != 7 || channels[8] != 0) {
        fail("play_sample no longer takes voice 0 when every voice is busy");
    }
    buses_expect(text, "after the ninth play_sample", 1, 0, 0);
    prg32_audio_stop_all();
    buses_expect(text, "after stop_all", 1, 0, 0);

    /* The tracker's voices are on the music bus; a cartridge note on their
     * channel overrides one, a second cartridge note on it does not. */
    static const prg32_audio_event_t one_note[] = {
        {0, PRG32_AUDIO_CMD_NOTE_ON, 0, 60},
        {0, PRG32_AUDIO_CMD_PLAY_SAMPLE, 62, 100},
        {8, PRG32_AUDIO_CMD_END, 0, 0},
    };
    prg32_audio_register_track(0, one_note, 3);
    prg32_audio_play_track(0);
    int16_t scratch[PRG32_AUDIO_MIX_FRAMES];
    prg32_audio_render(scratch, PRG32_AUDIO_MIX_FRAMES);
    fprintf(text, "tracker NOTE_ON channel 0 bus %u, PLAY_SAMPLE channel 1 bus %u\n",
            g_prg32_audio.voices[0].bus, g_prg32_audio.voices[1].bus);
    if (g_prg32_audio.voices[0].bus != PRG32_AUDIO_BUS_MUSIC ||
        g_prg32_audio.voices[1].bus != PRG32_AUDIO_BUS_MUSIC) {
        fail("a tracker voice is not on the music bus");
    }
    prg32_audio_stop_track();
    prg32_audio_note_on(0, PRG32_DEFAULT_INSTRUMENT_ID, 64, 200);
    prg32_audio_note_on(0, PRG32_DEFAULT_INSTRUMENT_ID, 67, 200);
    buses_expect(text, "two cartridge notes on the tracker's channel 0", 1, 1, 0);

    /* A channel moved to the music bus: its notes no longer override music,
     * and an SFX note then overrides it. Out-of-range arguments do nothing. */
    prg32_audio_set_channel_bus(3, PRG32_AUDIO_BUS_MUSIC);
    prg32_audio_note_on(3, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200);
    prg32_audio_set_channel_bus(3, PRG32_AUDIO_BUS_SFX);
    prg32_audio_note_on(3, PRG32_DEFAULT_INSTRUMENT_ID, 62, 200);
    prg32_audio_set_channel_bus(CONFIG_PRG32_AUDIO_MAX_VOICES, PRG32_AUDIO_BUS_MUSIC);
    prg32_audio_set_channel_bus(4, PRG32_AUDIO_BUS_COUNT);
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_COUNT, 0);
    fprintf(text, "out-of-range set_channel_bus and set_bus_volume: channel 4 bus %u, "
            "bus volumes %u %u, loss_count(3) %u\n", g_prg32_audio.channel_bus[4],
            g_prg32_audio.bus_volume[0], g_prg32_audio.bus_volume[1],
            (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_KINDS));
    if (g_prg32_audio.channel_bus[4] != PRG32_AUDIO_BUS_SFX ||
        g_prg32_audio.bus_volume[0] != 255 || g_prg32_audio.bus_volume[1] != 255 ||
        prg32_audio_loss_count(PRG32_AUDIO_LOSS_KINDS) != 0) {
        fail("an out-of-range bus argument changed the engine");
    }
    buses_expect(text, "music note then SFX note on channel 3", 1, 2, 0);

    /* Finding 2 and 3: drops, now counted. */
    prg32_audio_note_on(CONFIG_PRG32_AUDIO_MAX_VOICES, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200);
    prg32_audio_note_on(5, 9, 60, 200);
    int missing = prg32_audio_play_sample(5, 200, PRG32_AUDIO_PITCH_BASE);
    prg32_audio_note(6, 9, 60, 200, 100);
    fprintf(text, "play_sample(unregistered 5) -> %d\n", missing);
    buses_expect(text, "channel past the voices, two unregistered instruments, "
                 "a missing sample", 1, 2, 4);

    /* A cartridge load starts the buses and counters again. */
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_MUSIC, 10);
    prg32_audio_set_channel_bus(2, PRG32_AUDIO_BUS_MUSIC);
    prg32_audio_clear_assets();
    fprintf(text, "after clear_assets: music bus %u, channel 2 bus %u\n",
            g_prg32_audio.bus_volume[PRG32_AUDIO_BUS_MUSIC], g_prg32_audio.channel_bus[2]);
    if (g_prg32_audio.bus_volume[PRG32_AUDIO_BUS_MUSIC] != 255 ||
        g_prg32_audio.channel_bus[2] != PRG32_AUDIO_BUS_SFX) {
        fail("a cartridge load keeps the previous cartridge's buses");
    }
    buses_expect(text, "after clear_assets", 0, 0, 0);

    static const uint8_t volumes[] = {0, 1, 64, 127, 128, 200, 254, 255};
    for (size_t i = 0; i < sizeof(volumes); ++i) {
        buses_gain_check(text, volumes[i]);
    }
    buses_synth_check(text);
    fclose(text);
}

/* ---- Scheduled commands (Phase D increment 7) --------------------------- */

/* Render `frames` frames in pieces of `piece` into `buffer`, or, with a NULL
 * buffer, into a scratch buffer that is thrown away (pieces of at most
 * SCRATCH_FRAMES then). */
#define SCRATCH_FRAMES 2048u
static void render_frames(int16_t *buffer, size_t frames, size_t piece) {
    static int16_t scratch[SCRATCH_FRAMES * 2];
    size_t channels = g_prg32_audio.config.mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
    size_t done = 0;
    if (!buffer && piece > SCRATCH_FRAMES) {
        piece = SCRATCH_FRAMES;
    }
    while (done < frames) {
        size_t run = frames - done < piece ? frames - done : piece;
        prg32_audio_render(buffer ? &buffer[done * channels] : scratch, run);
        done += run;
    }
}

/* The reference for a call scheduled at engine millisecond m: it acts from
 * the first frame of m, ceil(m x rate / 1000) frames after the reset. */
static uint64_t first_frame_of_ms(uint64_t ms) {
    return (ms * PRG32_AUDIO_ENGINE_RATE + 999u) / 1000u;
}

/* Render one frame at a time until `channel` starts; the engine frame count
 * at that moment is the first frame the voice is mixed into. */
static uint64_t frame_voice_starts(uint8_t channel, uint32_t limit) {
    int16_t one[2];
    for (uint32_t i = 0; i < limit; ++i) {
        if (g_prg32_audio.voices[channel].active) {
            return g_prg32_audio.rendered_frames;
        }
        prg32_audio_render(one, 1);
    }
    return g_prg32_audio.voices[channel].active ? g_prg32_audio.rendered_frames : 0;
}

static void schedule_expect(FILE *text, const char *label, uint32_t late, uint32_t full) {
    uint32_t got_late = prg32_audio_loss_count(PRG32_AUDIO_LOSS_LATE);
    uint32_t got_full = prg32_audio_loss_count(PRG32_AUDIO_LOSS_QUEUE_FULL);
    fprintf(text, "%s: late %u, queue full %u, queued %u\n", label, (unsigned)got_late,
            (unsigned)got_full, (unsigned)g_prg32_audio.scheduled_count);
    if (got_late != late || got_full != full) {
        fail("a late or refused scheduled call was not counted, or counted wrongly");
    }
}

/* A pattern of 24 calls queued 300 frames in: notes with and without a
 * duration, a note off, samples with pan, two calls in the same millisecond
 * on one channel, and calls queued out of time order. */
static void schedule_pattern(void) {
    uint32_t t = prg32_audio_clock_ms();
    static const prg32_instrument_desc_t pluck = {
        PRG32_AUDIO_SYNTH_PULSE(6, 11, 1), 190, -10, 1, 30, 120, 25,
    };
    prg32_audio_register_instrument(1, &pluck);
    prg32_audio_register_sample(0, g_pcm16_data, 64, 60,
                                PRG32_AUDIO_SAMPLE_PCM16 | PRG32_AUDIO_SAMPLE_LOOP, 0, 64);
    static const uint8_t melody[8] = {60, 64, 67, 72, 71, 67, 64, 62};
    for (uint32_t i = 0; i < 8; ++i) {
        prg32_audio_note_at(t + 7u + i * 113u, 1, 1, melody[i], 200, 90);
    }
    for (uint32_t i = 0; i < 6; ++i) {
        prg32_audio_play_sample_at(t + 50u + i * 151u, 0, 150, (uint16_t)(1024u + i * 256u),
                                   (int8_t)(i * 20 - 50));
    }
    prg32_audio_note_at(t + 400u, 2, PRG32_DEFAULT_INSTRUMENT_ID, 48, 220, 0);
    prg32_audio_note_off_at(t + 777u, 2);
    prg32_audio_note_at(t + 333u, 3, 1, 55, 180, 0);   /* same ms, same channel: */
    prg32_audio_note_at(t + 333u, 3, 1, 79, 180, 200); /* the later call wins */
    prg32_audio_note_at(t + 900u, 4, 1, 84, 160, 50);  /* queued before ... */
    prg32_audio_note_at(t + 600u, 4, 1, 36, 160, 50);  /* ... an earlier one */
    prg32_audio_play_sample_at(t + 1u, 0, 120, 2048, 0);
    prg32_audio_note_at(t + 1u, 5, 1, 66, 150, 30);
    prg32_audio_note_at(t + 1200u, 6, 9, 60, 200, 0);  /* unregistered: dropped */
    prg32_audio_note_at(t + 1300u, 1, 1, 60, 200, 300);
}

static void scenario_schedule(const char *dir, FILE *text, prg32_audio_mode_t mode,
                              const char *mode_name) {
    static int16_t reference[2 * PRG32_AUDIO_ENGINE_RATE * 2];
    static int16_t other[2 * PRG32_AUDIO_ENGINE_RATE * 2];
    static const size_t pieces[] = {441, 128, 97, 1};
    size_t channels = mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
    size_t frames = 2u * PRG32_AUDIO_ENGINE_RATE;
    for (size_t p = 0; p < sizeof(pieces) / sizeof(pieces[0]); ++p) {
        int16_t *out = p == 0 ? reference : other;
        engine_start(mode);
        render_frames(out, 300, pieces[p]);
        schedule_pattern();
        render_frames(&out[300 * channels], frames - 300, pieces[p]);
        if (p == 0) {
            FILE *pcm = open_out(dir, "schedule", mode_name);
            write_pcm(pcm, reference, frames * channels);
            fclose(pcm);
            continue;
        }
        uint64_t differ = 0;
        for (size_t i = 0; i < frames * channels; ++i) {
            differ += reference[i] != other[i];
        }
        fprintf(text, "%s, %zu-frame buffers: %llu samples differ from 441-frame buffers\n",
                mode_name, pieces[p], (unsigned long long)differ);
        if (differ != 0) {
            fail("a scheduled call depends on the buffer size");
        }
    }
}

static void scenario_schedule_checks(const char *dir) {
    FILE *text = open_text(dir, "audio_schedule.txt");
    scenario_schedule(dir, text, PRG32_AUDIO_MODE_MONO, "mono");
    scenario_schedule(dir, text, PRG32_AUDIO_MODE_STEREO, "stereo");

    /* Every call acts from the first frame of its millisecond, queued at any
     * point inside a millisecond. */
    static const uint32_t ahead[] = {1, 2, 7, 37, 1000};
    uint32_t cases = 0;
    uint32_t wrong = 0;
    for (uint32_t offset = 0; offset < 23; offset += 5) {
        for (size_t a = 0; a < sizeof(ahead) / sizeof(ahead[0]); ++a) {
            engine_start(PRG32_AUDIO_MODE_MONO);
            render_frames(NULL, 1000 + offset, 1000 + offset);
            uint32_t m = prg32_audio_clock_ms() + ahead[a];
            prg32_audio_note_at(m, 2, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200, 0);
            uint64_t got = frame_voice_starts(2, 30000);
            cases++;
            if (got != first_frame_of_ms(m)) {
                wrong++;
                fprintf(text, "  at ms %u: first frame %llu, expected %llu\n", m,
                        (unsigned long long)got, (unsigned long long)first_frame_of_ms(m));
            }
        }
    }
    fprintf(text, "first frame of the scheduled millisecond: %u cases, %u wrong\n", cases, wrong);
    if (wrong != 0) {
        fail("a scheduled call does not act on the first frame of its millisecond");
    }

    /* Order: two samples in one millisecond start in queue order; calls queued
     * out of time order run in time order. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    uint32_t t = prg32_audio_clock_ms();
    prg32_audio_play_sample_at(t + 5, 62, 100, 3072, 0);
    prg32_audio_play_sample_at(t + 3, 62, 100, 1024, 0);
    prg32_audio_play_sample_at(t + 3, 62, 100, 2048, 0);
    render_frames(NULL, 300, 300);
    uint32_t steps[3] = {g_prg32_audio.voices[0].step_fp >> 16 << 10,
                         g_prg32_audio.voices[1].step_fp >> 16 << 10,
                         g_prg32_audio.voices[2].step_fp >> 16 << 10};
    fprintf(text, "voices 0, 1, 2 play pitches %u %u %u\n", steps[0], steps[1], steps[2]);
    if (steps[0] != 1024 || steps[1] != 2048 || steps[2] != 3072) {
        fail("scheduled calls do not run in time order, then queue order");
    }

    /* Late calls: due now or before, they act at the next millisecond. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    render_frames(NULL, 2000, 2000);
    uint32_t now = prg32_audio_clock_ms();
    int late_now = prg32_audio_note_at(now, 3, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200, 0);
    int late_past = prg32_audio_note_at(now - 10u, 4, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200, 0);
    uint64_t late_frame = frame_voice_starts(3, 100);
    fprintf(text, "late calls at ms %u and %u -> %d %d; first frame %llu (ms %u starts at %llu), "
            "channel 4 %s\n", now, now - 10u, late_now, late_past,
            (unsigned long long)late_frame, now + 1u,
            (unsigned long long)first_frame_of_ms(now + 1u),
            g_prg32_audio.voices[4].active ? "playing" : "silent");
    if (late_now != 0 || late_past != 0 || late_frame != first_frame_of_ms(now + 1u) ||
        !g_prg32_audio.voices[4].active) {
        fail("a late scheduled call does not act at the next millisecond");
    }
    schedule_expect(text, "after two late calls", 2, 0);

    /* A full queue refuses the next call; stop_all forgets the queue. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    now = prg32_audio_clock_ms();
    int accepted = 0;
    for (uint32_t i = 0; i < PRG32_AUDIO_SCHEDULE_SLOTS; ++i) {
        accepted += prg32_audio_note_at(now + 50u, (uint8_t)(i % 8u),
                                        PRG32_DEFAULT_INSTRUMENT_ID, 60, 200, 0) == 0;
    }
    int refused = prg32_audio_play_sample_at(now + 50u, 62, 200, 1024, 0);
    fprintf(text, "%d calls queued, call %u -> %d\n", accepted,
            (unsigned)PRG32_AUDIO_SCHEDULE_SLOTS + 1u, refused);
    if (accepted != (int)PRG32_AUDIO_SCHEDULE_SLOTS || refused != -1) {
        fail("the schedule queue does not hold exactly its slots");
    }
    schedule_expect(text, "after a full queue", 0, 1);
    prg32_audio_stop_all();
    render_frames(NULL, 4410, 441);
    uint32_t free_voices = prg32_audio_free_voices();
    schedule_expect(text, "after stop_all and 200 ms", 0, 1);
    fprintf(text, "free voices after stop_all: %u\n", (unsigned)free_voices);
    if (free_voices != g_prg32_audio.max_voices || g_prg32_audio.scheduled_count != 0) {
        fail("stop_all leaves scheduled calls behind");
    }

    /* A cartridge load forgets the queue and the counters. */
    prg32_audio_note_at(prg32_audio_clock_ms() + 10u, 0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200, 0);
    prg32_audio_clear_assets();
    schedule_expect(text, "after clear_assets", 0, 0);
    if (g_prg32_audio.scheduled_count != 0) {
        fail("a cartridge load keeps the previous cartridge's scheduled calls");
    }

    /* The engine clock wraps after 2^32 ms; a call 20 ms ahead across the wrap
     * still waits 20 ms. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    g_prg32_audio.clock_ms = 0xfffffff0u;
    prg32_audio_note_at(0xfffffff0u + 20u, 5, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200, 0);
    uint64_t start = g_prg32_audio.rendered_frames;
    uint64_t wrap_frame = frame_voice_starts(5, 2000);
    fprintf(text, "across the clock wrap: started %llu frames later (20 ms = %llu)\n",
            (unsigned long long)(wrap_frame - start),
            (unsigned long long)first_frame_of_ms(20));
    if (wrap_frame - start != first_frame_of_ms(20)) {
        fail("a scheduled call is wrong across the clock wrap");
    }
    fclose(text);
}

/* ---- Voices and reserves (Phase D increment 8) ---------------------------- */

/* Sample 62, the default looped wave: a voice playing it never ends by
 * itself, so only the calls below change which voices play. */
#define RESERVE_SAMPLE 62u

static void reserve_line(FILE *text, const char *what) {
    fprintf(text, "%s: music %u, sfx %u, free %u; stolen %u overridden %u dropped %u reserved %u\n",
            what, prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC),
            prg32_audio_bus_voices(PRG32_AUDIO_BUS_SFX), prg32_audio_free_voices(),
            prg32_audio_loss_count(PRG32_AUDIO_LOSS_STOLEN),
            prg32_audio_loss_count(PRG32_AUDIO_LOSS_OVERRIDDEN),
            prg32_audio_loss_count(PRG32_AUDIO_LOSS_DROPPED),
            prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED));
}

static void expect_int(int got, int want, const char *what) {
    if (got != want) {
        fprintf(stderr, "%s: got %d, expected %d\n", what, got, want);
        fail("a voice or reserve call returned the wrong result");
    }
}

/* Fill every channel with a looped note on the music bus, as a cartridge
 * playing its music on channels moved to the music bus does. */
static void fill_music(uint8_t channels) {
    for (uint8_t c = 0; c < channels; ++c) {
        prg32_audio_set_channel_bus(c, PRG32_AUDIO_BUS_MUSIC);
        prg32_audio_note_on(c, PRG32_DEFAULT_INSTRUMENT_ID, (uint8_t)(48 + c), 120);
    }
}

static uint32_t g_lcg = 12345u;
static uint32_t lcg(uint32_t range) {
    g_lcg = g_lcg * 1103515245u + 12345u;
    return (g_lcg >> 16) % range;
}

/* The legacy allocation rule, written separately: the first inactive voice,
 * else voice 0. */
static int legacy_free_voice(void) {
    for (uint8_t i = 0; i < g_prg32_audio.max_voices; ++i) {
        if (!g_prg32_audio.voices[i].active) {
            return i;
        }
    }
    return 0;
}

/* True when the free voices cover every voice a bus is still owed. */
static int owed_covered(void) {
    uint32_t owed = 0;
    for (uint8_t b = 0; b < PRG32_AUDIO_BUS_COUNT; ++b) {
        uint8_t playing = prg32_audio_bus_voices(b);
        if (g_prg32_audio.reserve[b] > playing) {
            owed += g_prg32_audio.reserve[b] - playing;
        }
    }
    return prg32_audio_free_voices() >= owed;
}

/* Random starts and stops on both buses, with the reserves changed from time
 * to time. After every step: a bus that started a voice while below its
 * reserve gained one; no start cut the other bus below its reserve or gave
 * away a free voice a reserve was owed; with both reserves 0, play_sample
 * chose the legacy voice. Returns the steps checked. */
static uint32_t reserve_random(FILE *text, uint32_t steps) {
    uint32_t below_starts = 0, legacy_checks = 0, refused = 0;
    for (uint32_t step = 0; step < steps; ++step) {
        if (lcg(40) == 0) {
            uint8_t bus = (uint8_t)lcg(2);
            uint8_t count = (uint8_t)lcg((uint32_t)g_prg32_audio.max_voices + 2u);
            int ok = prg32_audio_reserve_voices(bus, count);
            int fits = (uint32_t)count + g_prg32_audio.reserve[1u - bus] <= g_prg32_audio.max_voices;
            expect_int(ok, fits ? 0 : -1, "random reserve");
            continue;
        }
        if (lcg(400) == 0) {
            prg32_audio_reserve_voices(PRG32_AUDIO_BUS_MUSIC, 0);
            prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 0);
        }
        uint8_t bus = (uint8_t)lcg(2);
        uint8_t other = (uint8_t)(1u - bus);
        uint8_t before_bus = prg32_audio_bus_voices(bus);
        uint8_t before_other = prg32_audio_bus_voices(other);
        uint8_t reserve_bus = g_prg32_audio.reserve[bus];
        uint8_t reserve_other = g_prg32_audio.reserve[other];
        uint32_t op = lcg(10);
        int got = 0;
        int covered_before = owed_covered();
        if (op < 5) {
            int legacy = legacy_free_voice();
            got = prg32_audio_play_sample_bus(RESERVE_SAMPLE, 100, 1024, 0, bus);
            if (reserve_bus == 0 && reserve_other == 0) {
                legacy_checks++;
                expect_int(got, legacy, "play_sample with no reserve (legacy voice)");
            }
            if (before_bus < reserve_bus) {
                below_starts++;
                if (got < 0 || prg32_audio_bus_voices(bus) != before_bus + 1u) {
                    fail("a bus below its reserve did not gain a voice");
                }
            }
        } else if (op < 8) {
            uint8_t channel = (uint8_t)lcg(g_prg32_audio.max_voices);
            prg32_audio_note_on_bus(channel, PRG32_DEFAULT_INSTRUMENT_ID, 60, 100, bus);
        } else {
            prg32_audio_stop_channel((int)lcg(g_prg32_audio.max_voices));
            continue;
        }
        if (got < 0) {
            refused++;
        }
        if (covered_before && !owed_covered()) {
            fail("a start gave away a free voice a reserve was owed");
        }
        uint8_t after_other = prg32_audio_bus_voices(other);
        uint8_t floor_other = before_other < reserve_other ? before_other : reserve_other;
        if (after_other < floor_other) {
            fail("a start cut the other bus below its reserve");
        }
    }
    fprintf(text, "random (%u voices, %u steps): %u starts below the reserve all gained a voice; "
            "%u play_sample calls with no reserve chose the legacy voice; no start cut into a reserve; "
            "%u refused\n", g_prg32_audio.max_voices, steps, below_starts, legacy_checks, refused);
    return steps;
}

/* Music on a track, effects from the cartridge with two voices reserved. */
static void scenario_reserve_pcm(const char *dir, prg32_audio_mode_t mode, const char *mode_name) {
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
    FILE *out = open_out(dir, "reserve", mode_name);
    engine_start(mode);
    for (uint8_t i = 1; i < 8; ++i) {
        prg32_audio_register_instrument(i, &g_prg32_audio.instruments[PRG32_DEFAULT_INSTRUMENT_ID].desc);
    }
    prg32_audio_register_sample(0, g_pcm16_data, 64, 60,
                                PRG32_AUDIO_SAMPLE_PCM16 | PRG32_AUDIO_SAMPLE_LOOP, 0, 64);
    prg32_audio_register_track(0, music, sizeof(music) / sizeof(music[0]));
    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 2);
    prg32_audio_play_track(0);
    render(out, mode, 5);
    prg32_audio_play_sample_pan(0, 200, 2048, -40);
    render(out, mode, 5);
    prg32_audio_play_sample_pan(0, 200, 3072, 40);
    render(out, mode, 10);
    prg32_audio_stop_track();
    prg32_audio_stop_all();
    fclose(out);
}

static void scenario_reserve_checks(const char *dir) {
    FILE *text = open_text(dir, "audio_reserve.txt");
    scenario_reserve_pcm(dir, PRG32_AUDIO_MODE_MONO, "mono");
    scenario_reserve_pcm(dir, PRG32_AUDIO_MODE_STEREO, "stereo");

    /* The calls. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    fprintf(text, "voice_count %u\n", prg32_audio_voice_count());
    expect_int(prg32_audio_voice_count(), 8, "voice_count");
    expect_int(prg32_audio_reserve_voices(2, 1), -1, "reserve on bus 2");
    expect_int(prg32_audio_reserve_voices(PRG32_AUDIO_BUS_MUSIC, 6), 0, "reserve music 6");
    expect_int(prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 3), -1, "reserve sfx 3 over 6");
    expect_int(g_prg32_audio.reserve[PRG32_AUDIO_BUS_SFX], 0, "sfx reserve after a refusal");
    expect_int(prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 2), 0, "reserve sfx 2");
    expect_int(prg32_audio_bus_voices(2), 0, "bus_voices(2)");
    fprintf(text, "reserve: bus 2 -1; music 6 then sfx 3 -1 (unchanged), sfx 2 0\n");

    /* A reserve set while every voice plays music: the SFX bus takes its two
     * voices from the music, then replaces its own. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    fill_music(8);
    reserve_line(text, "8 music voices");
    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 2);
    int a = prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024);
    int b = prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024);
    int c = prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024);
    fprintf(text, "sfx reserve 2, play_sample x3 -> %d %d %d\n", a, b, c);
    reserve_line(text, "after");
    expect_int(a, 0, "first sfx");
    expect_int(b, 1, "second sfx (from the music)");
    expect_int(c, 0, "third sfx (its own voice)");

    /* The music cannot take the reserved voices back. */
    prg32_audio_note_on(0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 120);
    prg32_audio_note(1, PRG32_DEFAULT_INSTRUMENT_ID, 62, 120, 50);
    prg32_audio_note_off_bus(1, PRG32_AUDIO_BUS_MUSIC);
    reserve_line(text, "music note_on 0, note 1, tracker note-off 1");
    if (g_prg32_audio.voices[0].bus != PRG32_AUDIO_BUS_SFX ||
        g_prg32_audio.voices[1].bus != PRG32_AUDIO_BUS_SFX ||
        !g_prg32_audio.voices[1].active || g_prg32_audio.voices[1].duration_left_ms != -1 ||
        prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED) != 3) {
        fail("the music cut or timed a reserved SFX voice");
    }
    prg32_audio_note_off(1);
    fprintf(text, "cartridge note_off 1: voice 1 active %d\n", g_prg32_audio.voices[1].active);

    /* Free voices owed to the SFX bus are not given to the music. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 2);
    fill_music(7);
    reserve_line(text, "sfx reserve 2, music on channels 0-6");
    expect_int(prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC), 6, "music voices with 2 owed");
    int music_free = prg32_audio_play_sample_bus(RESERVE_SAMPLE, 100, 1024, 0, PRG32_AUDIO_BUS_MUSIC);
    fprintf(text, "a music play_sample with the 2 free voices owed -> %d (its own voice)\n", music_free);
    expect_int(music_free, 0, "music play_sample does not take an owed voice");
    expect_int(prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024), 6, "sfx takes an owed voice");
    expect_int(prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024), 7, "sfx takes the other");

    /* A track's NOTE_OFF does not stop a reserved SFX voice on its channel. */
    static const prg32_audio_event_t off_track[] = {
        {0, PRG32_AUDIO_CMD_NOTE_OFF, 1, 0},
        {4, PRG32_AUDIO_CMD_END, 0, 0},
    };
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 2);
    prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024);
    prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024);
    prg32_audio_register_track(0, off_track, 2);
    prg32_audio_play_track(0);
    render_frames(NULL, 441, 441);
    fprintf(text, "track NOTE_OFF 1 over a reserved SFX voice: active %d, reserved %u\n",
            g_prg32_audio.voices[1].active, prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED));
    if (!g_prg32_audio.voices[1].active ||
        prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED) != 1) {
        fail("a track's NOTE_OFF stopped a reserved SFX voice");
    }

    /* A music reserve keeps play_sample off the music: it steals its own. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_MUSIC, 6);
    fill_music(6);
    a = prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024);
    b = prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024);
    c = prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024);
    fprintf(text, "music reserve 6, 6 music voices, play_sample x3 -> %d %d %d (legacy: 6 7 0)\n", a, b, c);
    reserve_line(text, "after");
    expect_int(c, 6, "a full engine steals the SFX bus's own voice");
    expect_int(prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC), 6, "music voices kept");

    /* Every voice reserved to the music: play_sample is refused. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_MUSIC, 8);
    fill_music(8);
    expect_int(prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024), -1, "play_sample with every voice reserved");
    reserve_line(text, "music reserve 8, 8 music voices, play_sample");
    expect_int((int)prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED), 1, "refusal counted");

    /* A cartridge load returns the reserves to 0. */
    prg32_audio_clear_assets();
    fprintf(text, "after clear_assets: reserves %u %u, reserved %u\n",
            g_prg32_audio.reserve[0], g_prg32_audio.reserve[1],
            prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED));
    if (g_prg32_audio.reserve[0] || g_prg32_audio.reserve[1] ||
        prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED)) {
        fail("a cartridge load keeps the previous cartridge's reserves");
    }

    engine_start(PRG32_AUDIO_MODE_MONO);
    reserve_random(text, 20000);
    fclose(text);
}

#if CONFIG_PRG32_AUDIO_MAX_VOICES >= 32
/* The ESP32-P4's 32 voices (only in the 32-voice build). */
static void scenario_voices32(const char *dir, const uint8_t *block, size_t block_size) {
    FILE *text = open_text(dir, "audio_voices32.txt");
    g_harness_voices = 32;

    engine_start(PRG32_AUDIO_MODE_MONO);
    fprintf(text, "voice_count %u\n", prg32_audio_voice_count());
    expect_int(prg32_audio_voice_count(), 32, "voice_count");
    int last = -2;
    for (int i = 0; i < 32; ++i) {
        last = prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024);
        expect_int(last, i, "play_sample on 32 voices");
    }
    int full = prg32_audio_play_sample(RESERVE_SAMPLE, 100, 1024);
    fprintf(text, "play_sample x33 -> 0..%d, then %d; stolen %u\n", last, full,
            prg32_audio_loss_count(PRG32_AUDIO_LOSS_STOLEN));
    expect_int(full, 0, "33rd play_sample");

    /* The tracker keeps to channels 0-7: NOTE_ON 9 plays on channel 1, and
     * NOTE_OFF, SET_VOLUME, SET_PAN on channel 9 do nothing. */
    static const prg32_audio_event_t track[] = {
        {0, PRG32_AUDIO_CMD_NOTE_ON, 9, 60},
        {0, PRG32_AUDIO_CMD_NOTE_OFF, 10, 0},
        {0, PRG32_AUDIO_CMD_SET_VOLUME, 10, 7},
        {0, PRG32_AUDIO_CMD_SET_PAN, 10, 30},
        {4, PRG32_AUDIO_CMD_END, 0, 0},
    };
    engine_start(PRG32_AUDIO_MODE_STEREO);
    prg32_audio_register_instrument(1, &g_prg32_audio.instruments[PRG32_DEFAULT_INSTRUMENT_ID].desc);
    prg32_audio_set_channel_pan(10, -20);
    prg32_audio_note_on(10, PRG32_DEFAULT_INSTRUMENT_ID, 60, 150);
    prg32_audio_register_track(0, track, sizeof(track) / sizeof(track[0]));
    prg32_audio_play_track(0);
    render_frames(NULL, 441, 441);
    fprintf(text, "track NOTE_ON 9 -> channel 1 active %d bus %u; channel 9 active %d; "
            "channel 10 after NOTE_OFF/SET_VOLUME/SET_PAN 10: active %d volume %u pan %d\n",
            g_prg32_audio.voices[1].active, g_prg32_audio.voices[1].bus,
            g_prg32_audio.voices[9].active, g_prg32_audio.voices[10].active,
            g_prg32_audio.channel_volume[10], g_prg32_audio.channel_pan[10]);
    if (!g_prg32_audio.voices[1].active || g_prg32_audio.voices[9].active ||
        !g_prg32_audio.voices[10].active || g_prg32_audio.channel_volume[10] != 150 ||
        g_prg32_audio.channel_pan[10] != -20) {
        fail("the tracker used a channel past 8");
    }

    /* 32 voices at once: four detuned chords of 8, mono and stereo. */
    static const char *const names[] = {"mono", "stereo"};
    for (int m = 0; m < 2; ++m) {
        prg32_audio_mode_t mode = m ? PRG32_AUDIO_MODE_STEREO : PRG32_AUDIO_MODE_MONO;
        FILE *out = open_out(dir, "voices32", names[m]);
        engine_start(mode);
        for (uint8_t v = 0; v < 32; ++v) {
            prg32_audio_set_channel_pan(v, (int8_t)((int)v * 4 - 64));
            prg32_audio_note_on(v, PRG32_DEFAULT_INSTRUMENT_ID, (uint8_t)(36 + (v % 8) * 5 + v / 8), 40);
        }
        render(out, mode, 10);
        fclose(out);
    }

    /* An AUD0 track plays the same on 32 voices as on 8. */
    int16_t *eight = calloc(441u * 200u, sizeof(int16_t));
    int16_t *more = calloc(441u * 200u, sizeof(int16_t));
    if (!eight || !more) {
        fail("out of memory");
    }
    for (int pass = 0; pass < 2; ++pass) {
        g_harness_voices = pass ? 32 : HARNESS_LEGACY_VOICES;
        engine_start(PRG32_AUDIO_MODE_MONO);
        if (prg32_audio_load_block(block, block_size) != 0) {
            fail("the demo block did not load");
        }
        prg32_audio_play_track(0);
        int16_t *dest = pass ? more : eight;
        for (int i = 0; i < 200; ++i) {
            prg32_audio_render(&dest[i * 441], 441);
        }
        prg32_audio_stop_track();
    }
    size_t differ = 0;
    for (size_t i = 0; i < 441u * 200u; ++i) {
        differ += eight[i] != more[i];
    }
    fprintf(text, "first demo block, track 0, 4 s on 32 voices against 8: %zu samples differ\n", differ);
    free(eight);
    free(more);
    if (differ != 0) {
        fail("an AUD0 track sounds different on 32 voices");
    }

    g_harness_voices = 32;
    engine_start(PRG32_AUDIO_MODE_MONO);
    reserve_random(text, 20000);
    g_harness_voices = HARNESS_LEGACY_VOICES;
    fclose(text);
}
#endif

/* ---- MOD playback (Phase D increment 9) ---------------------------------- */

/* Modules are built here byte by byte, with original procedural samples and
 * an original tune, so the vectors need no third-party file. The expected
 * periods, volumes and positions in the traces below are worked out by hand
 * from the rules in docs/software/audio_engine.md#mod-playback, not taken
 * from a run of the player. A tick is one prg32_audio_mod_step(20) at the
 * default 125 BPM (20 ms x 125 = 2500 units). */

/* Room for 8 KiB of patterns (four 4-channel patterns, one of 32 channels)
 * and 8 KiB of samples. */
#define MODB_PATTERN_BYTES 8192u
#define MODB_BYTES (1084u + MODB_PATTERN_BYTES + 8192u)

typedef struct {
    uint8_t data[MODB_BYTES];
    uint32_t size;
    uint8_t next_sample; /* samples are appended in order, 1 first */
    uint8_t channels;    /* 4, or the tag's count (increment 12) */
} modb_t;

/* The published ProTracker periods for finetune 0, C-1 to B-3. */
static const uint16_t k_mod_period[36] = {
    856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453,
    428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
    214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113,
};
/* Note names used below: octave n starts at index 12 x (n - 1). */
#define MOD_C1 0u
#define MOD_C2 12u
#define MOD_C3 24u

static uint8_t g_mod_square[64];
static uint8_t g_mod_saw[64];
static uint8_t g_mod_triangle[32];
static uint8_t g_mod_noise[2048];

static void mod_samples_fill(void) {
    for (uint32_t i = 0; i < 64; ++i) {
        g_mod_square[i] = (uint8_t)(int8_t)(i < 32 ? 64 : -64);
        g_mod_saw[i] = (uint8_t)(int8_t)((int32_t)i * 4 - 128);
    }
    for (uint32_t i = 0; i < 32; ++i) {
        int32_t v = i < 16 ? (int32_t)i * 16 - 120 : 136 - ((int32_t)i - 16) * 16;
        g_mod_triangle[i] = (uint8_t)(int8_t)v;
    }
    uint32_t seed = 0x9e3779b9u;
    for (uint32_t i = 0; i < 2048; ++i) {
        seed = seed * 1664525u + 1013904223u;
        int32_t noise = (int32_t)(seed >> 24) - 128;
        int32_t envelope = 2048 - (int32_t)i; /* linear decay */
        g_mod_noise[i] = (uint8_t)(int8_t)(noise * envelope / 2048);
    }
}

static void put_be16(uint8_t *at, uint16_t value) {
    at[0] = (uint8_t)(value >> 8);
    at[1] = (uint8_t)(value & 0xffu);
}

/* A module of `channels` channels with the 4-byte `tag`. */
static void modb_init_tag(modb_t *m, uint8_t song_length, const uint8_t *orders,
                          uint8_t pattern_count, uint8_t channels, const char *tag) {
    if ((uint32_t)pattern_count * channels * 256u > MODB_PATTERN_BYTES) {
        fail("a test module's patterns do not fit");
    }
    memset(m, 0, sizeof(*m));
    memcpy(m->data, "PRG32 golden module", 19);
    m->data[950] = song_length;
    for (uint8_t i = 0; i < song_length; ++i) {
        m->data[952 + i] = orders[i];
    }
    memcpy(m->data + 1080, tag, 4);
    m->channels = channels;
    m->size = 1084u + (uint32_t)pattern_count * channels * 256u;
    m->next_sample = 1;
}

static void modb_init(modb_t *m, uint8_t song_length, const uint8_t *orders,
                      uint8_t pattern_count) {
    modb_init_tag(m, song_length, orders, pattern_count, 4, "M.K.");
}

/* Append sample `number`: `length`, `loop_start` and `loop_length` in bytes
 * (even); a loop length of 0 writes the format's "no loop", one word. */
static void modb_sample(modb_t *m, uint8_t number, const uint8_t *bytes, uint16_t length,
                        int8_t finetune, uint8_t volume, uint16_t loop_start,
                        uint16_t loop_length) {
    if (number != m->next_sample || (length & 1u) || m->size + length > MODB_BYTES) {
        fail("a test module's sample is out of order or too long");
    }
    uint8_t *h = m->data + 20 + (number - 1u) * 30u;
    snprintf((char *)h, 22, "sample %u", (unsigned)number);
    put_be16(h + 22, (uint16_t)(length / 2u));
    h[24] = (uint8_t)(finetune & 0x0f);
    h[25] = volume;
    put_be16(h + 26, (uint16_t)(loop_start / 2u));
    put_be16(h + 28, (uint16_t)(loop_length ? loop_length / 2u : 1u));
    memcpy(m->data + m->size, bytes, length);
    m->size += length;
    m->next_sample++;
}

static void modb_cell(modb_t *m, uint8_t pattern, uint8_t row, uint8_t ch, uint8_t sample,
                      uint16_t period, uint8_t effect, uint8_t param) {
    uint32_t row_size = (uint32_t)m->channels * 4u;
    uint8_t *c = m->data + 1084u + pattern * row_size * 64u + row * row_size + ch * 4u;
    c[0] = (uint8_t)((sample & 0xf0u) | ((period >> 8) & 0x0fu));
    c[1] = (uint8_t)(period & 0xffu);
    c[2] = (uint8_t)(((sample & 0x0fu) << 4) | (effect & 0x0fu));
    c[3] = param;
}

/* The module of the effect traces: one pattern, emptied before each trace,
 * and five samples. Samples 4 and 5 are sample 1 with finetune -8 and +7. */
static void effect_module(modb_t *m) {
    const uint8_t order = 0;
    modb_init(m, 1, &order, 1);
    modb_sample(m, 1, g_mod_square, 64, 0, 64, 0, 64);
    modb_sample(m, 2, g_mod_saw, 64, 0, 48, 0, 64);
    modb_sample(m, 3, g_mod_noise, 2048, 0, 40, 0, 0);
    modb_sample(m, 4, g_mod_square, 64, -8, 64, 0, 64);
    modb_sample(m, 5, g_mod_square, 64, 7, 64, 0, 64);
}

static void effect_pattern_clear(modb_t *m) {
    memset(m->data + 1084, 0, (size_t)m->channels * 256u);
}

/* What a voice must receive for a period and a 0..64 volume: the 16.16 step
 * 3546895 / (period x 22050) and the volume x 255 / 64, rounded. */
static uint32_t mod_reference_step(uint16_t period) {
    return (uint32_t)(((uint64_t)3546895u << 16) / ((uint64_t)period * 22050u));
}

static uint8_t mod_reference_volume(uint8_t volume) {
    return (uint8_t)((volume * 255u + 32u) / 64u);
}

static void mod_tick(void) {
    prg32_audio_mod_step(20);
}

/* Play `m` and check channel `ch` for `ticks` ticks: the period and volume it
 * sends (0 periods before a delayed note) and, while it owns its voice, the
 * voice's step and volume. */
static void mod_trace(FILE *text, const modb_t *m, uint8_t ch, const char *name,
                      uint8_t ticks, const uint16_t *periods, const uint8_t *volumes) {
    engine_start(PRG32_AUDIO_MODE_MONO);
    expect_int(prg32_audio_mod_play(m->data, m->size, 0), 0, name);
    fprintf(text, "%s:", name);
    for (uint8_t t = 0; t < ticks; ++t) {
        if (t > 0) {
            mod_tick();
        }
        const prg32_audio_mod_channel_t *c = &g_prg32_audio.mod.ch[ch];
        const prg32_audio_voice_t *voice = &g_prg32_audio.voices[ch];
        fprintf(text, " %u/%u", c->out_period, c->out_volume);
        if (c->out_period != periods[t] || c->out_volume != volumes[t]) {
            fprintf(stderr, "%s tick %u: period %u volume %u, expected %u %u\n", name, t,
                    c->out_period, c->out_volume, periods[t], volumes[t]);
            fail("a MOD effect gave the wrong period or volume");
        }
        if (voice->active && voice->mod_sample &&
            (voice->step_fp != mod_reference_step(periods[t]) ||
             voice->volume != mod_reference_volume(volumes[t]))) {
            fprintf(stderr, "%s tick %u: voice step %u volume %u\n", name, t,
                    (unsigned)voice->step_fp, voice->volume);
            fail("a MOD channel sent the wrong step or volume to its voice");
        }
    }
    fprintf(text, "\n");
}

/* Ticks until the position changes, `ticks` times: the positions reached. */
static void mod_positions(FILE *text, const modb_t *m, uint8_t flags, const char *name,
                          uint8_t steps, const uint32_t *expected) {
    engine_start(PRG32_AUDIO_MODE_MONO);
    expect_int(prg32_audio_mod_play(m->data, m->size, flags), 0, name);
    fprintf(text, "%s:", name);
    for (uint8_t s = 0; s < steps; ++s) {
        mod_tick();
        uint32_t position = prg32_audio_mod_position();
        if (position == PRG32_AUDIO_MOD_STOPPED) {
            fprintf(text, " stop");
        } else {
            fprintf(text, " %u.%u", (unsigned)(position >> 8), (unsigned)(position & 0xffu));
        }
        if (position != expected[s]) {
            fprintf(stderr, "%s tick %u: position %08x, expected %08x\n", name, s + 1u,
                    (unsigned)position, (unsigned)expected[s]);
            fail("a MOD row, jump, loop or delay went to the wrong position");
        }
    }
    fprintf(text, "\n");
}

#define P(order, row) (((uint32_t)(order) << 8) | (row))

static void mod_effect_traces(FILE *text) {
    static modb_t m;
    effect_module(&m);
    const uint16_t c2 = k_mod_period[MOD_C2]; /* 428, C-2 */

    /* 1xy portamento up by 4 a tick after tick 0; the next row keeps it. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0x1, 0x04);
    static const uint16_t p1[] = {428, 424, 420, 416, 412, 408, 408, 408};
    static const uint8_t v64[16] = {64, 64, 64, 64, 64, 64, 64, 64,
                                    64, 64, 64, 64, 64, 64, 64, 64};
    mod_trace(text, &m, 0, "1xx up", 8, p1, v64);

    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0x2, 0x10);
    static const uint16_t p2[] = {428, 444, 460, 476, 492, 508, 508, 508};
    mod_trace(text, &m, 0, "2xx down", 8, p2, v64);

    /* The slides stop at 113 (B-3) and 856 (C-1). */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, 120, 0x1, 0x0a);
    static const uint16_t p3[] = {120, 113, 113, 113};
    mod_trace(text, &m, 0, "1xx floor", 4, p3, v64);
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, 850, 0x2, 0x05);
    static const uint16_t p4[] = {850, 855, 856, 856};
    mod_trace(text, &m, 0, "2xx ceiling", 4, p4, v64);

    /* 3xx: the note is the target, not a new note; 300 keeps the speed. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0x0, 0x00);
    modb_cell(&m, 0, 1, 0, 0, 381, 0x3, 0x08);
    modb_cell(&m, 0, 2, 0, 0, 0, 0x3, 0x00);
    static const uint16_t p5[] = {428, 428, 428, 428, 428, 428,
                                  428, 420, 412, 404, 396, 388,
                                  388, 381, 381};
    mod_trace(text, &m, 0, "3xx tone porta", 15, p5, v64);
    /* Upwards too, stopping on the target. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0x0, 0x00);
    modb_cell(&m, 0, 1, 0, 0, 453, 0x3, 0x0a);
    static const uint16_t p5b[] = {428, 428, 428, 428, 428, 428, 428, 438, 448, 453, 453};
    mod_trace(text, &m, 0, "3xx tone porta up", 11, p5b, v64);

    /* 0xy: base note, +3, +7 semitones by tick mod 3; an empty row ends it. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0x0, 0x37);
    static const uint16_t p6[] = {428, 360, 285, 428, 360, 285, 428};
    mod_trace(text, &m, 0, "0xy arpeggio", 7, p6, v64);

    /* 4xy speed 4 depth 8: + sine[pos / 4] x 8 / 128 from tick 1, the
     * position moving 16 a tick; 400 goes on with the same speed and depth. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0x4, 0x48);
    modb_cell(&m, 0, 1, 0, 0, 0, 0x4, 0x00);
    static const uint16_t p7[] = {428, 428, 434, 439, 442, 443, 428, 442, 439};
    mod_trace(text, &m, 0, "4xy vibrato", 9, p7, v64);

    /* 5xy: 300 then Axy (402 below); 6xy: 400 then Axy. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 2, c2, 0x0, 0x00);
    modb_cell(&m, 0, 1, 0, 0, 381, 0x3, 0x04);
    modb_cell(&m, 0, 2, 0, 0, 0, 0x5, 0x02);
    static const uint16_t p5c[] = {428, 428, 428, 428, 428, 428, 428, 424, 420, 416, 412, 408,
                                   408, 404, 400, 396, 392, 388};
    static const uint8_t v5c[] = {48, 48, 48, 48, 48, 48, 48, 48, 48, 48, 48, 48,
                                  48, 46, 44, 42, 40, 38};
    mod_trace(text, &m, 0, "5xy porta and slide", 18, p5c, v5c);
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 2, c2, 0x4, 0x48);
    modb_cell(&m, 0, 1, 0, 0, 0, 0x6, 0x20);
    static const uint16_t p6c[] = {428, 428, 434, 439, 442, 443, 428, 442, 439};
    static const uint8_t v6c[] = {48, 48, 48, 48, 48, 48, 48, 50, 52};
    mod_trace(text, &m, 0, "6xy vibrato and slide", 9, p6c, v6c);

    /* Axy from tick 1; x before y; the volume stays within 0..64. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 2, c2, 0xa, 0x04);
    static const uint16_t pc2[16] = {428, 428, 428, 428, 428, 428, 428, 428,
                                     428, 428, 428, 428, 428, 428, 428, 428};
    static const uint8_t v8[] = {48, 44, 40, 36, 32, 28, 28};
    mod_trace(text, &m, 0, "Axy down", 7, pc2, v8);
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 2, c2, 0xa, 0x32);
    modb_cell(&m, 0, 1, 0, 0, 0, 0xa, 0x30);
    static const uint8_t v9[] = {48, 51, 54, 57, 60, 63, 63, 64, 64};
    mod_trace(text, &m, 0, "Axy up", 9, pc2, v9);

    /* Cxx at tick 0, above 64 taken as 64. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 2, c2, 0xc, 0x50);
    modb_cell(&m, 0, 1, 0, 0, 0, 0xc, 0x10);
    static const uint8_t v11[] = {64, 64, 64, 64, 64, 64, 16};
    mod_trace(text, &m, 0, "Cxx volume", 7, pc2, v11);

    /* 7xy speed 8 depth 8 on volume 48: + sine[pos / 4] x 8 / 64, clamped to
     * 64; the second half of the cycle subtracts. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 2, c2, 0x7, 0x88);
    modb_cell(&m, 0, 1, 0, 0, 0, 0x7, 0x00);
    static const uint8_t v12[] = {48, 48, 64, 64, 64, 48, 48, 26, 17};
    mod_trace(text, &m, 0, "7xy tremolo", 9, pc2, v12);

    /* E1x / E2x once at tick 0. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xe, 0x13);
    modb_cell(&m, 0, 1, 0, 0, 0, 0xe, 0x25);
    static const uint16_t p13[] = {425, 425, 425, 425, 425, 425, 430};
    mod_trace(text, &m, 0, "E1x E2x", 7, p13, v64);

    /* EAx / EBx once at tick 0. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 2, c2, 0xe, 0xa4);
    modb_cell(&m, 0, 1, 0, 0, 0, 0xe, 0xb8);
    static const uint8_t v14[] = {52, 52, 52, 52, 52, 52, 44};
    mod_trace(text, &m, 0, "EAx EBx", 7, pc2, v14);

    /* ECx: volume 0 from tick x. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xe, 0xc2);
    static const uint8_t v15[] = {64, 64, 0, 0, 0, 0, 0};
    mod_trace(text, &m, 0, "ECx cut", 7, pc2, v15);

    /* EDx: the note starts at tick x, not before. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xe, 0xd3);
    static const uint16_t p16[] = {0, 0, 0, 428, 428, 428};
    mod_trace(text, &m, 0, "EDx delay", 6, p16, v64);
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_mod_play(m.data, m.size, 0);
    char active[8] = {0};
    for (uint8_t t = 0; t < 6; ++t) {
        if (t > 0) {
            mod_tick();
        }
        active[t] = g_prg32_audio.voices[0].active ? '1' : '0';
    }
    fprintf(text, "EDx voice: %s\n", active);
    if (strcmp(active, "000111") != 0) {
        fail("a delayed MOD note started on the wrong tick");
    }

    /* E9x: the sample restarts at every tick that is a multiple of x. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xe, 0x92);
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_mod_play(m.data, m.size, 0);
    char retrig[8] = {0};
    retrig[0] = g_prg32_audio.voices[0].position_fp == 0 ? '1' : '0';
    for (uint8_t t = 1; t < 7; ++t) {
        g_prg32_audio.voices[0].position_fp = 7u << PRG32_AUDIO_FP_SHIFT;
        mod_tick();
        retrig[t] = g_prg32_audio.voices[0].position_fp == 0 ? '1' : '0';
    }
    fprintf(text, "E9x restarts: %s\n", retrig);
    if (strcmp(retrig, "1010100") != 0) { /* ticks 0, 2, 4; row 1 is empty */
        fail("a MOD retrigger restarted on the wrong ticks");
    }

    /* 9xx: start 256 x xx bytes in; 900 repeats the last offset; an offset
     * at or past the end of the sample plays nothing. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 3, c2, 0x9, 0x02);
    modb_cell(&m, 0, 1, 0, 3, c2, 0x9, 0x00);
    modb_cell(&m, 0, 2, 0, 3, c2, 0x9, 0x08);
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_mod_play(m.data, m.size, 0);
    uint32_t offsets[3];
    bool playing[3];
    for (uint8_t row = 0; row < 3; ++row) {
        if (row > 0) {
            for (uint8_t t = 0; t < 6; ++t) {
                mod_tick();
            }
        }
        offsets[row] = g_prg32_audio.voices[0].position_fp >> PRG32_AUDIO_FP_SHIFT;
        playing[row] = g_prg32_audio.voices[0].active;
    }
    fprintf(text, "9xx offsets: %u %u %s\n", (unsigned)offsets[0], (unsigned)offsets[1],
            playing[2] ? "playing" : "silent");
    if (offsets[0] != 512 || offsets[1] != 512 || !playing[0] || !playing[1] || playing[2]) {
        fail("a MOD sample offset was wrong");
    }

    /* Finetune -8 and +7 on C-2: 428 x 2^(8/96) and 428 x 2^(-7/96). */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 4, c2, 0x0, 0x00);
    modb_cell(&m, 0, 0, 1, 5, c2, 0x0, 0x00);
    static const uint16_t p19a[] = {453};
    static const uint16_t p19b[] = {407};
    mod_trace(text, &m, 0, "finetune -8", 1, p19a, v64);
    mod_trace(text, &m, 1, "finetune +7", 1, p19b, v64);

    /* A sample number with no note: that sample's volume, no restart. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xc, 0x10);
    modb_cell(&m, 0, 1, 0, 2, 0, 0x0, 0x00);
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_mod_play(m.data, m.size, 0);
    for (uint8_t t = 0; t < 5; ++t) {
        mod_tick();
    }
    g_prg32_audio.voices[0].position_fp = 9u << PRG32_AUDIO_FP_SHIFT;
    mod_tick();
    fprintf(text, "sample alone: volume %u, position %u\n", g_prg32_audio.voices[0].volume,
            (unsigned)(g_prg32_audio.voices[0].position_fp >> PRG32_AUDIO_FP_SHIFT));
    if (g_prg32_audio.voices[0].volume != mod_reference_volume(48) ||
        g_prg32_audio.voices[0].position_fp != (9u << PRG32_AUDIO_FP_SHIFT)) {
        fail("a sample number without a note restarted or kept the old volume");
    }

    /* Fxx below 32 is the speed: the next row after 3 ticks. F00 is ignored. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xf, 0x03);
    static const uint32_t pos21[] = {P(0, 0), P(0, 0), P(0, 1), P(0, 1), P(0, 1), P(0, 2)};
    mod_positions(text, &m, 0, "F03 speed", 6, pos21);
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xf, 0x00);
    static const uint32_t pos21b[] = {P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 1)};
    mod_positions(text, &m, 0, "F00 ignored", 6, pos21b);

    /* Fxx from 32 is the tempo: at 150 BPM a tick every 2500 / 150 ms, so
     * 60 ticks (60 rows at speed 1) in 1000 ms of 1 ms steps. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 0, 0, 0xf, 0x01);
    modb_cell(&m, 0, 0, 1, 0, 0, 0xf, 0x96);
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_mod_play(m.data, m.size, 0);
    for (uint32_t ms = 0; ms < 1000; ++ms) {
        prg32_audio_mod_step(1);
    }
    fprintf(text, "F96 tempo: row %u after 1000 ms\n", (unsigned)prg32_audio_mod_position());
    if (prg32_audio_mod_position() != P(0, 60)) {
        fail("a MOD tempo gave the wrong tick length");
    }

    /* Through the render step: at speed 1, row 1 is due at 20 ms, so its
     * note sounds from the first frame of millisecond 20, frame 441. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xf, 0x01);
    modb_cell(&m, 0, 1, 1, 1, c2, 0x0, 0x00);
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_mod_play(m.data, m.size, 0);
    uint64_t starts = frame_voice_starts(1, 2000);
    fprintf(text, "row 1 sounds from frame %llu\n", (unsigned long long)starts);
    if (starts != first_frame_of_ms(20)) {
        fail("a MOD row is not on the first frame of its millisecond");
    }
}

static void mod_position_traces(FILE *text) {
    static modb_t m;
    const uint8_t orders2[] = {0, 1};
    const uint8_t orders3[] = {0, 1, 0};
    const uint8_t order0 = 0;

    /* Dxx: the next order, at row xx read as decimal; above 63 row 0. */
    modb_init(&m, 2, orders2, 2);
    modb_cell(&m, 0, 0, 0, 0, 0, 0xd, 0x12);
    static const uint32_t d12[] = {P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(1, 12)};
    mod_positions(text, &m, 0, "D12 break", 6, d12);
    modb_cell(&m, 0, 0, 0, 0, 0, 0xd, 0x70);
    static const uint32_t d70[] = {P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(1, 0)};
    mod_positions(text, &m, 0, "D70 break", 6, d70);

    /* Bxx alone, then with a Dxx on either side: Bxx's order, Dxx's row. */
    modb_init(&m, 3, orders3, 2);
    modb_cell(&m, 0, 0, 0, 0, 0, 0xb, 0x02);
    static const uint32_t b02[] = {P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(2, 0)};
    mod_positions(text, &m, 0, "B02 jump", 6, b02);
    static const uint32_t bd[] = {P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(2, 5)};
    modb_cell(&m, 0, 0, 1, 0, 0, 0xd, 0x05);
    mod_positions(text, &m, 0, "B02 then D05", 6, bd);
    modb_cell(&m, 0, 0, 0, 0, 0, 0xd, 0x05);
    modb_cell(&m, 0, 0, 1, 0, 0, 0xb, 0x02);
    mod_positions(text, &m, 0, "D05 then B02", 6, bd);

    /* A jump past the last order ends the song, or restarts it with the loop
     * flag; so does the end of the last pattern. */
    modb_init(&m, 1, &order0, 1);
    modb_cell(&m, 0, 0, 0, 0, 0, 0xb, 0x05);
    static const uint32_t end[] = {P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 0),
                                   PRG32_AUDIO_MOD_STOPPED};
    mod_positions(text, &m, 0, "B05 past the end", 6, end);
    static const uint32_t loop[] = {P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 0),
                                    P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 0)};
    mod_positions(text, &m, PRG32_AUDIO_MOD_LOOP, "B05 with loop", 12, loop);
    modb_init(&m, 1, &order0, 1);
    modb_cell(&m, 0, 0, 0, 0, 0, 0xf, 0x01);
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_mod_play(m.data, m.size, 0);
    for (uint8_t t = 0; t < 63; ++t) {
        mod_tick();
    }
    uint32_t last = prg32_audio_mod_position();
    mod_tick();
    fprintf(text, "song end: row %u, then %s\n", (unsigned)last,
            prg32_audio_mod_position() == PRG32_AUDIO_MOD_STOPPED ? "stopped" : "playing");
    if (last != P(0, 63) || prg32_audio_mod_position() != PRG32_AUDIO_MOD_STOPPED) {
        fail("a MOD did not end after its last row");
    }

    /* E6x at speed 1: rows 0 1 0 1 0 1 2 3 for E60 on row 0, E62 on row 1. */
    modb_init(&m, 1, &order0, 1);
    modb_cell(&m, 0, 0, 0, 0, 0, 0xe, 0x60);
    modb_cell(&m, 0, 0, 1, 0, 0, 0xf, 0x01);
    modb_cell(&m, 0, 1, 0, 0, 0, 0xe, 0x62);
    static const uint32_t e6[] = {P(0, 1), P(0, 0), P(0, 1), P(0, 0), P(0, 1), P(0, 2), P(0, 3)};
    mod_positions(text, &m, 0, "E6x loop", 7, e6);

    /* EEx at speed 2: row 0 plays three times, 6 ticks. */
    modb_init(&m, 1, &order0, 1);
    modb_cell(&m, 0, 0, 0, 0, 0, 0xf, 0x02);
    modb_cell(&m, 0, 0, 1, 0, 0, 0xe, 0xe2);
    static const uint32_t ee[] = {P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 1), P(0, 1)};
    mod_positions(text, &m, 0, "EEx delay", 7, ee);
}

/* Header checks: every rule of the parser on a valid module with one field
 * changed. */
static void mod_parser_checks(FILE *text) {
    static modb_t m;
    const uint8_t order0 = 0;
    struct { const char *tag; int want; } tags[] = {
        /* 6CHN and 8CHN were refused as FORMAT before increment 12; now this
         * one-pattern 4-channel module is too short for them. The other
         * tags are checked in audio_mod_ext.txt. */
        {"M.K.", 0}, {"M!K!", 0}, {"4CHN", 0}, {"FLT4", 0}, {"6CHN", PRG32_AUDIO_MOD_ERR_TRUNCATED},
        {"8CHN", PRG32_AUDIO_MOD_ERR_TRUNCATED}, {"m.k.", PRG32_AUDIO_MOD_ERR_FORMAT},
    };
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); ++i) {
        modb_init(&m, 1, &order0, 1);
        memcpy(m.data + 1080, tags[i].tag, 4);
        engine_start(PRG32_AUDIO_MODE_MONO);
        int got = prg32_audio_mod_play(m.data, m.size, 0);
        fprintf(text, "tag %s: %d\n", tags[i].tag, got);
        expect_int(got, tags[i].want, tags[i].tag);
    }

    engine_start(PRG32_AUDIO_MODE_MONO);
    modb_init(&m, 1, &order0, 1);
    struct { const char *what; uint32_t offset; uint8_t value; uint32_t size; int want; } fields[] = {
        {"song length 0", 950, 0, 0, PRG32_AUDIO_MOD_ERR_FORMAT},
        {"song length 129", 950, 129, 0, PRG32_AUDIO_MOD_ERR_FORMAT},
        {"song length 128", 950, 128, 0, 0},
        {"order 128 past the song", 952 + 127, 128, 0, PRG32_AUDIO_MOD_ERR_FORMAT},
        {"order 1, pattern missing", 952 + 100, 1, 0, PRG32_AUDIO_MOD_ERR_TRUNCATED},
        {"1083 bytes", 0, 0, 1083, PRG32_AUDIO_MOD_ERR_FORMAT},
        {"one pattern byte short", 0, 0, 1084 + 1023, PRG32_AUDIO_MOD_ERR_TRUNCATED},
        {"just the pattern", 0, 0, 1084 + 1024, 0},
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        modb_init(&m, 1, &order0, 1);
        if (fields[i].offset) {
            m.data[fields[i].offset] = fields[i].value;
        }
        uint32_t size = fields[i].size ? fields[i].size : m.size;
        engine_start(PRG32_AUDIO_MODE_MONO);
        int got = prg32_audio_mod_play(m.data, size, 0);
        fprintf(text, "%s: %d\n", fields[i].what, got);
        expect_int(got, fields[i].want, fields[i].what);
    }

    /* Sample headers: the length clamped to the bytes present; a loop only
     * when longer than one word and starting inside the sample, ending at
     * most at its end, which is then the sample's end; volume above 64 taken
     * as 64; finetune as a signed nibble; restart past the song taken as 0. */
    modb_init(&m, 1, &order0, 1);
    modb_sample(&m, 1, g_mod_saw, 64, -1, 99, 16, 32);  /* loop 16..48 */
    modb_sample(&m, 2, g_mod_saw, 64, 0, 64, 64, 32);   /* starts at the end */
    modb_sample(&m, 3, g_mod_saw, 64, 0, 64, 40, 64);   /* ends past it */
    modb_sample(&m, 4, g_mod_saw, 64, 0, 64, 0, 2);     /* one word */
    modb_sample(&m, 5, g_mod_saw, 64, 0, 64, 0, 0);
    put_be16(m.data + 20 + 4 * 30 + 22, 100); /* 200 bytes, 64 present */
    m.data[951] = 5;
    engine_start(PRG32_AUDIO_MODE_MONO);
    expect_int(prg32_audio_mod_play(m.data, m.size, 0), 0, "sample headers");
    const prg32_audio_mod_state_t *mod = &g_prg32_audio.mod;
    for (uint8_t s = 0; s < 5; ++s) {
        const prg32_sample_desc_t *d = &mod->samples[s].desc;
        fprintf(text, "sample %u: length %u loop %s %u..%u volume %u finetune %d\n", s + 1u,
                (unsigned)d->length, (d->flags & PRG32_AUDIO_SAMPLE_LOOP) ? "on" : "off",
                (unsigned)d->loop_start, (unsigned)d->loop_end, mod->sample_volume[s],
                mod->finetune[s]);
    }
    fprintf(text, "restart %u\n", mod->restart);
    if (mod->samples[0].desc.length != 48 || mod->samples[0].desc.loop_start != 16 ||
        mod->samples[0].desc.loop_end != 48 || mod->sample_volume[0] != 64 ||
        mod->finetune[0] != -1 ||
        (mod->samples[1].desc.flags & PRG32_AUDIO_SAMPLE_LOOP) ||
        mod->samples[1].desc.length != 64 ||
        mod->samples[2].desc.loop_end != 64 || mod->samples[2].desc.length != 64 ||
        (mod->samples[3].desc.flags & PRG32_AUDIO_SAMPLE_LOOP) ||
        mod->samples[4].desc.length != 64 || mod->restart != 0 ||
        !mod->samples[0].signed8) {
        fail("a MOD sample header was read wrongly");
    }

    /* A sample longer than 65535 bytes plays since increment 10 (finding 10;
     * it was refused with PRG32_AUDIO_MOD_ERR_SAMPLE): here the file ends
     * after the pattern, so it is cut to the bytes that are there (none). The
     * full lengths are played in audio_long.txt. */
    modb_init(&m, 1, &order0, 1);
    put_be16(m.data + 20 + 22, 32768);
    engine_start(PRG32_AUDIO_MODE_MONO);
    int big = prg32_audio_mod_play(m.data, m.size, 0);
    fprintf(text, "65536-byte sample header, file ending after the pattern: %d, length %u\n",
            big, (unsigned)g_prg32_audio.mod.samples[0].desc.length);
    expect_int(big, 0, "65536-byte sample");
    expect_int((int)g_prg32_audio.mod.samples[0].desc.length, 0, "65536-byte sample cut by the file");
    put_be16(m.data + 20 + 22, 65535);
    expect_int(prg32_audio_mod_play(m.data, m.size, 0), 0, "131070-byte sample");

    /* Arguments: no module, an engine with fewer than 4 voices. */
    expect_int(prg32_audio_mod_play(NULL, 4000, 0), PRG32_AUDIO_MOD_ERR_ARGS, "NULL module");
    g_harness_voices = 3;
    engine_start(PRG32_AUDIO_MODE_MONO);
    expect_int(prg32_audio_mod_play(m.data, m.size, 0), PRG32_AUDIO_MOD_ERR_ARGS, "3 voices");
    g_harness_voices = HARNESS_LEGACY_VOICES;
    fprintf(text, "NULL module and 3 voices: refused\n");
}

/* The MOD and the rest of the engine. */
static void mod_interaction_checks(FILE *text) {
    static modb_t m;
    effect_module(&m);
    for (uint8_t c = 0; c < 4; ++c) {
        modb_cell(&m, 0, 0, c, 1, k_mod_period[MOD_C2 + c], c == 0 ? 0x2 : 0x0,
                  c == 0 ? 0x04 : 0x00);
    }

    engine_start(PRG32_AUDIO_MODE_MONO);
    expect_int((int)prg32_audio_mod_position(), (int)PRG32_AUDIO_MOD_STOPPED, "no module");
    g_prg32_audio.tracker.active = true;
    expect_int(prg32_audio_mod_play(m.data, m.size, 0), 0, "play");
    expect_int(g_prg32_audio.tracker.active, 0, "MOD stops the track");
    for (uint8_t c = 0; c < 4; ++c) {
        expect_int(g_prg32_audio.voices[c].active && g_prg32_audio.voices[c].bus ==
                   PRG32_AUDIO_BUS_MUSIC, 1, "MOD voice on the music bus");
    }
    int8_t pans[4];
    for (uint8_t c = 0; c < 4; ++c) {
        pans[c] = g_prg32_audio.voices[c].pan;
    }
    fprintf(text, "pans %d %d %d %d\n", pans[0], pans[1], pans[2], pans[3]);
    if (pans[0] != -32 || pans[1] != 32 || pans[2] != 32 || pans[3] != -32) {
        fail("the MOD channels are not panned left, right, right, left");
    }

    /* A cartridge note on channel 0 takes the voice: it counts as
     * overridden, and the MOD no longer changes that voice. */
    prg32_audio_note_on(0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 200);
    uint32_t step = g_prg32_audio.voices[0].step_fp;
    for (uint8_t t = 0; t < 5; ++t) {
        mod_tick();
    }
    fprintf(text, "SFX on channel 0: overridden %u, voice step kept %s, MOD period %u\n",
            (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_OVERRIDDEN),
            g_prg32_audio.voices[0].step_fp == step ? "yes" : "no",
            g_prg32_audio.mod.ch[0].period);
    if (prg32_audio_loss_count(PRG32_AUDIO_LOSS_OVERRIDDEN) != 1 ||
        g_prg32_audio.voices[0].step_fp != step || g_prg32_audio.voices[0].mod_sample ||
        g_prg32_audio.mod.ch[0].period != 428 + 5 * 4) {
        fail("a cartridge voice was changed by the MOD");
    }

    /* mod_stop silences its own voices, not the cartridge's. */
    prg32_audio_mod_stop();
    fprintf(text, "stop: voices %d%d%d%d, position %08x\n", g_prg32_audio.voices[0].active,
            g_prg32_audio.voices[1].active, g_prg32_audio.voices[2].active,
            g_prg32_audio.voices[3].active, (unsigned)prg32_audio_mod_position());
    if (!g_prg32_audio.voices[0].active || g_prg32_audio.voices[1].active ||
        g_prg32_audio.voices[2].active || g_prg32_audio.voices[3].active ||
        prg32_audio_mod_position() != PRG32_AUDIO_MOD_STOPPED) {
        fail("mod_stop left a MOD voice or stopped a cartridge voice");
    }

    /* A track, stop_all and a cartridge load each stop the MOD. */
    g_prg32_audio.tracks[0].present = true; /* an empty track */
    prg32_audio_mod_play(m.data, m.size, 0);
    prg32_audio_play_track(0);
    expect_int(g_prg32_audio.mod.active || g_prg32_audio.voices[1].active, 0, "track stops MOD");
    prg32_audio_stop_track();
    prg32_audio_mod_play(m.data, m.size, 0);
    prg32_audio_stop_all();
    expect_int(g_prg32_audio.mod.active || g_prg32_audio.voices[1].active, 0, "stop_all stops MOD");
    prg32_audio_mod_play(m.data, m.size, 0);
    prg32_audio_clear_assets();
    expect_int(g_prg32_audio.mod.active || g_prg32_audio.voices[1].active, 0, "load stops MOD");
    fprintf(text, "a track, stop_all and a cartridge load stop the MOD\n");

    /* An SFX reserve of 6 of the 8 voices leaves the MOD 2: channels 2 and 3
     * are refused and counted; the MOD plays on. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    expect_int(prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 6), 0, "reserve 6");
    expect_int(prg32_audio_mod_play(m.data, m.size, 0), 0, "play under a reserve");
    fprintf(text, "SFX reserve 6: MOD voices %u, reserved %u\n",
            prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC),
            (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED));
    if (prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC) != 2 ||
        prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED) != 2 ||
        g_prg32_audio.voices[2].active || g_prg32_audio.voices[3].active) {
        fail("the MOD broke an SFX reserve");
    }
}

/* The demo song: an original 4-channel tune over two patterns that uses most
 * effects, as a listener would hear it. Channel 0 bass, 1 lead, 2 drums,
 * 3 pad. */
static void demo_module(modb_t *m) {
    const uint8_t orders[] = {0, 1, 0};
    modb_init(m, 3, orders, 2);
    modb_sample(m, 1, g_mod_square, 64, 0, 40, 0, 64);
    modb_sample(m, 2, g_mod_saw, 64, 0, 56, 0, 64);
    modb_sample(m, 3, g_mod_noise, 2048, 0, 48, 0, 0);
    modb_sample(m, 4, g_mod_triangle, 32, 2, 32, 0, 32);
    static const uint8_t roots[4] = {0, 9, 5, 7}; /* C, A, F, G */
    static const uint8_t chords[4] = {0x47, 0x37, 0x47, 0x47};
    static const uint8_t melody[16] = {12, 16, 19, 16, 21, 19, 16, 14,
                                       12, 14, 16, 19, 24, 23, 19, 16};
    for (uint8_t p = 0; p < 2; ++p) {
        for (uint8_t row = 0; row < 64; ++row) {
            uint8_t bar = row / 16u;
            uint8_t root = roots[bar];
            if (row % 4u == 0) {
                modb_cell(m, p, row, 0, 2, k_mod_period[MOD_C1 + root + (row % 8u ? 12u : 0u)],
                          p ? 0x1 : 0x0, p ? 0x02 : 0x00);
            }
            if (row % 4u == 0) {
                modb_cell(m, p, row, 2, 3, k_mod_period[MOD_C2], row % 16u == 12 ? 0xe : 0x0,
                          row % 16u == 12 ? 0x93 : 0x00);
            } else if (row % 2u == 0) {
                modb_cell(m, p, row, 2, 3, k_mod_period[MOD_C3 + 7], 0xe, 0xc1);
            }
            if (p == 0) {
                if (row % 2u == 0) {
                    uint8_t note = melody[(row / 2u) % 16u];
                    modb_cell(m, p, row, 1, 1, k_mod_period[MOD_C1 + note],
                              row % 8u == 6 ? 0x4 : 0x0, row % 8u == 6 ? 0x46 : 0x00);
                } else {
                    modb_cell(m, p, row, 1, 0, 0, 0xa, 0x02);
                }
            } else {
                if (row % 8u == 0) {
                    modb_cell(m, p, row, 1, 1, k_mod_period[MOD_C1 + root + 12u], 0x0,
                              chords[bar]);
                } else if (row % 8u == 4) {
                    modb_cell(m, p, row, 1, 0, k_mod_period[MOD_C1 + root + 19u], 0x3, 0x06);
                } else {
                    modb_cell(m, p, row, 1, 0, 0, 0x0, chords[bar]);
                }
            }
            if (row % 16u == 0) {
                modb_cell(m, p, row, 3, 4, k_mod_period[MOD_C2 + root], 0x7, 0x44);
            } else if (row % 16u == 8) {
                modb_cell(m, p, row, 3, 0, 0, 0xa, p ? 0x10 : 0x01);
            }
        }
        if (p == 1) {
            modb_cell(m, p, 30, 3, 0, 0, 0xe, 0xd2);
            modb_cell(m, p, 31, 3, 0, 0, 0xe, 0x62); /* E62 with E60 at row 24 */
            modb_cell(m, p, 24, 3, 4, k_mod_period[MOD_C2 + 9], 0xe, 0x60);
            modb_cell(m, p, 40, 3, 0, 0, 0xe, 0xe1);
            modb_cell(m, p, 48, 0, 2, k_mod_period[MOD_C1 + 7], 0xd, 0x00);
        }
    }
    /* Speed 3 from the start, 140 BPM from row 32 of pattern 0, on cells
     * that keep their notes. */
    modb_cell(m, 0, 0, 2, 3, k_mod_period[MOD_C2], 0xf, 0x03);
    modb_cell(m, 0, 32, 3, 4, k_mod_period[MOD_C2 + roots[2]], 0xf, 0x8c);
}

static void mod_render_song(int16_t *out, const modb_t *m, size_t frames, size_t piece,
                            prg32_audio_mode_t mode) {
    engine_start(mode);
    expect_int(prg32_audio_mod_play(m->data, m->size, 0), 0, "demo song");
    render_frames(out, frames, piece);
}

/* A song module rendered for 12 s at buffers of 441, 128, 97 and 1 frames:
 * the 441-frame PCM is the vector audio_<pcm>_<mode>.pcm, and in mono the
 * module itself is written to `mod_file`. `label` starts its text lines. */
static void mod_song_render(const char *dir, FILE *text, prg32_audio_mode_t mode,
                            const char *mode_name, void (*build)(modb_t *),
                            const char *label, const char *pcm, const char *mod_file) {
    static modb_t m;
    static int16_t reference[12u * PRG32_AUDIO_ENGINE_RATE * 2u];
    static int16_t other[12u * PRG32_AUDIO_ENGINE_RATE * 2u];
    static const size_t pieces[] = {441, 128, 97, 1};
    build(&m);
    size_t channels = mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
    size_t frames = 12u * PRG32_AUDIO_ENGINE_RATE;
    for (size_t p = 0; p < sizeof(pieces) / sizeof(pieces[0]); ++p) {
        int16_t *out = p == 0 ? reference : other;
        mod_render_song(out, &m, frames, pieces[p], mode);
        if (p == 0) {
            uint64_t energy = 0;
            size_t last = 0;
            for (size_t i = 0; i < frames * channels; ++i) {
                energy += (uint64_t)((int64_t)reference[i] * reference[i]) >> 8;
                if (reference[i] != 0) {
                    last = i / channels;
                }
            }
            fprintf(text, "%s %s: %u bytes, energy %llu, last sound at frame %zu, %s\n",
                    label, mode_name, (unsigned)m.size, (unsigned long long)energy, last,
                    prg32_audio_mod_position() == PRG32_AUDIO_MOD_STOPPED ? "ended" : "playing");
            if (energy == 0 || prg32_audio_mod_position() != PRG32_AUDIO_MOD_STOPPED ||
                last + 1u >= frames) {
                fail("the demo MOD did not play to its end within the render");
            }
            FILE *pcm_out = open_out(dir, pcm, mode_name);
            write_pcm(pcm_out, reference, frames * channels);
            fclose(pcm_out);
            if (mode == PRG32_AUDIO_MODE_MONO) {
                /* The module itself, to compare by ear in another player,
                 * and the engine millisecond at which it ends, which the
                 * board probe measures (evidence/phase-d-inc9-2026-12-04). */
                char path[1024];
                snprintf(path, sizeof(path), "%s/%s", dir, mod_file);
                FILE *mod = fopen(path, "wb");
                if (!mod || fwrite(m.data, 1, m.size, mod) != m.size) {
                    fail("cannot write the demo module");
                }
                fclose(mod);
                engine_start(mode);
                prg32_audio_mod_play(m.data, m.size, 0);
                while (prg32_audio_mod_position() != PRG32_AUDIO_MOD_STOPPED) {
                    render_frames(NULL, 1, 1);
                }
                fprintf(text, "%s ends at engine ms %u (frame %llu)\n", label,
                        (unsigned)prg32_audio_clock_ms(),
                        (unsigned long long)g_prg32_audio.rendered_frames);
            }
            continue;
        }
        uint64_t differ = 0;
        for (size_t i = 0; i < frames * channels; ++i) {
            differ += reference[i] != other[i];
        }
        fprintf(text, "%s %s, %zu-frame buffers: %llu samples differ from 441-frame buffers\n",
                label, mode_name, pieces[p], (unsigned long long)differ);
        if (differ != 0) {
            fail("the MOD depends on the buffer size");
        }
    }
}

/* Damaged modules, each in a heap block of exactly its size so that a
 * sanitizer build catches a read past the end: every truncation of the demo
 * song, and modules with random bytes changed. Each is refused or plays
 * 100 ms, and while it plays its position is inside the song. */
static void mod_damage_checks(FILE *text) {
    static modb_t m;
    static int16_t scratch[2205];
    demo_module(&m);
    uint32_t patterns_end = 1084u + 2u * 1024u;
    uint32_t results[6] = {0};
    for (uint32_t size = 0; size <= m.size; ++size) {
        uint8_t *copy = malloc(size ? size : 1u);
        memcpy(copy, m.data, size);
        engine_start(PRG32_AUDIO_MODE_MONO);
        int got = prg32_audio_mod_play(copy, size, PRG32_AUDIO_MOD_LOOP);
        int want = size < 1084u ? PRG32_AUDIO_MOD_ERR_FORMAT
                   : size < patterns_end ? PRG32_AUDIO_MOD_ERR_TRUNCATED : 0;
        if (got != want) {
            fprintf(stderr, "truncated to %u: %d, expected %d\n", (unsigned)size, got, want);
            fail("a truncated MOD gave the wrong result");
        }
        results[-got]++;
        if (got == 0) {
            render_frames(scratch, 2205, 441);
        }
        prg32_audio_mod_stop();
        free(copy);
    }
    fprintf(text, "truncations 0..%u: played %u, format %u, truncated %u\n", (unsigned)m.size,
            results[0], results[2], results[3]);

    memset(results, 0, sizeof(results));
    uint32_t seed = 4242u;
    for (uint32_t trial = 0; trial < 3000; ++trial) {
        uint8_t *copy = malloc(m.size);
        memcpy(copy, m.data, m.size);
        seed = seed * 1103515245u + 12345u;
        uint32_t changes = 1u + (seed >> 16) % 8u;
        for (uint32_t c = 0; c < changes; ++c) {
            seed = seed * 1103515245u + 12345u;
            uint32_t at = (seed >> 8) % (trial % 2u ? m.size : 1084u);
            seed = seed * 1103515245u + 12345u;
            copy[at] = (uint8_t)(seed >> 16);
        }
        engine_start(trial % 3u ? PRG32_AUDIO_MODE_MONO : PRG32_AUDIO_MODE_STEREO);
        int got = prg32_audio_mod_play(copy, m.size, PRG32_AUDIO_MOD_LOOP);
        /* PRG32_AUDIO_MOD_ERR_SAMPLE is no longer returned (increment 10);
         * PRG32_AUDIO_MOD_ERR_CHANNELS needs a tag of over 8 channels. */
        if (got > 0 || got < PRG32_AUDIO_MOD_ERR_CHANNELS ||
            got == PRG32_AUDIO_MOD_ERR_SAMPLE) {
            fail("a damaged MOD gave an unknown result");
        }
        results[-got]++;
        if (got == 0) {
            for (uint32_t piece = 0; piece < 5; ++piece) {
                render_frames(trial % 3u ? scratch : NULL, 441, 441);
                uint32_t position = prg32_audio_mod_position();
                if (position != PRG32_AUDIO_MOD_STOPPED &&
                    ((position >> 8) >= g_prg32_audio.mod.song_length ||
                     (position & 0xffu) >= 64u)) {
                    fail("a damaged MOD reached a position outside its song");
                }
            }
        }
        prg32_audio_mod_stop();
        free(copy);
    }
    fprintf(text, "3000 damaged modules: played %u, format %u, truncated %u\n",
            results[0], results[2], results[3]);
}

static void scenario_mod_checks(const char *dir) {
    FILE *text = open_text(dir, "audio_mod.txt");
    mod_samples_fill();
    mod_effect_traces(text);
    mod_position_traces(text);
    mod_parser_checks(text);
    mod_interaction_checks(text);
    mod_song_render(dir, text, PRG32_AUDIO_MODE_MONO, "mono", demo_module, "demo", "mod",
                    "audio_mod_demo.mod");
    mod_song_render(dir, text, PRG32_AUDIO_MODE_STEREO, "stereo", demo_module, "demo", "mod",
                    "audio_mod_demo.mod");
    mod_damage_checks(text);
    fclose(text);
}

/* ---- The full MOD player (Phase D increment 12) -------------------------- */

/* Every E command, 8xx panning and modules of 1 to 32 channels. As above, the
 * expected periods and volumes are worked out by hand from the rules in
 * docs/software/audio_engine.md#mod-playback; the arithmetic is in the
 * comments. A tick is one prg32_audio_mod_step(20). */

static uint16_t g_ext_428[24];
static uint8_t g_ext_64[24];

static void ext_fill(void) {
    for (uint8_t i = 0; i < 24; ++i) {
        g_ext_428[i] = 428;
        g_ext_64[i] = 64;
    }
}

static void mod_ext_effect_traces(FILE *text) {
    static modb_t m;
    effect_module(&m);
    const uint16_t c2 = k_mod_period[MOD_C2];     /* 428 */
    const uint16_t d2 = k_mod_period[MOD_C2 + 2]; /* 381 */

    /* E5x: the cell's own note takes finetune x; a note without a sample
     * number keeps it; a sample number brings back the sample's (0).
     * +7: (428 x 62306 + 32768) >> 16 = 407; -8 (E58):
     * (428 x 69433 + 32768) >> 16 = 453. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xe, 0x57);
    modb_cell(&m, 0, 1, 0, 0, c2, 0x0, 0x00);
    modb_cell(&m, 0, 2, 0, 0, c2, 0xe, 0x58);
    modb_cell(&m, 0, 3, 0, 1, c2, 0x0, 0x00);
    static const uint16_t e5[] = {407, 407, 407, 407, 407, 407, 407, 407, 407, 407,
                                  407, 407, 453, 453, 453, 453, 453, 453, 428};
    mod_trace(text, &m, 0, "E5x finetune", 19, e5, g_ext_64);

    /* E3x: with E31 a tone portamento sends the highest note whose period is
     * at most the channel's. 3 10 from 428 to 381: periods 412 (sent as
     * 404), 396 (381), then 381. After E30, 3 10 back to 428 is smooth:
     * 397, 413, 428. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xe, 0x31);
    modb_cell(&m, 0, 1, 0, 0, d2, 0x3, 0x10);
    modb_cell(&m, 0, 2, 0, 0, 0, 0xe, 0x30);
    modb_cell(&m, 0, 3, 0, 0, c2, 0x3, 0x10);
    static const uint16_t e3[] = {428, 428, 428, 428, 428, 428, 428, 404, 381, 381, 381,
                                  381, 381, 381, 381, 381, 381, 381, 381, 397, 413, 428};
    mod_trace(text, &m, 0, "E3x glissando", 22, e3, g_ext_64);

    /* E41, ramp: magnitude index x 8 in the first half of the cycle and
     * 255 - index x 8 in the second, index = (pos / 4) mod 32. 4 88: pos
     * += 32 a tick, delta = magnitude x 8 / 128. Row 1 ticks 1..5: pos 0,
     * 32, 64, 96 (+0, +4, +8, +12), 128 (255 -> -15); row 2 (4 00) ticks
     * 1..5: pos 160 (191 -> -11), 192 (127 -> -7), 224 (63 -> -3), 0, 32. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xe, 0x41);
    modb_cell(&m, 0, 1, 0, 0, 0, 0x4, 0x88);
    modb_cell(&m, 0, 2, 0, 0, 0, 0x4, 0x00);
    static const uint16_t e41[] = {428, 428, 428, 428, 428, 428, 428, 428, 432,
                                   436, 440, 413, 428, 417, 421, 425, 428, 432};
    mod_trace(text, &m, 0, "E41 ramp vibrato", 18, e41, g_ext_64);

    /* E42, square: +/-255 x 8 / 128 = 15. Row 2 has a new note, which
     * resets the position to 0. With E46 (square, +4) it keeps position
     * 160, the second half: -15 at once. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xe, 0x42);
    modb_cell(&m, 0, 1, 0, 0, 0, 0x4, 0x88);
    modb_cell(&m, 0, 2, 0, 1, c2, 0x4, 0x00);
    static const uint16_t e42[] = {428, 428, 428, 428, 428, 428, 428, 443, 443,
                                   443, 443, 413, 428, 443, 443, 443, 443, 413};
    mod_trace(text, &m, 0, "E42 square vibrato", 18, e42, g_ext_64);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xe, 0x46);
    static const uint16_t e46[] = {428, 428, 428, 428, 428, 428, 428, 443, 443,
                                   443, 443, 413, 428, 413, 413, 413, 443, 443};
    mod_trace(text, &m, 0, "E46 square vibrato, position kept", 18, e46, g_ext_64);
    /* E43 is a square too, as in ProTracker 2. */
    modb_cell(&m, 0, 0, 0, 1, c2, 0xe, 0x43);
    mod_trace(text, &m, 0, "E43 square vibrato", 18, e42, g_ext_64);

    /* E71, ramp tremolo on sample 2 (volume 48): 7 84, delta = magnitude x
     * 4 / 64: +0, +4, +8, +12, then 255 -> -15. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 2, c2, 0xe, 0x71);
    modb_cell(&m, 0, 1, 0, 0, 0, 0x7, 0x84);
    static const uint8_t e71[] = {48, 48, 48, 48, 48, 48, 48, 48, 52, 56, 60, 33};
    mod_trace(text, &m, 0, "E71 ramp tremolo", 12, g_ext_428, e71);

    /* EFx is read and ignored: the note plays on unchanged (the module is
     * const memory the player never writes). */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xe, 0xf5);
    modb_cell(&m, 0, 1, 0, 0, 0, 0xe, 0xff);
    uint8_t before[64];
    memcpy(before, m.data + m.size - 2048u - 64u * 4u, 64);
    mod_trace(text, &m, 0, "EFx ignored", 12, g_ext_428, g_ext_64);
    if (memcmp(before, m.data + m.size - 2048u - 64u * 4u, 64) != 0) {
        fail("EFx changed sample bytes");
    }

    /* E0x on a row without a note changes nothing a trace sees. */
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, c2, 0xe, 0x00);
    mod_trace(text, &m, 0, "E00 trace", 6, g_ext_428, g_ext_64);
}

/* 8xx and E8x: 8xx is xx / 2 - 64 (00 -64, 80 0, FF 63); E8x is 8xx with
 * xx = x x 17 (E88 -> 136 / 2 - 64 = 4, E8F -> 63). The voice and the
 * channel take the pan on the row's first tick. */
static void mod_pan_checks(FILE *text) {
    static modb_t m;
    effect_module(&m);
    effect_pattern_clear(&m);
    const uint16_t c2 = k_mod_period[MOD_C2];
    modb_cell(&m, 0, 0, 0, 1, c2, 0x8, 0x00);
    modb_cell(&m, 0, 1, 0, 0, 0, 0x8, 0xff);
    modb_cell(&m, 0, 2, 0, 0, 0, 0xe, 0x88);
    modb_cell(&m, 0, 3, 0, 0, 0, 0xe, 0x8f);
    modb_cell(&m, 0, 4, 0, 0, 0, 0x8, 0x80);
    static const int8_t want[] = {-64, 63, 4, 63, 0};
    engine_start(PRG32_AUDIO_MODE_STEREO);
    expect_int(prg32_audio_mod_play(m.data, m.size, 0), 0, "pan module");
    fprintf(text, "8xx/E8x pans:");
    for (uint8_t row = 0; row < 5; ++row) {
        if (row > 0) {
            for (uint8_t t = 0; t < 6; ++t) {
                mod_tick();
            }
        }
        int8_t ch = g_prg32_audio.mod.ch[0].pan;
        fprintf(text, " %d", ch);
        if (ch != want[row] || g_prg32_audio.voices[0].pan != want[row] ||
            g_prg32_audio.channel_pan[0] != want[row]) {
            fail("8xx or E8x set the wrong pan");
        }
    }
    fprintf(text, "\n");

    /* Full left: nothing on the right for the first 20 ms (row 0). */
    static int16_t out[441 * 2];
    engine_start(PRG32_AUDIO_MODE_STEREO);
    prg32_audio_mod_play(m.data, m.size, 0);
    render_frames(out, 441, 441);
    uint32_t left = 0;
    uint32_t right = 0;
    for (size_t i = 0; i < 441; ++i) {
        left += out[i * 2] != 0;
        right += out[i * 2 + 1] != 0;
    }
    fprintf(text, "800 in stereo: %u left samples sound, %u right\n", (unsigned)left,
            (unsigned)right);
    if (left == 0 || right != 0) {
        fail("800 did not put the channel full left");
    }
}

/* E0x: E00 turns the one-pole low-pass on for every MOD voice, E01 off. On a
 * voice playing the square at C-2, frame by frame: with the filter on, the
 * state y becomes y + ((x - y) x 19881 >> 15) for the sample x the voice
 * reads; off, y = x. Row 1 (E01, speed 1) starts on frame 441. */
static void mod_filter_checks(FILE *text) {
    static modb_t m;
    effect_module(&m);
    effect_pattern_clear(&m);
    modb_cell(&m, 0, 0, 0, 1, k_mod_period[MOD_C2], 0xe, 0x00);
    modb_cell(&m, 0, 0, 1, 0, 0, 0xf, 0x01);
    modb_cell(&m, 0, 1, 0, 0, 0, 0xe, 0x01);
    engine_start(PRG32_AUDIO_MODE_MONO);
    expect_int(prg32_audio_mod_play(m.data, m.size, 0), 0, "filter module");
    bool on_at_start = g_prg32_audio.mod.filter;
    uint64_t switch_frame = first_frame_of_ms(20);
    uint32_t filtered = 0;
    uint32_t followed = 0;
    for (uint64_t f = 0; f < 2u * switch_frame; ++f) {
        prg32_audio_voice_t *voice = &g_prg32_audio.voices[0];
        int32_t x = (int32_t)(int8_t)g_mod_square[voice->position_fp >> 16] * 256;
        int32_t y = voice->mod_lowpass;
        int32_t want = f < switch_frame ? y + (((x - y) * 19881) >> 15) : x;
        render_frames(NULL, 1, 1);
        if (voice->mod_lowpass != want) {
            fprintf(stderr, "frame %llu: state %d, expected %d\n", (unsigned long long)f,
                    (int)voice->mod_lowpass, (int)want);
            fail("the E0x filter state is wrong");
        }
        if (f < switch_frame) {
            filtered += want != x;
        } else {
            followed++;
        }
    }
    fprintf(text, "E00 then E01: filter %s at the start, %s after row 1; %u of %llu "
            "filtered frames differ from the sample, %u frames follow it\n",
            on_at_start ? "on" : "off", g_prg32_audio.mod.filter ? "on" : "off",
            (unsigned)filtered, (unsigned long long)switch_frame, (unsigned)followed);
    if (!on_at_start || g_prg32_audio.mod.filter || filtered == 0) {
        fail("E00 or E01 did not switch the filter");
    }
}

/* The channel count of each tag, and the voices, pans and limits. */
static void mod_channel_checks(FILE *text) {
    static modb_t m;
    const uint8_t order0 = 0;
    struct { const char *tag; uint8_t channels; int want; } tags[] = {
        {"1CHN", 1, 0}, {"2CHN", 2, 0}, {"6CHN", 6, 0}, {"8CHN", 8, 0},
        {"CD81", 8, 0}, {"OKTA", 8, 0}, {"OCTA", 8, 0}, {"TDZ1", 1, 0},
        {"TDZ3", 3, 0}, {"10CH", 10, PRG32_AUDIO_MOD_ERR_CHANNELS},
        {"16CN", 16, PRG32_AUDIO_MOD_ERR_CHANNELS}, {"32CH", 32, PRG32_AUDIO_MOD_ERR_CHANNELS},
        {"0CHN", 4, PRG32_AUDIO_MOD_ERR_FORMAT}, {"09CH", 4, PRG32_AUDIO_MOD_ERR_FORMAT},
        {"33CH", 4, PRG32_AUDIO_MOD_ERR_FORMAT}, {"TDZ4", 4, PRG32_AUDIO_MOD_ERR_FORMAT},
        {"FLT8", 8, PRG32_AUDIO_MOD_ERR_FORMAT}, {"8chn", 8, PRG32_AUDIO_MOD_ERR_FORMAT},
    };
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); ++i) {
        uint8_t n = tags[i].channels;
        modb_init_tag(&m, 1, &order0, 1, n, tags[i].tag);
        modb_sample(&m, 1, g_mod_square, 64, 0, 64, 0, 64);
        for (uint8_t c = 0; c < n; ++c) {
            modb_cell(&m, 0, 0, c, 1, k_mod_period[MOD_C2 + (c % 12u)], 0x0, 0x00);
        }
        engine_start(PRG32_AUDIO_MODE_STEREO);
        int got = prg32_audio_mod_play(m.data, m.size, 0);
        fprintf(text, "tag %s (channels %u): %d", tags[i].tag, n, got);
        expect_int(got, tags[i].want, tags[i].tag);
        if (got == 0) {
            fprintf(text, ", music voices %u, pans", prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC));
            if (g_prg32_audio.mod.channels != n ||
                prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC) != n) {
                fail("a MOD did not take one voice a channel");
            }
            for (uint8_t c = 0; c < n; ++c) {
                int8_t want = (c & 3u) == 0 || (c & 3u) == 3 ? -32 : 32;
                fprintf(text, " %d", g_prg32_audio.voices[c].pan);
                if (!g_prg32_audio.voices[c].active || g_prg32_audio.voices[c].pan != want) {
                    fail("a MOD channel is not on its voice, panned L R R L");
                }
            }
            /* One byte short of its patterns. */
            int short_by_one = prg32_audio_mod_play(m.data, 1084u + n * 256u - 1u, 0);
            fprintf(text, "; %u bytes: %d", 1084u + n * 256u - 1u, short_by_one);
            expect_int(short_by_one, PRG32_AUDIO_MOD_ERR_TRUNCATED, "one byte short");
        }
        fprintf(text, "\n");
    }

    /* 8 channels: a note on channel 7 with 1 04 traces as on channel 0;
     * a Dxx on channel 7 breaks the pattern. */
    const uint8_t orders2[] = {0, 1};
    modb_init_tag(&m, 2, orders2, 2, 8, "8CHN");
    modb_sample(&m, 1, g_mod_square, 64, 0, 64, 0, 64);
    modb_cell(&m, 0, 0, 7, 1, k_mod_period[MOD_C2], 0x1, 0x04);
    static const uint16_t p1[] = {428, 424, 420, 416, 412, 408, 408, 408};
    mod_trace(text, &m, 7, "8 channels, 1xx on channel 7", 8, p1, g_ext_64);
    modb_cell(&m, 0, 0, 7, 0, 0, 0xd, 0x05);
    static const uint32_t d05[] = {P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(0, 0), P(1, 5)};
    mod_positions(text, &m, 0, "8 channels, D05 on channel 7", 6, d05);

    /* Limits: 8 channels on 6 voices is refused, 6 play; 2 channels with 3
     * voices is refused as before (fewer than 4 voices). Under an SFX
     * reserve of 6 of 8 voices an 8-channel module keeps 2, and the other
     * 6 channels count as RESERVED at their notes. */
    modb_init_tag(&m, 1, &order0, 1, 8, "8CHN");
    modb_sample(&m, 1, g_mod_square, 64, 0, 64, 0, 64);
    for (uint8_t c = 0; c < 8; ++c) {
        modb_cell(&m, 0, 0, c, 1, k_mod_period[MOD_C2], 0x0, 0x00);
    }
    g_harness_voices = 6;
    engine_start(PRG32_AUDIO_MODE_MONO);
    int on6 = prg32_audio_mod_play(m.data, m.size, 0);
    g_harness_voices = 3;
    engine_start(PRG32_AUDIO_MODE_MONO);
    static modb_t two;
    modb_init_tag(&two, 1, &order0, 1, 2, "2CHN");
    int two_on3 = prg32_audio_mod_play(two.data, two.size, 0);
    g_harness_voices = HARNESS_LEGACY_VOICES;
    engine_start(PRG32_AUDIO_MODE_MONO);
    expect_int(prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 6), 0, "reserve 6");
    expect_int(prg32_audio_mod_play(m.data, m.size, 0), 0, "8 channels under a reserve");
    fprintf(text, "8 channels on 6 voices: %d; 2 channels on 3 voices: %d; "
            "SFX reserve 6: MOD voices %u, reserved %u\n", on6, two_on3,
            prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC),
            (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED));
    expect_int(on6, PRG32_AUDIO_MOD_ERR_CHANNELS, "8 channels on 6 voices");
    expect_int(two_on3, PRG32_AUDIO_MOD_ERR_ARGS, "2 channels on 3 voices");
    if (prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC) != 2 ||
        prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED) != 6) {
        fail("an 8-channel MOD broke an SFX reserve");
    }
    /* mod_stop silences all 8. */
    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 0);
    prg32_audio_mod_play(m.data, m.size, 0);
    prg32_audio_mod_stop();
    expect_int(prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC), 0, "stop 8 channels");
}

/* The 8-channel song: an original tune over two patterns at speed 4 using
 * the effects of increment 12 (pans 8xx and E8x, glissando, vibrato and
 * tremolo waveforms, E5x, the E0x filter in pattern 1) with the earlier
 * ones. Channels: 0 bass, 1 lead, 2 kick, 3 hat, 4 pad, 5 slides, 6 lead
 * echo, 7 arpeggio. */
static void song8_module(modb_t *m) {
    const uint8_t orders[] = {0, 1};
    modb_init_tag(m, 2, orders, 2, 8, "8CHN");
    modb_sample(m, 1, g_mod_square, 64, 0, 40, 0, 64);
    modb_sample(m, 2, g_mod_saw, 64, 0, 48, 0, 64);
    modb_sample(m, 3, g_mod_noise, 2048, 0, 48, 0, 0);
    modb_sample(m, 4, g_mod_triangle, 32, 0, 36, 0, 32);
    static const uint8_t roots[4] = {9, 5, 0, 7};    /* A, F, C, G */
    static const uint8_t lead[16] = {21, 24, 28, 24, 26, 24, 21, 19,
                                     17, 19, 21, 24, 23, 19, 16, 19};
    for (uint8_t p = 0; p < 2; ++p) {
        for (uint8_t row = 0; row < 64; ++row) {
            uint8_t root = roots[row / 16u];
            if (row % 4u == 0) {
                modb_cell(m, p, row, 0, 1, k_mod_period[MOD_C1 + root], row == 0 ? 0x8 : 0x0,
                          row == 0 ? 0x40 : 0x00);
                modb_cell(m, p, row, 2, 3, k_mod_period[MOD_C2], 0x0, 0x00);
            }
            if (row % 2u == 1) {
                modb_cell(m, p, row, 3, 3, k_mod_period[MOD_C3 + 9], 0xe, 0xc1);
            }
            if (row % 4u == 0) {
                uint8_t note = lead[(row / 4u) % 16u];
                modb_cell(m, p, row, 1, 2, k_mod_period[MOD_C1 + note], 0x0, 0x00);
                modb_cell(m, p, (uint8_t)(row + 1u), 6, 2, k_mod_period[MOD_C1 + note], 0xc, 0x14);
            } else if (row % 4u == 2) {
                modb_cell(m, p, row, 1, 0, 0, 0x4, p ? 0x46 : 0x34);
            }
            if (row % 16u == 0) {
                modb_cell(m, p, row, 4, 4, k_mod_period[MOD_C2 + root], 0x7, 0x43);
                modb_cell(m, p, row, 5, 1, k_mod_period[MOD_C2 + root + 7u], 0x0, 0x00);
            } else if (row % 16u == 8) {
                modb_cell(m, p, row, 5, 0, k_mod_period[MOD_C2 + root + 12u], 0x3, 0x04);
            } else if (row % 16u == 4) {
                modb_cell(m, p, row, 4, 0, 0, 0x7, 0x00);
            }
            if (row % 8u == 0) {
                modb_cell(m, p, row, 7, 4, k_mod_period[MOD_C2 + root + 12u], 0x0, 0x37);
            } else {
                modb_cell(m, p, row, 7, 0, 0, 0x0, row % 8u < 4 ? 0x37 : 0x47);
            }
        }
    }
    /* Settings on cells that keep their notes or need none. */
    modb_cell(m, 0, 0, 2, 3, k_mod_period[MOD_C2], 0xf, 0x04);   /* speed 4 */
    modb_cell(m, 0, 0, 3, 0, 0, 0x8, 0xc0);                       /* hat right */
    modb_cell(m, 0, 0, 1, 2, k_mod_period[MOD_C1 + lead[0]], 0xe, 0x41); /* ramp vibrato */
    modb_cell(m, 0, 0, 6, 0, 0, 0xe, 0x8e);                       /* echo right */
    modb_cell(m, 0, 1, 6, 2, k_mod_period[MOD_C1 + lead[0]], 0xe, 0x5d); /* echo detuned */
    modb_cell(m, 0, 2, 5, 0, 0, 0xe, 0x31);                       /* glissando */
    modb_cell(m, 0, 2, 4, 0, 0, 0xe, 0x72);                       /* square tremolo */
    modb_cell(m, 0, 3, 7, 0, 0, 0x8, 0x30);                       /* arpeggio left */
    modb_cell(m, 1, 0, 3, 3, k_mod_period[MOD_C3 + 9], 0xe, 0x00); /* filter on */
    modb_cell(m, 1, 32, 3, 0, 0, 0xe, 0x01);                       /* filter off */
    modb_cell(m, 1, 1, 1, 0, 0, 0xe, 0x46);                        /* square, kept */
}

#if CONFIG_PRG32_AUDIO_MAX_VOICES >= 32
/* The ESP32-P4's 32 voices: modules of 16 and 32 channels play, one voice a
 * channel, the same at any buffer size (only in the 32-voice build). */
static void scenario_mod32(const char *dir) {
    FILE *text = open_text(dir, "audio_mod32.txt");
    static modb_t m;
    static int16_t a[441 * 20 * 2];
    static int16_t b[441 * 20 * 2];
    const uint8_t order0 = 0;
    g_harness_voices = 32;
    const uint8_t counts[] = {16, 32};
    const char *const tags[] = {"16CN", "32CH"};
    for (int i = 0; i < 2; ++i) {
        uint8_t n = counts[i];
        modb_init_tag(&m, 1, &order0, 1, n, tags[i]);
        modb_sample(&m, 1, g_mod_square, 64, 0, 16, 0, 64);
        for (uint8_t c = 0; c < n; ++c) {
            modb_cell(&m, 0, 0, c, 1, k_mod_period[c], 0x8, (uint8_t)(c * (256u / n)));
        }
        engine_start(PRG32_AUDIO_MODE_STEREO);
        int got = prg32_audio_mod_play(m.data, m.size, 0);
        uint8_t voices = prg32_audio_bus_voices(PRG32_AUDIO_BUS_MUSIC);
        int8_t last_pan = g_prg32_audio.voices[n - 1u].pan;
        render_frames(a, 441 * 20, 441);
        engine_start(PRG32_AUDIO_MODE_STEREO);
        prg32_audio_mod_play(m.data, m.size, 0);
        render_frames(b, 441 * 20, 97);
        size_t differ = 0;
        uint64_t energy = 0;
        for (size_t s = 0; s < 441u * 20u * 2u; ++s) {
            differ += a[s] != b[s];
            energy += (uint64_t)((int64_t)a[s] * a[s]) >> 8;
        }
        fprintf(text, "tag %s: %d, music voices %u, last channel pan %d, energy %llu, "
                "%zu samples differ at 97-frame buffers\n", tags[i], got, voices, last_pan,
                (unsigned long long)energy, differ);
        expect_int(got, 0, tags[i]);
        if (voices != n || differ != 0 || energy == 0) {
            fail("a MOD of 16 or 32 channels did not play on 32 voices");
        }
    }
    modb_init_tag(&m, 1, &order0, 1, 4, "33CH");
    engine_start(PRG32_AUDIO_MODE_MONO);
    int over = prg32_audio_mod_play(m.data, m.size, 0);
    fprintf(text, "tag 33CH: %d\n", over);
    expect_int(over, PRG32_AUDIO_MOD_ERR_FORMAT, "33CH");
    g_harness_voices = HARNESS_LEGACY_VOICES;
    fclose(text);
}
#endif

static void scenario_mod_ext_checks(const char *dir) {
    FILE *text = open_text(dir, "audio_mod_ext.txt");
    mod_samples_fill();
    ext_fill();
    mod_ext_effect_traces(text);
    mod_pan_checks(text);
    mod_filter_checks(text);
    mod_channel_checks(text);
    mod_song_render(dir, text, PRG32_AUDIO_MODE_MONO, "mono", song8_module, "8-channel song",
                    "mod8", "audio_mod8_song.mod");
    mod_song_render(dir, text, PRG32_AUDIO_MODE_STEREO, "stereo", song8_module,
                    "8-channel song", "mod8", "audio_mod8_song.mod");
    fclose(text);
#if CONFIG_PRG32_AUDIO_MAX_VOICES >= 32
    scenario_mod32(dir);
#endif
}

/* ---- Long samples (Phase D increment 10, finding 10) --------------------- */

/* Voice positions are 32.16 fixed point. In 32 bits the index wrapped after
 * frame 65535, so a longer sample never ended and its loop points past 65535
 * were wrong; since increment 10 they are 64 bits. Every case below runs one
 * voice frame by frame and checks, at every frame, the voice's position and
 * whether it still plays against a closed form written from the
 * specification (position k x step, folded into a valid loop once it reaches
 * loop_end; a one-shot stops on the first frame whose index reaches the
 * length), and the PCM against reference_voice. The data is pseudo-random,
 * so a voice that wrapped to index 0 would differ at once. */
#define LONG_FRAMES 131070u   /* the longest MOD sample: 65535 words */
static uint8_t g_long8[LONG_FRAMES];
static uint8_t g_long16[LONG_FRAMES * 2u];

static void long_fill(void) {
    uint32_t seed = 0x2468aceu;
    for (uint32_t i = 0; i < LONG_FRAMES; ++i) {
        seed = seed * 1664525u + 1013904223u;
        g_long8[i] = (uint8_t)(seed >> 24);
        g_long16[i * 2u] = (uint8_t)(seed >> 8);
        g_long16[i * 2u + 1u] = (uint8_t)(seed >> 16);
    }
}

/* Where a voice started at position 0 with `step` is after `k` steps: k x
 * step, folded into [loop_start, loop_end) once it reaches loop_end. */
static uint64_t long_position(uint64_t k, uint64_t step, bool loop, uint32_t loop_start,
                              uint32_t loop_end) {
    uint64_t pos = k * step;
    uint64_t end = (uint64_t)loop_end << 16;
    if (loop && pos >= end) {
        uint64_t start = (uint64_t)loop_start << 16;
        pos = start + (pos - start) % (end - start);
    }
    return pos;
}

/* The frame on which a one-shot voice stops (outputs nothing and becomes
 * inactive): the first k with floor(k x step / 65536) >= length. */
static uint64_t long_stop_frame(uint32_t length, uint64_t step) {
    return (((uint64_t)length << 16) + step - 1u) / step;
}

static uint32_t fnv1a_pcm(const int16_t *pcm, size_t samples) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < samples; ++i) {
        uint16_t v = (uint16_t)pcm[i];
        h = (h ^ (v & 0xffu)) * 16777619u;
        h = (h ^ (v >> 8)) * 16777619u;
    }
    return h;
}

static void long_check(FILE *text, const char *label, const uint8_t *data, uint32_t length,
                       uint8_t flags, uint32_t loop_start, uint32_t loop_end, uint16_t pitch,
                       uint32_t frames) {
    const bool loop = (flags & PRG32_AUDIO_SAMPLE_LOOP) != 0u;
    const uint64_t step = ((uint64_t)pitch << 16) / 1024u;
    const uint64_t want_stop = loop ? UINT64_MAX : long_stop_frame(length, step);
    int16_t *got = malloc(frames * sizeof(int16_t));
    if (!got) {
        fail("out of memory");
    }
    engine_start(PRG32_AUDIO_MODE_MONO);
    if (prg32_audio_register_sample(0, data, length, 60, flags, loop_start, loop_end) != 0) {
        fail("register_sample refused a long sample");
    }
    int ch = prg32_audio_play_sample(0, 255, pitch);
    const prg32_audio_voice_t *voice = &g_prg32_audio.voices[ch];
    uint64_t stopped = UINT64_MAX;
    uint64_t wrong_position = 0;
    for (uint32_t k = 0; k < frames; ++k) {
        prg32_audio_render(&got[k], 1);
        bool should_play = k < want_stop;
        if (voice->active != should_play) {
            fprintf(stderr, "%s: frame %u active %d, expected %d\n", label, k, voice->active,
                    should_play);
            fail("a long sample stopped on the wrong frame");
        }
        if (!voice->active) {
            if (stopped == UINT64_MAX) {
                stopped = k;
            }
        } else if (voice->position_fp != long_position(k + 1u, step, loop, loop_start, loop_end)) {
            wrong_position++;
        }
    }
    uint64_t differ = reference_voice(data, length, (flags & PRG32_AUDIO_SAMPLE_PCM16) != 0,
                                      (flags & PRG32_AUDIO_SAMPLE_INTERPOLATE) != 0, loop,
                                      loop_start, loop_end, pitch, g_prg32_audio.master_volume,
                                      256, got, frames);
    if (stopped == UINT64_MAX) {
        fprintf(text, "%s: pitch %u, %u frames, still playing at index %llu",
                label, pitch, frames, (unsigned long long)(voice->position_fp >> 16));
    } else {
        fprintf(text, "%s: pitch %u, %u frames, stopped on frame %llu", label, pitch, frames,
                (unsigned long long)stopped);
    }
    fprintf(text, "; positions off %llu; %llu samples differ from the reference; pcm %08x\n",
            (unsigned long long)wrong_position, (unsigned long long)differ,
            fnv1a_pcm(got, frames));
    free(got);
    if (wrong_position != 0 || differ != 0) {
        fail("a long sample's position or PCM differs from the reference");
    }
}

/* A module with one sample of 131070 bytes (65535 words), played from row 0
 * at B-3 (period 113). Without a loop the voice stops when the index reaches
 * 131070; with a loop of bytes 65536..131070 it stays in the loop until the
 * song ends (64 rows of 6 ticks at 125 BPM: 7680 ms). */
#define LONG_MOD_BYTES (1084u + 1024u + LONG_FRAMES)
static uint8_t g_long_mod[LONG_MOD_BYTES];

static void long_mod_check(FILE *text, bool loop) {
    memset(g_long_mod, 0, sizeof(g_long_mod));
    memcpy(g_long_mod, "PRG32 long sample", 17);
    uint8_t *h = g_long_mod + 20;
    put_be16(h + 22, (uint16_t)(LONG_FRAMES / 2u));
    h[25] = 64;
    put_be16(h + 26, loop ? 32768u : 0u);
    put_be16(h + 28, loop ? 32767u : 1u);
    g_long_mod[950] = 1;           /* song length; order 0 = pattern 0 */
    memcpy(g_long_mod + 1080, "M.K.", 4);
    uint8_t *cell = g_long_mod + 1084;   /* row 0, channel 0 */
    cell[0] = (uint8_t)(113u >> 8);      /* sample 1 (high nibble 0) */
    cell[1] = (uint8_t)(113u & 0xffu);
    cell[2] = 0x10;                      /* sample 1, no effect */
    memcpy(g_long_mod + 1084 + 1024, g_long8, LONG_FRAMES);

    engine_start(PRG32_AUDIO_MODE_MONO);
    int r = prg32_audio_mod_play(g_long_mod, sizeof(g_long_mod), 0);
    expect_int(r, 0, "a module with a 131070-byte sample");
    /* The spec's step for a period: 3546895 x 65536 / (period x 22050). */
    const uint64_t step = (3546895ull << 16) / (113u * 22050u);
    const uint32_t loop_start = loop ? 65536u : 0u;
    const uint32_t loop_end = loop ? LONG_FRAMES : 0u;
    const uint32_t song_frames = 7680u * 22050u / 1000u;
    const prg32_audio_voice_t *voice = &g_prg32_audio.voices[0];
    uint64_t started = UINT64_MAX;
    uint64_t stopped = UINT64_MAX;
    uint64_t wrong_position = 0;
    int16_t pcm;
    uint32_t h32 = 2166136261u;
    for (uint32_t k = 0; k < song_frames + 2205u; ++k) {
        prg32_audio_render(&pcm, 1);
        h32 = (h32 ^ (uint16_t)pcm) * 16777619u;
        if (started == UINT64_MAX) {
            if (voice->active) {
                started = k;
            } else {
                continue;
            }
        }
        if (voice->active) {
            if (stopped != UINT64_MAX) {
                fail("a long MOD sample started again");
            }
            uint64_t steps = k - started + 1u;
            if (voice->position_fp != long_position(steps, step, loop, loop_start, loop_end)) {
                wrong_position++;
            }
        } else if (stopped == UINT64_MAX) {
            stopped = k;
        }
    }
    uint64_t want = loop ? UINT64_MAX : started + long_stop_frame(LONG_FRAMES, step);
    fprintf(text, "MOD, 131070-byte sample%s at B-3: step %llu, started on frame %llu, "
            "stopped on frame %llu (expected %s%llu), positions off %llu, song over %s, "
            "pcm %08x\n", loop ? ", loop 65536..131070" : "", (unsigned long long)step,
            (unsigned long long)started, (unsigned long long)stopped,
            loop ? "the end of the song, " : "", (unsigned long long)(loop ? stopped : want),
            (unsigned long long)wrong_position,
            prg32_audio_mod_position() == PRG32_AUDIO_MOD_STOPPED ? "yes" : "no", h32);
    if (started == UINT64_MAX || wrong_position != 0 ||
        prg32_audio_mod_position() != PRG32_AUDIO_MOD_STOPPED) {
        fail("a long MOD sample played wrongly");
    }
    if (!loop && stopped != want) {
        fail("a long MOD sample stopped on the wrong frame");
    }
    /* Looped, the voice plays until the song's end clears it. */
    if (loop && (stopped == UINT64_MAX || stopped + 1u < song_frames)) {
        fail("a looped long MOD sample stopped before the end of the song");
    }
}

static void scenario_long_checks(const char *dir) {
    FILE *text = open_text(dir, "audio_long.txt");
    const uint8_t pcm16 = PRG32_AUDIO_SAMPLE_PCM16;
    const uint8_t interp = PRG32_AUDIO_SAMPLE_INTERPOLATE;
    const uint8_t loop = PRG32_AUDIO_SAMPLE_LOOP;
    long_fill();
    /* Finding 10's case: it was still playing, from its start, at 140000. */
    long_check(text, "8-bit one-shot, 70000 frames", g_long8, 70000, 0, 0, 0, 1024, 140000);
    long_check(text, "8-bit one-shot, 65535 frames", g_long8, 65535, 0, 0, 0, 1024, 70000);
    long_check(text, "8-bit one-shot, 65536 frames", g_long8, 65536, 0, 0, 0, 1024, 70000);
    /* Near 65536 frames at the highest pitch, a 32-bit position overflowed
     * on its last step even before the index reached 65536. */
    long_check(text, "8-bit one-shot, 65500 frames, highest pitch", g_long8, 65500, 0, 0, 0,
               65535, 2048);
    long_check(text, "8-bit one-shot, 131070 frames", g_long8, LONG_FRAMES, 0, 0, 0, 1536,
               90000);
    long_check(text, "16-bit interpolated one-shot, 131070 frames", g_long16, LONG_FRAMES,
               pcm16 | interp, 0, 0, 700, 200000);
    long_check(text, "8-bit looped 1000..100000", g_long8, 100000, loop, 1000, 100000, 1024,
               250000);
    long_check(text, "16-bit interpolated looped 65000..66000 (across 65536)", g_long16,
               66000, pcm16 | interp | loop, 65000, 66000, 1536, 150000);
    long_check(text, "8-bit interpolated looped 70000..131070", g_long8, LONG_FRAMES,
               interp | loop, 70000, LONG_FRAMES, 3001, 300000);
    long_check(text, "8-bit looped 0..131070, highest pitch", g_long8, LONG_FRAMES, loop, 0,
               LONG_FRAMES, 65535, 100000);
    long_mod_check(text, false);
    long_mod_check(text, true);
    fclose(text);
}

/* ---- Channel mix per bus and scheduled mix calls (Phase D increment 13) --- */

#define MIX_FRAMES 22050u   /* one second */
static int16_t g_mix_a[MIX_FRAMES * 2];
static int16_t g_mix_b[MIX_FRAMES * 2];

static uint64_t pcm_differ(const int16_t *a, const int16_t *b, size_t samples) {
    uint64_t differ = 0;
    for (size_t i = 0; i < samples; ++i) {
        differ += a[i] != b[i];
    }
    return differ;
}

static const char *mix_name(uint8_t mode) {
    return mode == PRG32_AUDIO_MIX_PER_BUS ? "per-bus" : "shared";
}

/* Finding 9: a track's SET_VOLUME and SET_PAN on channel 0 while a sound
 * effect plays there. The track starts no note, so in the per-bus mode the
 * effect must sound exactly as it does alone. */
static const prg32_audio_event_t k_mix_volume_track[] = {
    {0, PRG32_AUDIO_CMD_SET_VOLUME, 0, 60},
    {0, PRG32_AUDIO_CMD_SET_PAN, 0, 0xc0},
    {4, PRG32_AUDIO_CMD_SET_VOLUME, 0, 255},
    {0, PRG32_AUDIO_CMD_SET_PAN, 0, 40},
    {4, PRG32_AUDIO_CMD_END, 0, 0},
};

static uint64_t mix_finding9(FILE *text, uint8_t mode) {
    size_t samples = MIX_FRAMES * 2u;
    for (int with_track = 0; with_track < 2; ++with_track) {
        engine_start(PRG32_AUDIO_MODE_STEREO);
        expect_int(prg32_audio_set_mix_mode(mode), 0, "set_mix_mode");
        expect_int(prg32_audio_play_sample_pan(62, 200, 1024, -20), 0, "effect on voice 0");
        if (with_track) {
            prg32_audio_register_track(0, k_mix_volume_track, 5);
            prg32_audio_play_track(0);
        }
        render_frames(with_track ? g_mix_b : g_mix_a, MIX_FRAMES, 441);
    }
    uint64_t differ = pcm_differ(g_mix_a, g_mix_b, samples);
    fprintf(text, "finding 9, %s mix: the track's SET_VOLUME/SET_PAN on the effect's channel "
            "change %llu of %zu samples; channel 0: music mix %u/%d, SFX mix %u/%d, effect "
            "pan %d\n", mix_name(mode), (unsigned long long)differ, samples,
            g_prg32_audio.channel_volume[0], g_prg32_audio.channel_pan[0],
            g_prg32_audio.sfx_channel_volume[0], g_prg32_audio.sfx_channel_pan[0],
            g_prg32_audio.voices[0].pan);
    return differ;
}

/* Finding 4: a sound effect on channel 0, stopped, then a track's note there.
 * The pre-roll is 441 frames, a whole 20 ms, so the track's first event falls
 * on the same frame after its start as when the track plays alone. */
static const prg32_audio_event_t k_mix_note_track[] = {
    {0, PRG32_AUDIO_CMD_NOTE_ON, 0, 64},
    {8, PRG32_AUDIO_CMD_END, 0, 0},
};

static uint64_t mix_finding4(FILE *text, uint8_t mode) {
    size_t samples = MIX_FRAMES * 2u;
    uint8_t volume = 0;
    int8_t pan = 0;
    for (int after_effect = 0; after_effect < 2; ++after_effect) {
        engine_start(PRG32_AUDIO_MODE_STEREO);
        expect_int(prg32_audio_set_mix_mode(mode), 0, "set_mix_mode");
        if (after_effect) {
            expect_int(prg32_audio_play_sample_pan(62, 90, 2048, -40), 0, "effect on voice 0");
            render_frames(NULL, 441, 441);
            prg32_audio_stop_channel(0);
        }
        prg32_audio_register_track(0, k_mix_note_track, 2);
        prg32_audio_play_track(0);
        render_frames(after_effect ? g_mix_b : g_mix_a, MIX_FRAMES, 441);
        if (after_effect) {
            volume = g_prg32_audio.voices[0].volume;
            pan = g_prg32_audio.voices[0].pan;
        }
    }
    uint64_t differ = pcm_differ(g_mix_a, g_mix_b, samples);
    fprintf(text, "finding 4, %s mix: after an effect (volume 90, pan -40) the track's note "
            "plays at volume %u, pan %d; %llu of %zu samples differ from the track alone\n",
            mix_name(mode), volume, pan, (unsigned long long)differ, samples);
    if (mode == PRG32_AUDIO_MIX_PER_BUS ? (volume != 255 || pan != 0)
                                        : (volume != 90 || pan != -40)) {
        fail("finding 4: the track's note takes the wrong mix");
    }
    return differ;
}

/* The other way round: a cartridge's channel volume and pan on a channel
 * where the music plays. */
static void mix_cartridge_on_music(FILE *text, uint8_t mode) {
    engine_start(PRG32_AUDIO_MODE_STEREO);
    expect_int(prg32_audio_set_mix_mode(mode), 0, "set_mix_mode");
    prg32_audio_register_track(0, k_mix_note_track, 2);
    prg32_audio_play_track(0);
    render_frames(NULL, 441, 441);
    prg32_audio_set_channel_volume(0, 30);
    prg32_audio_set_channel_pan(0, 50);
    uint8_t music_volume = prg32_audio_mix_volume(PRG32_AUDIO_BUS_MUSIC)[0];
    int8_t music_pan = g_prg32_audio.voices[0].pan;
    prg32_audio_set_channel_bus(0, PRG32_AUDIO_BUS_MUSIC);
    prg32_audio_set_channel_volume(0, 31);
    prg32_audio_set_channel_pan(0, 51);
    fprintf(text, "%s mix: the cartridge's volume 30, pan 50 on the music's channel 0 -> music "
            "volume %u, pan %d; after set_channel_bus(0, MUSIC), 31 and 51 -> %u, %d\n",
            mix_name(mode), music_volume, music_pan,
            prg32_audio_mix_volume(PRG32_AUDIO_BUS_MUSIC)[0], g_prg32_audio.voices[0].pan);
    bool shared = mode == PRG32_AUDIO_MIX_SHARED;
    if (music_volume != (shared ? 30 : 255) || music_pan != (shared ? 50 : 0) ||
        prg32_audio_mix_volume(PRG32_AUDIO_BUS_MUSIC)[0] != 31 ||
        g_prg32_audio.voices[0].pan != 51) {
        fail("a cartridge's channel mix reaches the music in the per-bus mode");
    }
}

/* In the per-bus mode a cartridge's note takes the pan of its own bus's mix,
 * not the one a track's SET_PAN left on the channel. */
static void mix_cartridge_note_pan(FILE *text) {
    engine_start(PRG32_AUDIO_MODE_STEREO);
    expect_int(prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_PER_BUS), 0, "set_mix_mode");
    prg32_audio_set_channel_pan_bus(1, -50, PRG32_AUDIO_BUS_MUSIC); /* a track's SET_PAN */
    prg32_audio_set_channel_pan(1, 20);
    prg32_audio_note_on(1, PRG32_DEFAULT_INSTRUMENT_ID, 60, 100);
    prg32_audio_set_channel_pan_bus(2, -50, PRG32_AUDIO_BUS_MUSIC);
    prg32_audio_set_channel_pan(2, 25);
    prg32_audio_note(2, PRG32_DEFAULT_INSTRUMENT_ID, 62, 100, 50);
    fprintf(text, "per-bus mix: music pan -50 and SFX pan 20 and 25 on channels 1 and 2 -> "
            "note_on pan %d, note pan %d\n", g_prg32_audio.voices[1].pan,
            g_prg32_audio.voices[2].pan);
    if (g_prg32_audio.voices[1].pan != 20 || g_prg32_audio.voices[2].pan != 25) {
        fail("a cartridge note takes the music bus's pan in the per-bus mode");
    }
}

/* Entering the per-bus mode while voices of both buses play changes no
 * sample: the SFX mix starts as a copy of the shared one. */
static void mix_switch(FILE *text, prg32_audio_mode_t audio_mode, const char *mode_name) {
    size_t channels = audio_mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
    for (int switched = 0; switched < 2; ++switched) {
        int16_t *out = switched ? g_mix_b : g_mix_a;
        engine_start(audio_mode);
        expect_int(prg32_audio_play_sample_pan(62, 150, 1536, 30), 0, "effect on voice 0");
        prg32_audio_set_channel_bus(2, PRG32_AUDIO_BUS_MUSIC);
        prg32_audio_note_on(2, PRG32_DEFAULT_INSTRUMENT_ID, 67, 200);
        prg32_audio_set_channel_volume(2, 120);
        prg32_audio_set_channel_volume(0, 180);
        render_frames(out, 2000, 441);
        if (switched) {
            expect_int(prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_PER_BUS), 0, "set_mix_mode");
        }
        render_frames(&out[2000 * channels], MIX_FRAMES - 2000, 441);
    }
    uint64_t differ = pcm_differ(g_mix_a, g_mix_b, MIX_FRAMES * channels);
    fprintf(text, "%s: entering the per-bus mode at frame 2000 changes %llu samples\n",
            mode_name, (unsigned long long)differ);
    if (differ != 0) {
        fail("entering the per-bus mix mode changes the sound");
    }
}

static void mix_mode_checks(FILE *text) {
    engine_start(PRG32_AUDIO_MODE_MONO);
    int bad = prg32_audio_set_mix_mode(2);
    uint8_t after_bad = g_prg32_audio.mix_mode;
    expect_int(prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_PER_BUS), 0, "set_mix_mode(1)");
    expect_int(prg32_audio_play_sample(62, 150, 1024), 0, "effect on voice 0");
    expect_int(prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_PER_BUS), 0, "set_mix_mode(1) again");
    uint8_t sfx_kept = g_prg32_audio.sfx_channel_volume[0];
    uint8_t music_kept = g_prg32_audio.channel_volume[0];
    expect_int(prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_SHARED), 0, "set_mix_mode(0)");
    uint8_t shared_after = prg32_audio_mix_volume(PRG32_AUDIO_BUS_SFX)[0];
    expect_int(prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_PER_BUS), 0, "set_mix_mode(1)");
    prg32_audio_set_channel_volume(5, 7);
    prg32_audio_set_channel_pan(5, -7);
    prg32_audio_clear_assets();
    fprintf(text, "set_mix_mode(2) = %d, mode stays %u; per-bus again keeps the SFX mix %u "
            "(music %u); back to shared, voice 0 uses %u; after clear_assets: mode %u, SFX "
            "mix of channel 5 %u/%d\n", bad, after_bad, sfx_kept, music_kept, shared_after,
            g_prg32_audio.mix_mode, g_prg32_audio.sfx_channel_volume[5],
            g_prg32_audio.sfx_channel_pan[5]);
    if (bad != -1 || after_bad != PRG32_AUDIO_MIX_SHARED || sfx_kept != 150 ||
        music_kept != 255 || shared_after != 255 ||
        g_prg32_audio.mix_mode != PRG32_AUDIO_MIX_SHARED ||
        g_prg32_audio.sfx_channel_volume[5] != 255 || g_prg32_audio.sfx_channel_pan[5] != 0) {
        fail("the mix mode calls or their reset are wrong");
    }
}

/* ---- Scheduled mix and tempo calls ---- */

enum { MIX_AT_VOLUME, MIX_AT_PAN, MIX_AT_BUS, MIX_AT_TEMPO, MIX_AT_KINDS };
static const char *const k_mix_at_names[MIX_AT_KINDS] = {
    "channel volume", "channel pan", "bus volume", "tempo",
};

static int mix_at_queue(int kind, uint32_t at_ms) {
    switch (kind) {
    case MIX_AT_VOLUME: return prg32_audio_set_channel_volume_at(at_ms, 3, 77);
    case MIX_AT_PAN: return prg32_audio_set_channel_pan_at(at_ms, 3, -33);
    case MIX_AT_BUS: return prg32_audio_set_bus_volume_at(at_ms, PRG32_AUDIO_BUS_MUSIC, 99);
    default: return prg32_audio_set_tempo_at(at_ms, 177);
    }
}

static bool mix_at_done(int kind) {
    switch (kind) {
    case MIX_AT_VOLUME: return g_prg32_audio.channel_volume[3] == 77;
    case MIX_AT_PAN: return g_prg32_audio.channel_pan[3] == -33;
    case MIX_AT_BUS: return g_prg32_audio.bus_volume[PRG32_AUDIO_BUS_MUSIC] == 99;
    default: return g_prg32_audio.tracker.tempo_bpm == 177;
    }
}

/* Every kind acts from the first frame of its millisecond: the frame count
 * when its effect is first seen, rendering one frame at a time. */
static void mix_at_first_frame(FILE *text) {
    static const uint32_t ahead[] = {1, 7, 1000};
    for (int kind = 0; kind < MIX_AT_KINDS; ++kind) {
        uint32_t cases = 0;
        uint32_t wrong = 0;
        for (uint32_t offset = 0; offset < 23; offset += 5) {
            for (size_t a = 0; a < sizeof(ahead) / sizeof(ahead[0]); ++a) {
                engine_start(PRG32_AUDIO_MODE_MONO);
                render_frames(NULL, 1000 + offset, 1000 + offset);
                uint32_t m = prg32_audio_clock_ms() + ahead[a];
                expect_int(mix_at_queue(kind, m), 0, "a scheduled mix call");
                int16_t one[2];
                uint64_t got = 0;
                for (uint32_t i = 0; i < 30000; ++i) {
                    if (mix_at_done(kind)) {
                        got = g_prg32_audio.rendered_frames;
                        break;
                    }
                    prg32_audio_render(one, 1);
                }
                cases++;
                if (got != first_frame_of_ms(m)) {
                    wrong++;
                    fprintf(text, "  %s at ms %u: first frame %llu, expected %llu\n",
                            k_mix_at_names[kind], m, (unsigned long long)got,
                            (unsigned long long)first_frame_of_ms(m));
                }
            }
        }
        fprintf(text, "%s: first frame of the scheduled millisecond, %u cases, %u wrong\n",
                k_mix_at_names[kind], cases, wrong);
        if (wrong != 0) {
            fail("a scheduled mix call does not act on the first frame of its millisecond");
        }
    }
}

/* A track and two cartridge notes (a PCM and a synth instrument) under fades,
 * pan sweeps, bus volume changes, and tempo changes, in the per-bus mode: the
 * same PCM at every buffer size. 28 calls, within the queue's 32. */
static const prg32_audio_event_t k_mix_pattern_track[] = {
    {0, PRG32_AUDIO_CMD_NOTE_ON, 0, 60},
    {0, PRG32_AUDIO_CMD_NOTE_ON, 1, 64},
    {2, PRG32_AUDIO_CMD_SET_VOLUME, 0, 140},
    {2, PRG32_AUDIO_CMD_NOTE_ON, 0, 67},
    {2, PRG32_AUDIO_CMD_NOTE_OFF, 1, 0},
    {2, PRG32_AUDIO_CMD_SET_PAN, 0, 0xd0},
    {2, PRG32_AUDIO_CMD_JUMP, 0, 0},
};

static void mix_pattern(void) {
    static const prg32_instrument_desc_t pluck = {
        PRG32_AUDIO_SYNTH_PULSE(6, 11, 1), 190, -10, 1, 30, 120, 25,
    };
    uint32_t t = prg32_audio_clock_ms();
    prg32_audio_register_instrument(1, &pluck);
    prg32_audio_register_track(0, k_mix_pattern_track, 7);
    expect_int(prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_PER_BUS), 0, "set_mix_mode");
    prg32_audio_play_track(0);
    prg32_audio_note_on(4, PRG32_DEFAULT_INSTRUMENT_ID, 72, 180);
    /* A synth effect: its SFX mix (150) is not the shared one (255). */
    prg32_audio_note_on(5, 1, 76, 150);
    for (uint32_t i = 0; i < 10; ++i) {
        prg32_audio_set_channel_volume_at(t + 30u + i * 97u, 4, (uint8_t)(250u - i * 22u));
        prg32_audio_set_channel_pan_at(t + 45u + i * 101u, 4, (int8_t)(-60 + (int)i * 13));
    }
    for (uint32_t i = 0; i < 6; ++i) {
        prg32_audio_set_bus_volume_at(t + 100u + i * 211u, (uint8_t)(i & 1u),
                                      (uint8_t)(255u - i * 37u));
    }
    prg32_audio_set_tempo_at(t + 400u, 180);
    prg32_audio_set_tempo_at(t + 900u, 90);
}

static void mix_schedule_pcm(const char *dir, FILE *text, prg32_audio_mode_t mode,
                             const char *mode_name) {
    static int16_t reference[2 * PRG32_AUDIO_ENGINE_RATE * 2];
    static int16_t other[2 * PRG32_AUDIO_ENGINE_RATE * 2];
    static const size_t pieces[] = {441, 128, 97, 1};
    size_t channels = mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
    size_t frames = 2u * PRG32_AUDIO_ENGINE_RATE;
    for (size_t p = 0; p < sizeof(pieces) / sizeof(pieces[0]); ++p) {
        int16_t *out = p == 0 ? reference : other;
        engine_start(mode);
        render_frames(out, 300, pieces[p]);
        mix_pattern();
        render_frames(&out[300 * channels], frames - 300, pieces[p]);
        if (p == 0) {
            FILE *pcm = open_out(dir, "mix_schedule", mode_name);
            write_pcm(pcm, reference, frames * channels);
            fclose(pcm);
            fprintf(text, "%s pattern: tempo %u, bus volumes %u %u, channel 4 mix %u/%d at "
                    "the end\n", mode_name, g_prg32_audio.tracker.tempo_bpm,
                    g_prg32_audio.bus_volume[0], g_prg32_audio.bus_volume[1],
                    g_prg32_audio.sfx_channel_volume[4], g_prg32_audio.sfx_channel_pan[4]);
            continue;
        }
        uint64_t differ = pcm_differ(reference, other, frames * channels);
        fprintf(text, "%s, %zu-frame buffers: %llu samples differ from 441-frame buffers\n",
                mode_name, pieces[p], (unsigned long long)differ);
        if (differ != 0) {
            fail("a scheduled mix call depends on the buffer size");
        }
    }
}

/* A tempo change scheduled between two tracker ticks: the reference steps
 * the tracker's rule one millisecond at a time (tick = 60000 / (bpm x 4) ms,
 * ticks consumed after the millisecond is added, the queue run after the
 * tracker at the same boundary). */
static const prg32_audio_event_t k_mix_tempo_track[] = {
    {1, PRG32_AUDIO_CMD_NOTE_ON, 0, 60}, {1, PRG32_AUDIO_CMD_NOTE_ON, 0, 61},
    {1, PRG32_AUDIO_CMD_NOTE_ON, 0, 62}, {1, PRG32_AUDIO_CMD_NOTE_ON, 0, 63},
    {1, PRG32_AUDIO_CMD_NOTE_ON, 0, 64}, {1, PRG32_AUDIO_CMD_NOTE_ON, 0, 65},
    {1, PRG32_AUDIO_CMD_NOTE_ON, 0, 66}, {1, PRG32_AUDIO_CMD_NOTE_ON, 0, 67},
    {0, PRG32_AUDIO_CMD_END, 0, 0},
};

static void mix_tempo_reference(uint32_t start, uint32_t tempo_at, uint16_t new_bpm,
                                uint32_t *fired) {
    uint32_t accum = 0;
    uint32_t next_delta = 0;
    uint32_t index = 0;
    uint16_t bpm = 120;
    for (uint32_t ms = start + 1u; index < 8u && ms < start + 5000u; ++ms) {
        accum++;
        for (;;) {
            if (next_delta > 0) {
                uint32_t tick = 60000u / ((uint32_t)bpm * 4u);
                if (accum < tick) {
                    break;
                }
                accum -= tick;
                next_delta--;
                continue;
            }
            if (index >= 8u) {
                break;
            }
            fired[index++] = ms;
            next_delta = 1;
        }
        if (ms == tempo_at) {
            bpm = new_bpm;
        }
    }
}

static void mix_tempo_check(FILE *text) {
    engine_start(PRG32_AUDIO_MODE_MONO);
    render_frames(NULL, 441, 441);
    uint32_t t = prg32_audio_clock_ms();
    prg32_audio_register_track(0, k_mix_tempo_track, 9);
    prg32_audio_play_track(0);
    expect_int(prg32_audio_set_tempo_at(t + 300u, 240), 0, "set_tempo_at");
    uint32_t got[8] = {0};
    uint32_t count = 0;
    uint32_t last_step = 0;
    int16_t one[2];
    for (uint32_t i = 0; i < 2u * PRG32_AUDIO_ENGINE_RATE && count < 8u; ++i) {
        const prg32_audio_voice_t *voice = &g_prg32_audio.voices[0];
        if (voice->active && voice->step_fp != last_step) {
            last_step = voice->step_fp;
            got[count++] = g_prg32_audio.clock_ms - t;
        }
        prg32_audio_render(one, 1);
    }
    uint32_t reference[8] = {0};
    mix_tempo_reference(0, 300, 240, reference);
    static const uint32_t by_hand[8] = {1, 125, 250, 312, 374, 436, 498, 560};
    fprintf(text, "tempo 120 -> 240 at +300 ms: notes at +");
    bool wrong = count != 8u;
    for (uint32_t i = 0; i < 8u; ++i) {
        fprintf(text, "%u%s", got[i], i < 7u ? " " : "");
        wrong |= got[i] != reference[i] || got[i] != by_hand[i];
    }
    fprintf(text, " ms (reference and by hand: 1 125 250 312 374 436 498 560)\n");
    if (wrong) {
        fail("a scheduled tempo change does not time the tracker's ticks");
    }
}

static void mix_at_edges(FILE *text) {
    /* A mix call for a millisecond already begun is late, and acts at the
     * next millisecond. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    render_frames(NULL, 2000, 2000);
    uint32_t now = prg32_audio_clock_ms();
    expect_int(prg32_audio_set_channel_volume_at(now, 0, 10), 0, "late volume call");
    render_frames(NULL, 30, 30);
    fprintf(text, "late volume call: late %u, channel 0 volume %u\n",
            (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_LATE),
            g_prg32_audio.channel_volume[0]);
    if (prg32_audio_loss_count(PRG32_AUDIO_LOSS_LATE) != 1 ||
        g_prg32_audio.channel_volume[0] != 10) {
        fail("a late mix call is not counted or does not act");
    }

    /* Arguments the immediate calls ignore are queued, then ignored; a pan is
     * clamped as by the immediate call; a tempo outside 30..300 too. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    now = prg32_audio_clock_ms();
    int queued = prg32_audio_set_bus_volume_at(now + 5u, 7, 0) +
                 prg32_audio_set_channel_volume_at(now + 5u, 40, 0) +
                 prg32_audio_set_channel_pan_at(now + 5u, 1, 127) +
                 prg32_audio_set_tempo_at(now + 6u, 1000);
    render_frames(NULL, 441, 441);
    fprintf(text, "ignored and clamped calls: queued %d, bus volumes %u %u, channel 1 pan %d, "
            "tempo %u\n", queued, g_prg32_audio.bus_volume[0], g_prg32_audio.bus_volume[1],
            g_prg32_audio.channel_pan[1], g_prg32_audio.tracker.tempo_bpm);
    if (queued != 0 || g_prg32_audio.bus_volume[0] != 255 || g_prg32_audio.bus_volume[1] != 255 ||
        g_prg32_audio.channel_pan[1] != 63 || g_prg32_audio.tracker.tempo_bpm != 300) {
        fail("a scheduled mix call does not do what the immediate call does");
    }

    /* stop_all forgets the mix calls too; the queue is shared with notes. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    now = prg32_audio_clock_ms();
    for (uint32_t i = 0; i < PRG32_AUDIO_SCHEDULE_SLOTS; ++i) {
        prg32_audio_set_channel_volume_at(now + 50u, 0, 1);
    }
    int refused = prg32_audio_set_tempo_at(now + 50u, 100);
    uint32_t full = prg32_audio_loss_count(PRG32_AUDIO_LOSS_QUEUE_FULL);
    prg32_audio_stop_all();
    render_frames(NULL, 2205, 441);
    fprintf(text, "call 33 -> %d (queue full %u); after stop_all: queued %u, channel 0 "
            "volume %u\n", refused, (unsigned)full, (unsigned)g_prg32_audio.scheduled_count,
            g_prg32_audio.channel_volume[0]);
    if (refused != -1 || full != 1 || g_prg32_audio.scheduled_count != 0 ||
        g_prg32_audio.channel_volume[0] != 255) {
        fail("the queue does not hold or forget mix calls as it does notes");
    }
}

static void scenario_mix_checks(const char *dir) {
    FILE *text = open_text(dir, "audio_mix.txt");
    uint64_t shared9 = mix_finding9(text, PRG32_AUDIO_MIX_SHARED);
    uint64_t per_bus9 = mix_finding9(text, PRG32_AUDIO_MIX_PER_BUS);
    if (shared9 == 0 || per_bus9 != 0) {
        fail("finding 9: the per-bus mix does not keep the track off the effect");
    }
    uint64_t shared4 = mix_finding4(text, PRG32_AUDIO_MIX_SHARED);
    uint64_t per_bus4 = mix_finding4(text, PRG32_AUDIO_MIX_PER_BUS);
    if (shared4 == 0 || per_bus4 != 0) {
        fail("finding 4: the per-bus mix does not keep the effect off the track");
    }
    mix_cartridge_on_music(text, PRG32_AUDIO_MIX_SHARED);
    mix_cartridge_on_music(text, PRG32_AUDIO_MIX_PER_BUS);
    mix_cartridge_note_pan(text);
    mix_switch(text, PRG32_AUDIO_MODE_MONO, "mono");
    mix_switch(text, PRG32_AUDIO_MODE_STEREO, "stereo");
    mix_mode_checks(text);
    mix_at_first_frame(text);
    mix_schedule_pcm(dir, text, PRG32_AUDIO_MODE_MONO, "mono");
    mix_schedule_pcm(dir, text, PRG32_AUDIO_MODE_STEREO, "stereo");
    mix_tempo_check(text);
    mix_at_edges(text);
    fclose(text);
}

/* ---- Voice handles, sample lifetime and unload (Phase D increment 14) ----- */

#define HANDLE(generation, voice) ((int)(((uint32_t)(generation) << 8) | (voice)))

static void handle_expect(int got, int want, const char *what) {
    if (got != want) {
        fprintf(stderr, "%s: got %d, expected %d\n", what, got, want);
        fail("a voice handle call returned the wrong result");
    }
}

/* A handle names its voice: the volume and pan calls change that voice and
 * never its channel's mix; after the voice stops, every call is refused and
 * counted, and the query is not. */
static void handle_basics(FILE *text) {
    engine_start(PRG32_AUDIO_MODE_STEREO);
    int h = prg32_audio_play_sample_handle(62, 200, 1024, -20);
    handle_expect(h, HANDLE(1, 0), "first handle: generation 1, voice 0");
    handle_expect(prg32_audio_voice_playing(h), 1, "playing");
    handle_expect(prg32_audio_voice_set_volume(h, 50), 0, "set_volume");
    handle_expect(prg32_audio_voice_set_pan(h, 100), 0, "set_pan");
    handle_expect(prg32_audio_voice_set_pitch(h, 2048), 0, "set_pitch");
    const prg32_audio_voice_t *v = &g_prg32_audio.voices[0];
    fprintf(text, "handle 0x%x: voice volume %u, pan %d (100 clamped), step 0x%x; channel 0 "
            "mix still %u/%d\n", (unsigned)h, v->volume, v->pan, (unsigned)v->step_fp,
            g_prg32_audio.channel_volume[0], g_prg32_audio.channel_pan[0]);
    if (v->volume != 50 || v->pan != 63 || v->step_fp != (2u << 16) ||
        g_prg32_audio.channel_volume[0] != 200 || g_prg32_audio.channel_pan[0] != -20) {
        fail("a handle call does not change its voice alone");
    }
    handle_expect(prg32_audio_voice_stop(h), 0, "stop");
    handle_expect(prg32_audio_voice_playing(h), 0, "playing after stop");
    int stale = prg32_audio_voice_stop(h) + prg32_audio_voice_release(h) +
                prg32_audio_voice_set_volume(h, 1) + prg32_audio_voice_set_pan(h, 1) +
                prg32_audio_voice_set_pitch(h, 1);
    int never = prg32_audio_voice_playing(0) + prg32_audio_voice_playing(-5) +
                prg32_audio_voice_playing(HANDLE(1, g_prg32_audio.max_voices));
    stale += prg32_audio_voice_stop(0) + prg32_audio_voice_stop(-1) +
             prg32_audio_voice_stop(HANDLE(1, 200));
    fprintf(text, "after stop: 8 calls return %d in all, the query %d; stale counted %u\n",
            stale, never, (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_STALE));
    if (stale != -8 || never != 0 || prg32_audio_loss_count(PRG32_AUDIO_LOSS_STALE) != 8) {
        fail("stale handles are not refused and counted");
    }
}

/* The case handles are for: the voice a sound played on now plays another. */
static uint8_t g_handle_click[200];

static void handle_reuse(FILE *text) {
    for (uint32_t i = 0; i < sizeof(g_handle_click); ++i) {
        g_handle_click[i] = (uint8_t)(128 + ((i & 8u) ? 90 : -90) * (int)(200u - i) / 200);
    }
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_register_sample(10, g_handle_click, sizeof(g_handle_click), 60, 0, 0, 0);
    int h = prg32_audio_play_sample_handle(10, 200, 1024, 0);
    render_frames(NULL, 441, 441); /* the click ends after 200 frames */
    int other = prg32_audio_play_sample(62, 150, 1024);
    int refused = prg32_audio_voice_stop(h);
    int still = g_prg32_audio.voices[0].active;
    prg32_audio_stop_channel(other);
    fprintf(text, "a click's handle 0x%x, then play_sample takes voice %d: voice_stop(handle) "
            "-> %d, the new sound plays on %d; stop_channel(%d), the legacy way, stops it: "
            "%d\n", (unsigned)h, other, refused, still, other,
            g_prg32_audio.voices[0].active);
    if (other != 0 || refused != -1 || still != 1 || g_prg32_audio.voices[0].active) {
        fail("a stale handle reaches the sound that took its voice");
    }

    /* The tracker takes the voice of an effect. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    h = prg32_audio_play_sample_handle(62, 200, 1024, 0);
    prg32_audio_register_track(0, k_mix_note_track, 2);
    prg32_audio_play_track(0);
    render_frames(NULL, 441, 441);
    uint8_t note_volume = g_prg32_audio.voices[0].volume;
    refused = prg32_audio_voice_set_volume(h, 10);
    fprintf(text, "the track's note takes voice 0 (overridden %u): voice_set_volume(effect's "
            "handle) -> %d, the note's volume stays %u\n",
            (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_OVERRIDDEN), refused,
            g_prg32_audio.voices[0].volume);
    if (refused != -1 || g_prg32_audio.voices[0].volume != note_volume) {
        fail("an effect's handle changes the note that took its voice");
    }

    /* A MOD takes the voice of an effect. */
    static modb_t m;
    const uint8_t order = 0;
    mod_samples_fill();
    modb_init(&m, 1, &order, 1);
    modb_sample(&m, 1, g_mod_square, 64, 0, 64, 0, 64);
    modb_cell(&m, 0, 0, 0, 1, k_mod_period[MOD_C2], 0x0, 0x00);
    engine_start(PRG32_AUDIO_MODE_MONO);
    h = prg32_audio_play_sample_handle(62, 200, 1024, 0);
    handle_expect(prg32_audio_mod_play(m.data, m.size, 0), 0, "mod_play");
    refused = prg32_audio_voice_set_volume(h, 10);
    fprintf(text, "a MOD takes voice 0: voice_set_volume(effect's handle) -> %d, the MOD "
            "voice's volume %u\n", refused, g_prg32_audio.voices[0].volume);
    if (refused != -1 || g_prg32_audio.voices[0].volume == 10) {
        fail("an effect's handle changes the MOD voice that took its voice");
    }
}

static const prg32_instrument_desc_t k_handle_pad = {
    PRG32_AUDIO_SYNTH_TRI(15, 0), 180, 0, 2, 10, 200, 60,
};

static void handle_notes(FILE *text) {
    engine_start(PRG32_AUDIO_MODE_MONO);
    int h = prg32_audio_note_handle(2, PRG32_DEFAULT_INSTRUMENT_ID, 60, 100, 50);
    handle_expect(h, HANDLE(1, 2), "note handle on channel 2");
    int32_t timer = g_prg32_audio.voices[2].duration_left_ms;
    render_frames(NULL, 1323, 441); /* 60 ms */
    fprintf(text, "note_handle(2, ..., 50 ms) -> 0x%x, timer %ld; 60 ms later playing %d\n",
            (unsigned)h, (long)timer, prg32_audio_voice_playing(h));
    if (timer != 50 || prg32_audio_voice_playing(h)) {
        fail("a timed note's handle does not end with its note");
    }

    /* Finding 3: prg32_audio_note with an unregistered instrument puts a
     * timer on the note already playing; note_handle does not. */
    prg32_audio_note_on(3, PRG32_DEFAULT_INSTRUMENT_ID, 64, 120);
    int r = prg32_audio_note_handle(3, 20, 64, 120, 50);
    render_frames(NULL, 4410, 441); /* 200 ms */
    int kept = g_prg32_audio.voices[3].active;
    prg32_audio_note(3, 20, 64, 120, 50);
    render_frames(NULL, 4410, 441);
    fprintf(text, "unregistered instrument on channel 3: note_handle -> %d, the playing note "
            "goes on %d; prg32_audio_note (finding 3) stops it 200 ms later: %d; dropped %u\n",
            r, kept, g_prg32_audio.voices[3].active,
            (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_DROPPED));
    if (r != -1 || kept != 1 || g_prg32_audio.voices[3].active ||
        prg32_audio_loss_count(PRG32_AUDIO_LOSS_DROPPED) != 2) {
        fail("note_handle sets a timer for a note that did not start");
    }

    /* A synth note: released, it plays its release out under its handle;
     * its pitch is the oscillator's. */
    prg32_audio_register_instrument(5, &k_handle_pad);
    int hs = prg32_audio_note_handle(4, 5, 60, 0, 0);
    uint8_t volume = g_prg32_audio.voices[4].volume;
    render_frames(NULL, 2205, 441);
    handle_expect(prg32_audio_voice_release(hs), 0, "release a synth note");
    uint32_t released_at = prg32_audio_clock_ms();
    int in_release = prg32_audio_voice_playing(hs);
    int pitch = prg32_audio_voice_set_pitch(hs, 2048);
    uint32_t ms = 0;
    while (prg32_audio_voice_playing(hs) && ms < 5000u) {
        render_frames(NULL, 22, 22);
        ms = prg32_audio_clock_ms() - released_at;
    }
    fprintf(text, "synth note_handle(4) volume %u (the instrument's); after release playing %d, "
            "set_pitch -> %d, silent %lu ms after the release (to the next millisecond); "
            "stale %u\n", volume, in_release, pitch, (unsigned long)ms,
            (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_STALE));
    if (volume != 180 || in_release != 1 || pitch != PRG32_AUDIO_VOICE_ERR_KIND ||
        prg32_audio_voice_playing(hs) || prg32_audio_loss_count(PRG32_AUDIO_LOSS_STALE) != 0) {
        fail("a synth note's handle does not follow its release");
    }
    hs = prg32_audio_note_handle(4, 5, 60, 0, 0);
    render_frames(NULL, 441, 441);
    handle_expect(prg32_audio_voice_stop(hs), 0, "stop a synth note");
    fprintf(text, "voice_stop of a synth note: playing %d at once (no release)\n",
            prg32_audio_voice_playing(hs));
    if (prg32_audio_voice_playing(hs) || g_prg32_audio.voices[4].active) {
        fail("voice_stop lets a synth note play its release");
    }

    /* Refused for the other bus's reserve. */
    engine_start(PRG32_AUDIO_MODE_MONO);
    handle_expect(prg32_audio_reserve_voices(PRG32_AUDIO_BUS_MUSIC, g_prg32_audio.max_voices),
                  0, "reserve every voice for the music");
    int a = prg32_audio_play_sample_handle(62, 100, 1024, 0);
    int b = prg32_audio_note_handle(0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 100, 0);
    fprintf(text, "every voice reserved for the music: play_sample_handle -> %d, note_handle "
            "-> %d (reserved %u)\n", a, b,
            (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED));
    if (a != -2 || b != -2 || prg32_audio_loss_count(PRG32_AUDIO_LOSS_RESERVED) != 2) {
        fail("a start refused for a reserve does not return -2");
    }
}

/* Generations: every start advances them, 0 is skipped at the wrap, and a
 * cartridge load keeps them, so an old handle never names a new sound. */
static void handle_generations(FILE *text) {
    engine_start(PRG32_AUDIO_MODE_MONO);
    int h = 0;
    for (int i = 0; i < 1000; ++i) {
        h = prg32_audio_note_handle(0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 100, 0);
    }
    handle_expect(h, HANDLE(1000, 0), "the 1000th start of voice 0");
    g_prg32_audio.voices[0].generation = PRG32_AUDIO_VOICE_GENERATION_MASK - 1u;
    int top = prg32_audio_note_handle(0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 100, 0);
    int wrapped = prg32_audio_note_handle(0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 100, 0);
    fprintf(text, "voice 0: start 1000 -> 0x%x; the last generation -> 0x%x, the next -> 0x%x "
            "(0 skipped), the older now playing %d\n", (unsigned)h, (unsigned)top,
            (unsigned)wrapped, prg32_audio_voice_playing(top));
    if (top != HANDLE(PRG32_AUDIO_VOICE_GENERATION_MASK, 0) || top <= 0 ||
        wrapped != HANDLE(1, 0) || prg32_audio_voice_playing(top)) {
        fail("voice generations do not wrap as specified");
    }
    int before = prg32_audio_note_handle(1, PRG32_DEFAULT_INSTRUMENT_ID, 62, 100, 0);
    prg32_audio_clear_assets(); /* a cartridge load */
    int after = prg32_audio_note_handle(1, PRG32_DEFAULT_INSTRUMENT_ID, 62, 100, 0);
    fprintf(text, "a cartridge load between two starts of voice 1: 0x%x then 0x%x; the first "
            "playing %d\n", (unsigned)before, (unsigned)after,
            prg32_audio_voice_playing(before));
    if (after != HANDLE(2, 1) || prg32_audio_voice_playing(before)) {
        fail("a cartridge load gives old handles back to new sounds");
    }
}

/* Sample lifetime: once release_sample or a re-registration returns, the
 * engine never reads the old memory. Each check renders the same calls
 * twice, the second time scribbling over the old memory: the PCM must not
 * change. */
static uint8_t g_rel_a[256];
static uint8_t g_rel_b[256];

static void rel_fill(void) {
    for (uint32_t i = 0; i < 256u; ++i) {
        g_rel_a[i] = (uint8_t)(i < 128u ? i * 2u : 511u - i * 2u);
        g_rel_b[i] = (uint8_t)(128 + ((i & 32u) ? 70 : -70));
    }
}

static void rel_scribble(uint8_t *bytes) {
    uint32_t seed = 0x2545f491u;
    for (uint32_t i = 0; i < 256u; ++i) {
        seed = seed * 1664525u + 1013904223u;
        bytes[i] = (uint8_t)(seed >> 24);
    }
}

static void handle_release_sample(FILE *text) {
    static const prg32_instrument_desc_t uses5 = {5, 200, 0, 0, 0, 255, 0};
    int stopped[2] = {0, 0};
    for (int scribble = 0; scribble < 2; ++scribble) {
        rel_fill();
        engine_start(PRG32_AUDIO_MODE_STEREO);
        prg32_audio_register_sample(5, g_rel_a, 256, 60, PRG32_AUDIO_SAMPLE_LOOP, 0, 256);
        prg32_audio_register_instrument(6, &uses5);
        prg32_audio_register_instrument(5, &k_handle_pad);
        prg32_audio_play_sample(5, 180, 1024);
        prg32_audio_play_sample_pan(5, 150, 1536, 30);
        prg32_audio_note_on(2, PRG32_DEFAULT_INSTRUMENT_ID, 67, 140);
        prg32_audio_note_on(3, 5, 55, 160);
        render_frames(NULL, 441, 441);
        stopped[scribble] = prg32_audio_release_sample(5);
        if (g_prg32_audio.voices[0].active || g_prg32_audio.voices[1].active) {
            fail("release_sample leaves the sample's voices playing");
        }
        if (scribble) {
            rel_scribble(g_rel_a);
        }
        prg32_audio_note_on(4, 6, 60, 200);
        prg32_audio_play_sample_at(prg32_audio_clock_ms() + 5u, 5, 100, 1024, 0);
        render_frames(scribble ? g_mix_b : g_mix_a, MIX_FRAMES, 441);
    }
    uint64_t differ = pcm_differ(g_mix_a, g_mix_b, MIX_FRAMES * 2u);
    fprintf(text, "release_sample(5) with two voices on it -> %d and %d; voices 2 (sample 62) "
            "and 3 (synth) play on %d %d; then a note and a scheduled play of it dropped %u; "
            "the old memory scribbled over changes %llu samples\n", stopped[0], stopped[1],
            g_prg32_audio.voices[2].active, g_prg32_audio.voices[3].active,
            (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_DROPPED),
            (unsigned long long)differ);
    if (stopped[0] != 2 || stopped[1] != 2 || !g_prg32_audio.voices[2].active ||
        !g_prg32_audio.voices[3].active || g_prg32_audio.samples[5].present ||
        prg32_audio_loss_count(PRG32_AUDIO_LOSS_DROPPED) != 2 || differ != 0) {
        fail("release_sample does not end the sample's use");
    }
    int past = prg32_audio_release_sample(PRG32_AUDIO_MAX_SAMPLES);
    int unused = prg32_audio_release_sample(7);
    fprintf(text, "release_sample(%u) -> %d; of a sample never registered -> %d\n",
            (unsigned)PRG32_AUDIO_MAX_SAMPLES, past, unused);
    if (past != -1 || unused != 0) {
        fail("release_sample's edges");
    }

    /* Registering a sample again while it plays: the voice plays the new
     * memory from the next frame, and the old one is never read again. */
    for (int scribble = 0; scribble < 2; ++scribble) {
        rel_fill();
        engine_start(PRG32_AUDIO_MODE_STEREO);
        prg32_audio_register_sample(5, g_rel_a, 256, 60, PRG32_AUDIO_SAMPLE_LOOP, 0, 256);
        prg32_audio_play_sample_pan(5, 180, 1280, -30);
        render_frames(NULL, 441, 441);
        prg32_audio_register_sample(5, g_rel_b, 256, 60, PRG32_AUDIO_SAMPLE_LOOP, 64, 192);
        if (scribble) {
            rel_scribble(g_rel_a);
        }
        render_frames(scribble ? g_mix_b : g_mix_a, MIX_FRAMES, 441);
    }
    differ = pcm_differ(g_mix_a, g_mix_b, MIX_FRAMES * 2u);
    fprintf(text, "sample 5 registered again while it plays: the old memory scribbled over "
            "changes %llu samples; the voice still plays %d\n", (unsigned long long)differ,
            g_prg32_audio.voices[0].active);
    if (differ != 0 || !g_prg32_audio.voices[0].active) {
        fail("a re-registered sample is still read from its old memory");
    }
}

/* The MOD player reads its order table at every row: an entry past the
 * patterns parse() found means the cartridge overwrote its module while it
 * played. The module stops instead of reading past its end. */
static void handle_mod_orders(FILE *text) {
    static modb_t m;
    const uint8_t orders[2] = {0, 1};
    mod_samples_fill();
    uint32_t position[2] = {0, 0};
    int active[2] = {0, 0};
    for (int overwrite = 0; overwrite < 2; ++overwrite) {
        modb_init(&m, 2, orders, 2);
        modb_sample(&m, 1, g_mod_square, 64, 0, 64, 0, 64);
        modb_cell(&m, 0, 0, 0, 1, k_mod_period[MOD_C2], 0xD, 0x00);
        modb_cell(&m, 1, 0, 0, 1, k_mod_period[MOD_C3], 0x0, 0x00);
        engine_start(PRG32_AUDIO_MODE_MONO);
        handle_expect(prg32_audio_mod_play(m.data, m.size, PRG32_AUDIO_MOD_LOOP), 0, "mod_play");
        if (overwrite) {
            m.data[953] = 100; /* order 1 now names pattern 100 of 2 */
        }
        render_frames(NULL, MIX_FRAMES, 441);
        position[overwrite] = prg32_audio_mod_position();
        active[overwrite] = g_prg32_audio.voices[0].active;
    }
    fprintf(text, "MOD after 1 s: position 0x%x, voice 0 %d; with order 1 overwritten to "
            "pattern 100 of 2 while it plays: position 0x%x, voice 0 %d\n",
            (unsigned)position[0], active[0], (unsigned)position[1], active[1]);
    if (position[0] == PRG32_AUDIO_MOD_STOPPED || !active[0] ||
        position[1] != PRG32_AUDIO_MOD_STOPPED || active[1]) {
        fail("a MOD reads a pattern past its end");
    }
}

/* Unload: prg32_audio_stop_all, which the firmware called at an unload,
 * leaves a track running (a cartridge's stop_all keeps that legacy
 * behaviour); prg32_audio_clear_assets, which it calls now, stops
 * everything. */
/* A delta is the wait after its event: the note sounds from 0 to 500 ms, then
 * from 1000 to 1500 ms, and so on. */
static const prg32_audio_event_t k_handle_loop_track[] = {
    {4, PRG32_AUDIO_CMD_NOTE_ON, 0, 60},
    {4, PRG32_AUDIO_CMD_NOTE_OFF, 0, 0},
    {0, PRG32_AUDIO_CMD_JUMP, 0, 0},
};

static void handle_unload(FILE *text) {
    engine_start(PRG32_AUDIO_MODE_MONO);
    prg32_audio_register_track(0, k_handle_loop_track, 3);
    prg32_audio_play_track(0);
    render_frames(NULL, 441, 441);
    prg32_audio_stop_all();
    render_frames(NULL, 26460, 441); /* 1.2 s: the track's next NOTE_ON is at 1 s */
    int tracker = g_prg32_audio.tracker.active;
    int sounding = g_prg32_audio.voices[0].active;
    prg32_audio_note_at(prg32_audio_clock_ms() + 50u, 1, 0, 70, 100, 0);
    prg32_audio_clear_assets();
    render_frames(NULL, 4410, 441);
    uint8_t playing = 0;
    for (uint8_t i = 0; i < g_prg32_audio.max_voices; ++i) {
        playing += g_prg32_audio.voices[i].active;
    }
    fprintf(text, "a looped track: 1.2 s after stop_all the track runs %d, voice 0 sounds %d; "
            "200 ms after clear_assets: track %d, voices %u, queued %u, MOD %d\n", tracker,
            sounding, g_prg32_audio.tracker.active, playing,
            (unsigned)g_prg32_audio.scheduled_count, g_prg32_audio.mod.active);
    if (tracker != 1 || sounding != 1 || g_prg32_audio.tracker.active || playing != 0 ||
        g_prg32_audio.scheduled_count != 0) {
        fail("clear_assets leaves something of the cartridge playing");
    }
}

/* PCM of handle calls between buffers, over a track on the music bus. */
static void handle_pcm(const char *dir, FILE *text, prg32_audio_mode_t mode,
                       const char *mode_name) {
    static int16_t out[MIX_FRAMES * 2];
    size_t channels = mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
    static const prg32_instrument_desc_t pluck = {
        PRG32_AUDIO_SYNTH_PULSE(6, 11, 1), 190, -10, 1, 30, 120, 25,
    };
    engine_start(mode);
    prg32_audio_register_instrument(1, &pluck); /* the track's channel 1 */
    prg32_audio_register_instrument(5, &k_handle_pad);
    prg32_audio_register_track(0, k_mix_pattern_track, 7);
    prg32_audio_play_track(0);
    render_frames(out, 441, 441);
    int h1 = prg32_audio_play_sample_handle(62, 180, 1024, -40);
    int h2 = prg32_audio_note_handle(5, 5, 72, 160, 600);
    int h3 = prg32_audio_play_sample_handle(62, 120, 1536, 40);
    int results = 0;
    for (size_t k = 1; k < MIX_FRAMES / 441u; ++k) {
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
        render_frames(&out[k * 441u * channels], 441, 441);
    }
    FILE *pcm = open_out(dir, "handles", mode_name);
    write_pcm(pcm, out, MIX_FRAMES * channels);
    fclose(pcm);
    fprintf(text, "%s: handles 0x%x 0x%x 0x%x; the seven calls return %d in all (one stale), "
            "stale %u\n", mode_name, (unsigned)h1, (unsigned)h2, (unsigned)h3, results,
            (unsigned)prg32_audio_loss_count(PRG32_AUDIO_LOSS_STALE));
    if (h1 <= 0 || h2 <= 0 || h3 <= 0 || results != -1 ||
        prg32_audio_loss_count(PRG32_AUDIO_LOSS_STALE) != 1) {
        fail("the handle pattern's calls returned the wrong results");
    }
}

static void scenario_handle_checks(const char *dir) {
    FILE *text = open_text(dir, "audio_handles.txt");
    handle_basics(text);
    handle_reuse(text);
    handle_notes(text);
    handle_generations(text);
    handle_release_sample(text);
    handle_mod_orders(text);
    handle_unload(text);
    handle_pcm(dir, text, PRG32_AUDIO_MODE_MONO, "mono");
    handle_pcm(dir, text, PRG32_AUDIO_MODE_STEREO, "stereo");
    fclose(text);
}

int main(int argc, char **argv) {
    if (argc < 2 || (argc % 2) != 0) {
        fprintf(stderr, "usage: %s <out_dir> [<name> <block>]...\n", argv[0]);
        return 1;
    }
    const char *dir = argv[1];
    g_log = open_text(dir, "audio_engine.txt");
    scenario_default_notes(dir, PRG32_AUDIO_MODE_MONO, "mono");
    scenario_default_notes(dir, PRG32_AUDIO_MODE_STEREO, "stereo");
    scenario_samples(dir, PRG32_AUDIO_MODE_MONO, "mono");
    scenario_samples(dir, PRG32_AUDIO_MODE_STEREO, "stereo");
    scenario_synth(dir, PRG32_AUDIO_MODE_MONO, "mono");
    scenario_synth(dir, PRG32_AUDIO_MODE_STEREO, "stereo");
    scenario_voices(dir, PRG32_AUDIO_MODE_MONO, "mono");
    scenario_voices(dir, PRG32_AUDIO_MODE_STEREO, "stereo");
    scenario_tracker(dir, PRG32_AUDIO_MODE_MONO, "mono");
    scenario_tracker(dir, PRG32_AUDIO_MODE_STEREO, "stereo");
    scenario_sample_edges(dir, PRG32_AUDIO_MODE_MONO, "mono");
    scenario_sample_edges(dir, PRG32_AUDIO_MODE_STEREO, "stereo");
    pcm16_fill();
    scenario_pcm16_checks(dir);
    scenario_buses_checks(dir);
    scenario_schedule_checks(dir);
    scenario_reserve_checks(dir);
    scenario_mod_checks(dir);
    scenario_mod_ext_checks(dir);
    scenario_long_checks(dir);
    scenario_mix_checks(dir);
    scenario_handle_checks(dir);
    for (int i = 2; i + 1 < argc; i += 2) {
        size_t size = 0;
        uint8_t *block = read_file(argv[i + 1], &size);
        scenario_block(dir, argv[i], block, size, PRG32_AUDIO_MODE_MONO, "mono");
        scenario_block(dir, argv[i], block, size, PRG32_AUDIO_MODE_STEREO, "stereo");
        scenario_block_validation(argv[i], block, size);
        if (i == 2) {
            scenario_clock(dir, argv[i], block, size);
#if CONFIG_PRG32_AUDIO_MAX_VOICES >= 32
            scenario_voices32(dir, block, size);
#endif
        }
        free(block);
    }
    fclose(g_log);
    return 0;
}
