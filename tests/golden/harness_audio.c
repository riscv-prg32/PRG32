/* Golden audio vectors: renders the real firmware audio engine on a host.
 *
 * Compiled with components/prg32_audio/{audio_mixer,audio_synth,audio_assets,
 * audio_tracker}.c and the stub headers in tests/golden/stubs/. Every scenario
 * advances the engine exactly as the QEMU audio task does in
 * mix_and_send_buffer() (components/prg32_audio/audio.c): tracker step and
 * voice step by one buffer time (20 ms), then mix 441 frames at 22050 Hz.
 * That cadence has no wall clock in it, so the PCM is deterministic.
 *
 * Usage: harness_audio <out_dir> [<name> <AUD0 block file>]...
 * Writes <out_dir>/audio_<scenario>.pcm (little-endian int16, interleaved
 * left/right for stereo). tests/golden/golden.py hashes the files. */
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
#define GOLDEN_BUFFER_MS (PRG32_AUDIO_MIX_FRAMES * 1000u / CONFIG_PRG32_AUDIO_SAMPLE_RATE)

static void engine_start(prg32_audio_mode_t mode) {
    prg32_audio_config_t config = {
        .sample_rate = CONFIG_PRG32_AUDIO_SAMPLE_RATE,
        .mode = mode,
        .max_voices = CONFIG_PRG32_AUDIO_MAX_VOICES,
        .gpio_bclk = -1,
        .gpio_lrclk = -1,
        .gpio_data = -1,
        .gpio_sd = -1,
    };
    prg32_audio_engine_reset(&config, GOLDEN_MASTER_VOLUME);
    g_prg32_audio.initialized = true;
    prg32_audio_restore_defaults();
}

static void render(FILE *out, prg32_audio_mode_t mode, unsigned buffers) {
    static int16_t buffer[PRG32_AUDIO_MIX_FRAMES * 2];
    size_t channels = mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
    for (unsigned i = 0; i < buffers; ++i) {
        prg32_audio_tracker_step(GOLDEN_BUFFER_MS);
        prg32_audio_voices_step(GOLDEN_BUFFER_MS);
        if (mode == PRG32_AUDIO_MODE_STEREO) {
            prg32_audio_mix_stereo(buffer, PRG32_AUDIO_MIX_FRAMES);
        } else {
            prg32_audio_mix_mono(buffer, PRG32_AUDIO_MIX_FRAMES);
        }
        for (size_t s = 0; s < PRG32_AUDIO_MIX_FRAMES * channels; ++s) {
            uint16_t v = (uint16_t)buffer[s];
            fputc(v & 0xff, out);
            fputc(v >> 8, out);
        }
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

int main(int argc, char **argv) {
    if (argc < 2 || (argc % 2) != 0) {
        fprintf(stderr, "usage: %s <out_dir> [<name> <block>]...\n", argv[0]);
        return 1;
    }
    const char *dir = argv[1];
    scenario_default_notes(dir, PRG32_AUDIO_MODE_MONO, "mono");
    scenario_default_notes(dir, PRG32_AUDIO_MODE_STEREO, "stereo");
    scenario_samples(dir, PRG32_AUDIO_MODE_MONO, "mono");
    scenario_samples(dir, PRG32_AUDIO_MODE_STEREO, "stereo");
    for (int i = 2; i + 1 < argc; i += 2) {
        size_t size = 0;
        uint8_t *block = read_file(argv[i + 1], &size);
        scenario_block(dir, argv[i], block, size, PRG32_AUDIO_MODE_MONO, "mono");
        scenario_block(dir, argv[i], block, size, PRG32_AUDIO_MODE_STEREO, "stereo");
        free(block);
    }
    return 0;
}
