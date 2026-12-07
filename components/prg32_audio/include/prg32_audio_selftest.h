#pragma once

/*
 * Audio self-test (Phase D increments 15 and 16): the engine renders a fixed
 * set of scenarios, and whoever listens hashes or stores the PCM. The host
 * golden harness (tests/golden/harness_audio.c) writes the same scenarios to
 * the files whose SHA-256 tests/golden/vectors.json records, and the firmware
 * hashes them on the board, so a board, QEMU, and the host can be compared
 * number for number. See docs/software/audio_engine.md#board-pcm-self-test.
 *
 * Not part of the cartridge ABI.
 */

#include <stddef.h>
#include <stdint.h>

#include "prg32_audio.h"
#include "sdkconfig.h" /* CONFIG_PRG32_AUDIO_MAX_VOICES */

#ifdef __cplusplus
extern "C" {
#endif

/* Every scenario runs at the engine rate with 8 voices and master volume 96:
 * the golden reference configuration (docs/software/golden_vectors.md), the
 * same on a firmware built for 32 voices. Only `voices32` uses 32. */
#define PRG32_AUDIO_SELFTEST_VOICES 8u
#define PRG32_AUDIO_SELFTEST_MASTER_VOLUME 96u
/* The scenarios time their calls in buffers of 441 frames (20 ms on the
 * logical clock, the QEMU cadence the golden vectors were recorded with),
 * whatever buffer the target's audio task uses (128 frames on the boards).
 * Three scenarios keep the boards' own cadence: `bachdemo_c6_cadence` renders
 * 128-frame blocks, and the two `bachdemo_p4_*` scenarios go through the
 * output stage 128 output frames at a time. */
#define PRG32_AUDIO_SELFTEST_FRAMES 441u

/* The scenarios: 17 rendered in mono and then in stereo (`modfunk` since
 * increment 19), 3 in mono only, and on a 32-voice build (the ESP32-P4)
 * `voices32` in mono and stereo. */
#if defined(CONFIG_PRG32_AUDIO_MAX_VOICES) && CONFIG_PRG32_AUDIO_MAX_VOICES >= 32
#define PRG32_AUDIO_SELFTEST_SCENARIOS 21u
#define PRG32_AUDIO_SELFTEST_OUTPUTS 39u
#else
#define PRG32_AUDIO_SELFTEST_SCENARIOS 20u
#define PRG32_AUDIO_SELFTEST_OUTPUTS 37u
#endif

/* Results. */
#define PRG32_AUDIO_SELFTEST_OK 0
#define PRG32_AUDIO_SELFTEST_ERR_NOT_READY (-1) /* audio not initialized */
#define PRG32_AUDIO_SELFTEST_ERR_MEMORY (-2)    /* no room for a buffer or the state copy */
#define PRG32_AUDIO_SELFTEST_ERR_BUSY (-3)      /* the audio task did not pause */
#define PRG32_AUDIO_SELFTEST_ERR_DATA (-4)      /* a scenario's data is missing */
#define PRG32_AUDIO_SELFTEST_ERR_CHECK (-5)     /* an engine call returned another result */
#define PRG32_AUDIO_SELFTEST_ERR_SCENARIO (-6)  /* no such scenario or mode */

/* The data some scenarios play, which the self-test does not build itself:
 * the AUD0 blocks of the Bach demo and Blackjack cartridges, packed by
 * tools/prg32audio_pack.py, and the three MOD songs the golden harness builds
 * byte by byte. The harness passes its own copies; the firmware passes the
 * copies in components/prg32_audio/selftest/ (audio_selftest_data.c), whose
 * SHA-256 tests/golden/vectors.json records. */
typedef enum {
    PRG32_AUDIO_SELFTEST_DATA_BACHDEMO = 0, /* vector aud0_bachdemo.bin */
    PRG32_AUDIO_SELFTEST_DATA_BLACKJACK,    /* vector aud0_blackjack.bin */
    PRG32_AUDIO_SELFTEST_DATA_MOD_DEMO,     /* vector audio_mod_demo.mod */
    PRG32_AUDIO_SELFTEST_DATA_MOD8,         /* vector audio_mod8_song.mod */
    PRG32_AUDIO_SELFTEST_DATA_MOD_FUNK,     /* vector audio_modfunk_song.mod */
    PRG32_AUDIO_SELFTEST_DATA_COUNT,
} prg32_audio_selftest_data_id_t;

typedef struct {
    const uint8_t *bytes;
    size_t size;
} prg32_audio_selftest_blob_t;

typedef struct {
    prg32_audio_selftest_blob_t blobs[PRG32_AUDIO_SELFTEST_DATA_COUNT];
} prg32_audio_selftest_data_t;

/* Where the PCM goes. begin() opens output `name`_`mode`: `name` is the
 * scenario ("default_notes"), and the output's golden file is
 * audio_<name>_mono.pcm or audio_<name>_stereo.pcm. pcm() receives the
 * output's samples (interleaved left/right in stereo) as they are rendered,
 * at most PRG32_AUDIO_SELFTEST_FRAMES frames at a time; end() closes the
 * output. log(), optional, receives the text trace the host harness writes
 * (audio_engine.txt and the text file of each increment's checks); the
 * firmware leaves it NULL. */
typedef struct {
    void *ctx;
    void (*begin)(void *ctx, const char *name, prg32_audio_mode_t mode);
    void (*pcm)(void *ctx, const int16_t *samples, size_t count);
    void (*end)(void *ctx);
    void (*log)(void *ctx, const char *text);
} prg32_audio_selftest_sink_t;

/* The scenarios, in the order prg32_audio_selftest_render() runs them. */
unsigned prg32_audio_selftest_count(void);
const char *prg32_audio_selftest_name(unsigned index);
/* The scenario's index, or -1 when there is none of that name. */
int prg32_audio_selftest_find(const char *name);
/* Nonzero when the scenario has an output in that mode (three are mono only). */
int prg32_audio_selftest_has_mode(unsigned index, prg32_audio_mode_t mode);

/* Render one scenario in one mode into `sink`, calling prg32_audio_render()
 * with at most `piece_frames` frames (1 to PRG32_AUDIO_SELFTEST_FRAMES; the
 * golden vectors use PRG32_AUDIO_SELFTEST_FRAMES) except in the three
 * scenarios that keep the boards' cadence. The harness renders some
 * scenarios at other piece sizes to check that the PCM does not depend on
 * them. Platform-independent: it resets the engine state and leaves it in the
 * scenario's final state, so the caller saves and restores whatever ran
 * before. Returns PRG32_AUDIO_SELFTEST_OK or an error above. */
int prg32_audio_selftest_render_one(const prg32_audio_selftest_sink_t *sink,
                                    const prg32_audio_selftest_data_t *data,
                                    unsigned index, prg32_audio_mode_t mode,
                                    uint32_t piece_frames);

/* Render every scenario, each in mono and then (if it has one) in stereo, at
 * PRG32_AUDIO_SELFTEST_FRAMES. Stops at the first error and returns it. */
int prg32_audio_selftest_render(const prg32_audio_selftest_sink_t *sink,
                                const prg32_audio_selftest_data_t *data);

/* The 64-sample 16-bit ramp (little-endian, both limits reached) that the
 * 16-bit, bus, schedule, and reserve scenarios play; the harness's own checks
 * use the same bytes. */
const uint8_t *prg32_audio_selftest_pcm16_ramp(void);

/* The firmware's run (audio.c): pause the audio task (it plays silence
 * meanwhile), keep every other caller of the engine waiting, save the engine
 * state, render every scenario into `sink` with the built-in data
 * (prg32_audio_selftest_builtin_data()), restore the state, and let sound go
 * on where it stopped. Takes about as long as the scenarios last on that CPU
 * (seconds); the caller must not hold the engine lock. Returns a
 * PRG32_AUDIO_SELFTEST_* result. */
int prg32_audio_selftest_run(const prg32_audio_selftest_sink_t *sink);

/* The firmware's copies of the data (audio_selftest_data.c, from
 * components/prg32_audio/selftest/). */
const prg32_audio_selftest_data_t *prg32_audio_selftest_builtin_data(void);

#ifdef __cplusplus
}
#endif
