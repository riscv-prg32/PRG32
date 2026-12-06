#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The one logical sample rate of the engine (Phase D increment 2): mixing,
 * synthesis, envelopes, and the logical audio clock run at this rate on every
 * target. CONFIG_PRG32_AUDIO_SAMPLE_RATE is the physical output rate; when it
 * differs, the output stage resamples (docs/software/audio_engine.md#output-stage). */
#define PRG32_AUDIO_ENGINE_RATE 22050u

/*
 * Audio output counters for the firmware's diagnostics (/api/runtime). Not part
 * of the cartridge ABI. See docs/software/audio_engine.md#output-stage.
 */
typedef struct {
    uint32_t engine_rate;     /* logical rate the engine renders at */
    uint32_t output_rate;     /* physical rate (I2S, or QEMU's player) */
    bool running;             /* the audio task feeds an output */
    uint64_t engine_frames;   /* engine frames rendered since prg32_audio_init */
    uint32_t output_buffers;  /* buffers handed to I2S since it started (0 on QEMU) */
    /* DMA buffers the I2S peripheral had to play again because no new buffer
     * was queued in time, counted from the first buffer written (0 on QEMU,
     * which has no DMA). Each one is heard as a repeated fragment or a buzz. */
    uint32_t underruns;
    /* Lost voices since the running cartridge was loaded (Phase D increment 6,
     * the PRG32_AUDIO_LOSS_* counters of prg32_audio.h): voices taken because
     * every voice was busy, sounding voices cut by the other bus, and notes or
     * samples that did not start. */
    uint32_t voices_stolen;
    uint32_t voices_overridden;
    uint32_t notes_dropped;
    /* Scheduled calls (increment 7) queued after their millisecond had begun,
     * and refused because the queue was full. */
    uint32_t scheduled_late;
    uint32_t scheduled_refused;
    /* Voices (increment 8): the voices of this firmware, and starts refused to
     * keep the other bus's reserve. */
    uint32_t voices;
    uint32_t reserve_refused;
    /* MOD playback (increment 9): (order << 8) | row of the playing module,
     * -1 when none plays. */
    int32_t mod_position;
    /* CPU (increment 11): microseconds the audio task spent rendering output
     * buffers since boot, the wait for I2S left out (wraps every 71.6 minutes:
     * take differences modulo 2^32), and the longest single buffer; its share
     * of a core is the difference over the elapsed time. 0 on QEMU, whose
     * task renders for the host's player. */
    uint32_t render_us;
    uint32_t render_max_us;
    /* The core the audio task is pinned to, -1 for none (single-core chips). */
    int32_t task_core;
    /* Channel mix (increment 13): PRG32_AUDIO_MIX_SHARED (0) or
     * PRG32_AUDIO_MIX_PER_BUS (1), as the running cartridge chose. */
    uint32_t mix_mode;
    /* Voice handles (increment 14): handle calls that found their voice ended
     * or playing another sound (PRG32_AUDIO_LOSS_STALE). */
    uint32_t stale_handles;
    /* Output gaps (Phase F increments 4 and 5), measured by the audio task,
     * since the output started: the longest time between two buffers handed
     * to I2S; how many writes found the sound already queued run out (the
     * output played old sound meanwhile, whether or not the underrun
     * interrupt could run); and how long it had run out in all, in
     * microseconds. A flash erase or write stops the audio task and the I2S
     * interrupt alike, which is why these exist beside `underruns`. 0 on
     * QEMU. */
    uint32_t output_gap_max_us;
    uint32_t output_starved;
    uint32_t output_starved_us;
} prg32_audio_stats_t;

void prg32_audio_get_stats(prg32_audio_stats_t *stats);

#ifdef __cplusplus
}
#endif
