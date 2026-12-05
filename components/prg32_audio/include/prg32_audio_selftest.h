#pragma once

/*
 * Audio self-test (Phase D increment 15): the engine renders a fixed set of
 * scenarios, and whoever listens hashes or stores the PCM. The host golden
 * harness (tests/golden/harness_audio.c) writes the same scenarios to the
 * files whose SHA-256 tests/golden/vectors.json records, and the firmware
 * hashes them on the board, so a board, QEMU, and the host can be compared
 * number for number. See docs/software/audio_engine.md#board-pcm-self-test.
 *
 * Not part of the cartridge ABI.
 */

#include <stddef.h>
#include <stdint.h>

#include "prg32_audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Every scenario runs at the engine rate with 8 voices and master volume 96:
 * the golden reference configuration (docs/software/golden_vectors.md), the
 * same on a firmware built for 32 voices. */
#define PRG32_AUDIO_SELFTEST_VOICES 8u
#define PRG32_AUDIO_SELFTEST_MASTER_VOLUME 96u
/* The scenarios time their calls in buffers of 441 frames (20 ms on the
 * logical clock, the QEMU cadence the golden vectors were recorded with),
 * whatever buffer the target's audio task uses (128 frames on the boards). */
#define PRG32_AUDIO_SELFTEST_FRAMES 441u
/* Six scenarios, each rendered in mono and then in stereo. */
#define PRG32_AUDIO_SELFTEST_SCENARIOS 6u
#define PRG32_AUDIO_SELFTEST_OUTPUTS (PRG32_AUDIO_SELFTEST_SCENARIOS * 2u)

/* prg32_audio_selftest_run() results. */
#define PRG32_AUDIO_SELFTEST_OK 0
#define PRG32_AUDIO_SELFTEST_ERR_NOT_READY (-1) /* audio not initialized */
#define PRG32_AUDIO_SELFTEST_ERR_MEMORY (-2)    /* no room for the state copy */
#define PRG32_AUDIO_SELFTEST_ERR_BUSY (-3)      /* the audio task did not pause */

/* Where the PCM goes. begin() opens output `name`_`mode`: `name` is the
 * scenario ("default_notes"), and the output's golden file is
 * audio_<name>_mono.pcm or audio_<name>_stereo.pcm. pcm() receives the
 * output's samples (interleaved left/right in stereo) one
 * PRG32_AUDIO_SELFTEST_FRAMES buffer at a time, end() closes the output.
 * log(), optional, receives the text trace the host harness writes to
 * audio_engine.txt (mono outputs only); the firmware leaves it NULL. */
typedef struct {
    void *ctx;
    void (*begin)(void *ctx, const char *name, prg32_audio_mode_t mode);
    void (*pcm)(void *ctx, const int16_t *samples, size_t count);
    void (*end)(void *ctx);
    void (*log)(void *ctx, const char *text);
} prg32_audio_selftest_sink_t;

/* Render every scenario into `sink`, in order: each scenario in mono, then in
 * stereo. Platform-independent: it resets the engine state for each output
 * and leaves it in the last scenario's state, so the caller saves and
 * restores whatever ran before. Returns PRG32_AUDIO_SELFTEST_OK, or
 * PRG32_AUDIO_SELFTEST_ERR_MEMORY when the render buffer cannot be
 * allocated. */
int prg32_audio_selftest_render(const prg32_audio_selftest_sink_t *sink);

/* The firmware's run (audio.c): pause the audio task (it plays silence
 * meanwhile), keep every other caller of the engine waiting, save the engine
 * state, render every scenario into `sink`, restore the state, and let sound
 * go on where it stopped. Takes about as long as the scenarios last on that
 * CPU (seconds); the caller must not hold the engine lock. Returns a
 * PRG32_AUDIO_SELFTEST_* result. */
int prg32_audio_selftest_run(const prg32_audio_selftest_sink_t *sink);

#ifdef __cplusplus
}
#endif
