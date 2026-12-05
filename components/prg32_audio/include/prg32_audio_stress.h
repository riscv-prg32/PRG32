#pragma once

/*
 * Audio stress test (Phase D increment 17): a firmware task drives the engine
 * as hard as a cartridge could for a set time (every voice busy, the
 * scheduled-call queue kept full, the MOD player at its channel count, buses,
 * mix modes, and handles changing every tick) while the audio task keeps
 * playing, and records what that cost: underruns, the longest buffer, the
 * audio task's CPU share and stack, and the heap. The firmware reports the
 * numbers; the limits are the host's (prg32/esp32c6/audio_stress_esp32c6.py). See
 * docs/software/audio_engine.md#board-stress-test.
 *
 * Not part of the cartridge ABI.
 */

#include <stdbool.h>
#include <stdint.h>

#include "prg32_audio_stats.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Run length in seconds, and the default when a request gives none. */
#define PRG32_AUDIO_STRESS_MIN_SECONDS 1u
#define PRG32_AUDIO_STRESS_MAX_SECONDS 600u
#define PRG32_AUDIO_STRESS_DEFAULT_SECONDS 60u
/* The driver's period: one round of engine calls every this many
 * milliseconds (two FreeRTOS ticks at 100 Hz, about one cartridge frame at
 * 50 frames per second). */
#define PRG32_AUDIO_STRESS_TICK_MS 20u
/* Each workload lasts this long, then the next one starts: mod, synth, pcm16,
 * mod, ... */
#define PRG32_AUDIO_STRESS_PHASE_MS 5000u

typedef enum {
    PRG32_AUDIO_STRESS_IDLE = 0, /* no run since boot */
    PRG32_AUDIO_STRESS_RUNNING,
    PRG32_AUDIO_STRESS_DONE,     /* ran for the whole time; state restored */
    PRG32_AUDIO_STRESS_STOPPED,  /* stopped early on request; state restored */
    PRG32_AUDIO_STRESS_ABORTED,  /* a cartridge was loaded meanwhile */
    PRG32_AUDIO_STRESS_FAILED,   /* did not start the workload (memory, data) */
} prg32_audio_stress_state_t;

/* Results of prg32_audio_stress_start(). */
#define PRG32_AUDIO_STRESS_OK 0
#define PRG32_AUDIO_STRESS_ERR_NOT_READY (-1) /* audio not initialized */
#define PRG32_AUDIO_STRESS_ERR_BUSY (-2)      /* a run or the self-test is active */
#define PRG32_AUDIO_STRESS_ERR_SECONDS (-3)   /* outside 1..600 */
#define PRG32_AUDIO_STRESS_ERR_MEMORY (-4)    /* no room for the task or the state copy */

typedef struct {
    prg32_audio_stress_state_t state;
    uint32_t run;            /* 1 for the first run since boot, then 2, ... */
    uint32_t seconds;        /* requested */
    uint32_t elapsed_us;     /* since the workload started (so far, or in all) */
    uint32_t ticks;          /* rounds of engine calls */
    uint32_t calls;          /* engine calls the driver made */
    uint32_t mod_restarts;   /* times the MOD was found stopped and restarted */
    uint32_t heap_before;    /* free heap once the run's own memory was taken */
    uint32_t heap_after;     /* the same, after the state came back (0 until then) */
    uint32_t heap_min;       /* least free heap the driver saw during the run */
    uint32_t driver_stack_free; /* least stack the driver task had left, bytes */
    uint32_t audio_stack_free;  /* least stack the audio task has had left, bytes */
    uint32_t render_window_max_us; /* longest buffer during the run (0 on QEMU) */
    /* The output: frames per buffer, and the I2S DMA buffers that absorb a
     * late one (0 on QEMU, which has no DMA queue). */
    uint32_t buffer_frames;
    uint32_t queue_buffers;
    prg32_audio_stats_t before; /* engine counters when the workload started */
    prg32_audio_stats_t now;    /* the same at the end, or now while running */
} prg32_audio_stress_status_t;

/* Start a run of `seconds` in a task of its own and return at once. Saves the
 * engine state first and puts it back at the end, so the menu sounds as it
 * did. The caller refuses while a cartridge runs (prg32_audio_stress_report.c). */
int prg32_audio_stress_start(uint32_t seconds);
/* Ask the running test to end early; it restores the state and reports
 * PRG32_AUDIO_STRESS_STOPPED within one tick. Does nothing when none runs. */
void prg32_audio_stress_stop(void);
/* End a run at once without restoring the state, and wait (at most about a
 * second) for its task to exit: a cartridge is being loaded, and the loader
 * clears the engine's assets right after. */
void prg32_audio_stress_abort(void);
bool prg32_audio_stress_running(void);
void prg32_audio_stress_get(prg32_audio_stress_status_t *status);

#ifdef __cplusplus
}
#endif
