/*
 * Audio stress test (Phase D increment 17): see prg32_audio_stress.h and
 * docs/software/audio_engine.md#board-stress-test.
 *
 * The driver is an ordinary FreeRTOS task that calls the public engine API,
 * the calls a cartridge makes, every PRG32_AUDIO_STRESS_TICK_MS, while the
 * audio task renders and plays as usual. Three workloads take turns, each for
 * PRG32_AUDIO_STRESS_PHASE_MS:
 *
 *   mod    the 8-channel MOD song of the self-test, looped, and on a firmware
 *          with more voices one sound effect per tick on the voices left;
 *   synth  every voice on a filtered synth note, retriggered every 4 ticks;
 *   pcm16  every voice on the looped, interpolated 16-bit ramp, started with
 *          a handle whose pitch and pan change every tick.
 *
 * Every tick, in every workload, the scheduled-call queue is filled until it
 * refuses a call, one channel's volume and pan change, and both bus volumes
 * sweep. The workloads alternate the mix mode and the SFX reserve. A fixed
 * linear congruential generator chooses the values, so every run makes the
 * same calls.
 */
#include "prg32_heap.h"
#include "prg32_audio_stress.h"

#include "audio_internal.h"
#include "prg32_audio.h"
#include "prg32_audio_selftest.h"

#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdlib.h>
#include <string.h>

/* The priority of the HTTP server and the device protocol task (5), below
 * the audio task (6): FreeRTOS shares the CPU between equal priorities tick
 * by tick, so requests that load the board during a run, and the status
 * requests that watch it, are still served, and the driver still makes its
 * calls. At + 4 a stream of /api/screenshot.bmp requests left the driver
 * 18% of its ticks on the ESP32-C6 (evidence/phase-d-inc17-2026-12-05). */
#define STRESS_TASK_PRIORITY (tskIDLE_PRIORITY + 5)
#define STRESS_TASK_STACK 4096u
/* How long prg32_audio_stress_abort() waits for the task to exit: one tick,
 * plus the engine lock, which the audio task holds for one buffer. */
#define STRESS_ABORT_WAIT_MS 1000u

/* Engine slots the run uses. No cartridge is loaded during a run, and the
 * state saved at the start, slots included, comes back at the end. */
#define STRESS_SAMPLE_RAMP 0u
#define STRESS_INSTRUMENT_FIRST 1u   /* 1..4: synth, 5: the ramp */
#define STRESS_INSTRUMENT_COUNT 5u

typedef enum {
    STRESS_PHASE_MOD = 0,
    STRESS_PHASE_SYNTH,
    STRESS_PHASE_PCM16,
    STRESS_PHASE_COUNT,
} stress_phase_t;

typedef enum {
    STOP_NONE = 0,
    STOP_REQUESTED, /* end early, restore */
    STOP_ABORT,     /* end now, do not restore */
} stress_stop_t;

static portMUX_TYPE s_status_mux = portMUX_INITIALIZER_UNLOCKED;
static prg32_audio_stress_status_t s_status;
/* Set while a run's task exists; read by the self-test under the engine lock. */
static volatile bool s_active;
static volatile stress_stop_t s_stop;
static uint32_t s_runs;
/* The engine state when the run started (allocated by start, freed by the task). */
static prg32_audio_state_t *s_saved;
/* esp_timer time the workload started, for the elapsed time while it runs. */
static int64_t s_started_us;

/* The driver's own state, touched only by its task. */
typedef struct {
    uint32_t lcg;
    uint32_t calls;
    uint32_t ticks;
    uint32_t mod_restarts;
    uint32_t heap_min;
    uint8_t voices;
    int handles[CONFIG_PRG32_AUDIO_MAX_VOICES];
    stress_phase_t phase;
    uint32_t phase_index;
} stress_driver_t;

static uint32_t next_random(stress_driver_t *d) {
    d->lcg = d->lcg * 1664525u + 1013904223u;
    return d->lcg >> 8;
}

static uint32_t random_below(stress_driver_t *d, uint32_t limit) {
    return limit ? next_random(d) % limit : 0u;
}

/* Copy the driver's counters into the status that readers see. */
static void publish_progress(const stress_driver_t *d) {
    taskENTER_CRITICAL(&s_status_mux);
    s_status.ticks = d->ticks;
    s_status.calls = d->calls;
    s_status.mod_restarts = d->mod_restarts;
    s_status.heap_min = d->heap_min;
    taskEXIT_CRITICAL(&s_status_mux);
}

static void register_assets(stress_driver_t *d) {
    const uint8_t *ramp = prg32_audio_selftest_pcm16_ramp();
    prg32_audio_register_sample(STRESS_SAMPLE_RAMP, ramp, 64, 60,
                                PRG32_AUDIO_SAMPLE_PCM16 |
                                    PRG32_AUDIO_SAMPLE_INTERPOLATE |
                                    PRG32_AUDIO_SAMPLE_LOOP,
                                8, 64);
    /* Filtered synth voices (resonance on) cost the most per sample. */
    const prg32_instrument_desc_t instruments[STRESS_INSTRUMENT_COUNT] = {
        {PRG32_AUDIO_SYNTH_PULSE(6, 11, 1), 190, -10, 1, 30, 120, 25},
        {PRG32_AUDIO_SYNTH_SAW(9, 2), 180, 20, 1, 20, 140, 30},
        {PRG32_AUDIO_SYNTH_TRI(13, 1), 200, 0, 2, 40, 160, 20},
        {PRG32_AUDIO_SYNTH_NOISE(7, 3), 150, 30, 1, 10, 100, 15},
        {STRESS_SAMPLE_RAMP, 200, 0, 1, 20, 180, 30},
    };
    for (uint32_t i = 0; i < STRESS_INSTRUMENT_COUNT; ++i) {
        prg32_audio_register_instrument((uint16_t)(STRESS_INSTRUMENT_FIRST + i),
                                        &instruments[i]);
    }
    d->calls += 1u + STRESS_INSTRUMENT_COUNT;
}

static uint8_t random_instrument(stress_driver_t *d) {
    return (uint8_t)(STRESS_INSTRUMENT_FIRST + random_below(d, STRESS_INSTRUMENT_COUNT));
}

static void start_mod(stress_driver_t *d) {
    const prg32_audio_selftest_blob_t *mod =
        &prg32_audio_selftest_builtin_data()->blobs[PRG32_AUDIO_SELFTEST_DATA_MOD8];
    prg32_audio_mod_play(mod->bytes, (uint32_t)mod->size, PRG32_AUDIO_MOD_LOOP);
    d->calls++;
}

static void begin_phase(stress_driver_t *d) {
    prg32_audio_mod_stop();
    prg32_audio_stop_all();
    d->calls += 2u;
    for (uint8_t v = 0; v < d->voices; ++v) {
        d->handles[v] = 0;
    }
    /* Alternate the mix mode and the SFX reserve from one workload to the
     * next (mod, synth, pcm16, mod, ... so each workload meets both). */
    const bool odd = (d->phase_index & 1u) != 0u;
    prg32_audio_set_mix_mode(odd ? PRG32_AUDIO_MIX_PER_BUS : PRG32_AUDIO_MIX_SHARED);
    prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, odd ? (uint8_t)(d->voices / 4u) : 0u);
    d->calls += 2u;
    switch (d->phase) {
    case STRESS_PHASE_MOD:
        start_mod(d);
        break;
    case STRESS_PHASE_PCM16:
        for (uint8_t v = 0; v < d->voices; ++v) {
            d->handles[v] = prg32_audio_play_sample_handle(
                STRESS_SAMPLE_RAMP, 180, (uint16_t)(512u + random_below(d, 2048u)),
                (int8_t)((int32_t)random_below(d, 255u) - 127));
            d->calls++;
        }
        break;
    default:
        break;
    }
}

/* Fill the scheduled-call queue until it refuses a call, with every kind of
 * scheduled call, due 10 to 300 ms from now. */
static void fill_schedule(stress_driver_t *d) {
    const uint32_t now = prg32_audio_clock_ms();
    d->calls++;
    for (uint32_t i = 0; i <= PRG32_AUDIO_SCHEDULE_SLOTS; ++i) {
        const uint32_t at = now + 10u + random_below(d, 290u);
        const uint8_t channel = (uint8_t)random_below(d, d->voices);
        int rc;
        switch (random_below(d, 6u)) {
        case 0:
            rc = prg32_audio_note_at(at, channel, random_instrument(d),
                                     (uint8_t)(36u + random_below(d, 48u)),
                                     (uint8_t)(120u + random_below(d, 120u)),
                                     40u + random_below(d, 200u));
            break;
        case 1:
            rc = prg32_audio_play_sample_at(at, STRESS_SAMPLE_RAMP,
                                            (uint8_t)(100u + random_below(d, 150u)),
                                            (uint16_t)(256u + random_below(d, 3072u)),
                                            (int8_t)((int32_t)random_below(d, 255u) - 127));
            break;
        case 2:
            rc = prg32_audio_note_off_at(at, channel);
            break;
        case 3:
            rc = prg32_audio_set_channel_volume_at(at, channel,
                                                   (uint8_t)(128u + random_below(d, 128u)));
            break;
        case 4:
            rc = prg32_audio_set_channel_pan_at(at, channel,
                                                (int8_t)((int32_t)random_below(d, 255u) - 127));
            break;
        default:
            rc = prg32_audio_set_bus_volume_at(at, (uint8_t)random_below(d, PRG32_AUDIO_BUS_COUNT),
                                               (uint8_t)(160u + random_below(d, 96u)));
            break;
        }
        d->calls++;
        if (rc != 0) {
            break; /* the queue is full: the call was refused and counted */
        }
    }
}

static void run_tick(stress_driver_t *d) {
    const uint8_t channel = (uint8_t)(d->ticks % d->voices);
    switch (d->phase) {
    case STRESS_PHASE_MOD:
        if (prg32_audio_mod_position() == PRG32_AUDIO_MOD_STOPPED) {
            d->mod_restarts++;
            start_mod(d);
        }
        d->calls++;
        if (d->voices > 8u) {
            /* The voices past the song's 8 channels: one sound effect a tick. */
            prg32_audio_play_sample_pan(STRESS_SAMPLE_RAMP, 160,
                                        (uint16_t)(400u + random_below(d, 2000u)),
                                        (int8_t)((int32_t)random_below(d, 255u) - 127));
            d->calls++;
        }
        break;
    case STRESS_PHASE_SYNTH: {
        /* A quarter of the voices a tick: each voice is retriggered every 4
         * ticks, well within its note's 200 ms, so every voice stays busy. */
        const uint8_t per_tick = (uint8_t)((d->voices + 3u) / 4u);
        for (uint8_t i = 0; i < per_tick; ++i) {
            const uint8_t v = (uint8_t)((d->ticks * per_tick + i) % d->voices);
            if (d->handles[v] > 0) {
                prg32_audio_voice_release(d->handles[v]);
                d->calls++;
            }
            d->handles[v] = prg32_audio_note_handle(
                v, (uint8_t)(STRESS_INSTRUMENT_FIRST + (v % 4u)),
                (uint8_t)(36u + random_below(d, 48u)),
                (uint8_t)(150u + random_below(d, 100u)), 200u);
            d->calls++;
        }
        break;
    }
    case STRESS_PHASE_PCM16:
        for (uint8_t v = 0; v < d->voices; ++v) {
            int rc = PRG32_AUDIO_VOICE_ERR_STALE;
            if (d->handles[v] > 0) {
                rc = prg32_audio_voice_set_pitch(
                    d->handles[v], (uint16_t)(256u + random_below(d, 3584u)));
                d->calls++;
            }
            if (rc < 0) {
                /* Stolen by a scheduled call: start another. */
                d->handles[v] = prg32_audio_play_sample_handle(
                    STRESS_SAMPLE_RAMP, 180, (uint16_t)(512u + random_below(d, 2048u)), 0);
            } else {
                prg32_audio_voice_set_pan(d->handles[v],
                                          (int8_t)((int32_t)random_below(d, 255u) - 127));
            }
            d->calls++;
        }
        break;
    default:
        break;
    }

    fill_schedule(d);
    prg32_audio_set_channel_volume(channel, (uint8_t)(128u + random_below(d, 128u)));
    prg32_audio_set_channel_pan(channel, (int8_t)((int32_t)random_below(d, 255u) - 127));
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_MUSIC, (uint8_t)(160u + (d->ticks * 7u) % 96u));
    prg32_audio_set_bus_volume(PRG32_AUDIO_BUS_SFX, (uint8_t)(255u - (d->ticks * 5u) % 96u));
    d->calls += 4u;
}

/* Put the saved engine state back, except what has gone on since and must
 * keep going: the logical clock, the frames rendered, the output resampler,
 * the output mode, and the task and lock bookkeeping. Scheduled calls of the
 * saved state would be due in the past; there are none without a cartridge,
 * and any left are dropped. */
static void restore_state(prg32_audio_state_t *saved) {
    prg32_audio_lock();
    saved->initialized = g_prg32_audio.initialized;
    saved->i2s_ready = g_prg32_audio.i2s_ready;
    saved->task_stop = g_prg32_audio.task_stop;
    saved->config.mode = g_prg32_audio.config.mode;
    saved->clock_ms = g_prg32_audio.clock_ms;
    saved->clock_remainder = g_prg32_audio.clock_remainder;
    saved->rendered_frames = g_prg32_audio.rendered_frames;
    memcpy(&saved->resampler, &g_prg32_audio.resampler, sizeof(saved->resampler));
    saved->lock = g_prg32_audio.lock;
    saved->task = g_prg32_audio.task;
    for (uint32_t i = 0; i < PRG32_AUDIO_SCHEDULE_SLOTS; ++i) {
        saved->scheduled[i].used = false;
    }
    saved->scheduled_count = 0;
    memcpy(&g_prg32_audio, saved, sizeof(g_prg32_audio));
    prg32_audio_unlock();
}

/* What the task records when the workload starts and when the run ends. */
static void publish_begin(uint32_t heap_before, const prg32_audio_stats_t *stats,
                          int64_t started_us) {
    taskENTER_CRITICAL(&s_status_mux);
    s_status.heap_before = heap_before;
    s_status.heap_min = heap_before;
    s_status.before = *stats;
    s_status.now = *stats;
    s_started_us = started_us;
    taskEXIT_CRITICAL(&s_status_mux);
}

typedef struct {
    prg32_audio_stress_state_t state;
    uint32_t elapsed_us;
    uint32_t heap_after;
    uint32_t driver_stack_free;
    uint32_t audio_stack_free;
    uint32_t render_window_max_us;
    prg32_audio_stats_t stats;
} stress_end_t;

static void publish_end(const stress_end_t *e) {
    taskENTER_CRITICAL(&s_status_mux);
    s_status.state = e->state;
    s_status.elapsed_us = e->elapsed_us;
    s_status.heap_after = e->heap_after;
    s_status.driver_stack_free = e->driver_stack_free;
    s_status.audio_stack_free = e->audio_stack_free;
    s_status.render_window_max_us = e->render_window_max_us;
    s_status.now = e->stats;
    taskEXIT_CRITICAL(&s_status_mux);
}

static void stress_task(void *arg) {
    (void)arg;
    stress_driver_t *d = calloc(1, sizeof(*d));
    stress_end_t end = {0};
    uint32_t seconds;
    taskENTER_CRITICAL(&s_status_mux);
    seconds = s_status.seconds;
    taskEXIT_CRITICAL(&s_status_mux);

    if (!d) {
        end.state = PRG32_AUDIO_STRESS_FAILED;
        prg32_audio_get_stats(&end.stats);
        restore_state(s_saved);
        publish_end(&end);
    } else {
        d->lcg = 0x50524733u; /* "PRG3": every run makes the same calls */
        d->voices = prg32_audio_voice_count();
        if (d->voices == 0u) {
            d->voices = 1u;
        }
        /* Measured with the run's own memory (this task, the saved state,
         * the driver) already taken, so that the heap after compares. */
        const uint32_t heap_before = (uint32_t)prg32_heap_free();
        d->heap_min = heap_before;
        prg32_audio_stats_t before;
        prg32_audio_render_window_restart();
        prg32_audio_get_stats(&before);
        const int64_t started = esp_timer_get_time();
        publish_begin(heap_before, &before, started);

        register_assets(d);
        d->phase = STRESS_PHASE_MOD;
        begin_phase(d);
        const TickType_t period = pdMS_TO_TICKS(PRG32_AUDIO_STRESS_TICK_MS) > 0
                                      ? pdMS_TO_TICKS(PRG32_AUDIO_STRESS_TICK_MS)
                                      : 1;
        const int64_t length_us = (int64_t)seconds * 1000000;
        TickType_t next_wake = xTaskGetTickCount();
        while (s_stop == STOP_NONE) {
            const int64_t elapsed = esp_timer_get_time() - started;
            if (elapsed >= length_us) {
                break;
            }
            const uint32_t phase_index =
                (uint32_t)(elapsed / 1000 / PRG32_AUDIO_STRESS_PHASE_MS);
            if (phase_index != d->phase_index) {
                d->phase_index = phase_index;
                d->phase = (stress_phase_t)(phase_index % STRESS_PHASE_COUNT);
                begin_phase(d);
            }
            run_tick(d);
            d->ticks++;
            const uint32_t heap = (uint32_t)prg32_heap_free();
            if (heap < d->heap_min) {
                d->heap_min = heap;
            }
            publish_progress(d);
            if (xTaskDelayUntil(&next_wake, period) == pdFALSE) {
                /* Late: start the period again instead of catching up. */
                next_wake = xTaskGetTickCount();
            }
        }

        end.elapsed_us = (uint32_t)(esp_timer_get_time() - started);
        end.render_window_max_us = prg32_audio_render_window_max_us();
        end.audio_stack_free = prg32_audio_task_stack_free();
        /* Before the restore, which brings back the loss counters of the
         * saved state. */
        prg32_audio_get_stats(&end.stats);
        if (s_stop == STOP_ABORT) {
            end.state = PRG32_AUDIO_STRESS_ABORTED;
        } else {
            restore_state(s_saved);
            end.state = s_stop == STOP_REQUESTED ? PRG32_AUDIO_STRESS_STOPPED
                                                 : PRG32_AUDIO_STRESS_DONE;
            end.heap_after = (uint32_t)prg32_heap_free();
        }
        end.driver_stack_free = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
        publish_progress(d);
        publish_end(&end);
        free(d);
    }
    free(s_saved);
    s_saved = NULL;
    s_active = false;
    vTaskDelete(NULL);
}

int prg32_audio_stress_start(uint32_t seconds) {
    if (seconds < PRG32_AUDIO_STRESS_MIN_SECONDS || seconds > PRG32_AUDIO_STRESS_MAX_SECONDS) {
        return PRG32_AUDIO_STRESS_ERR_SECONDS;
    }
    if (!prg32_audio_is_ready()) {
        return PRG32_AUDIO_STRESS_ERR_NOT_READY;
    }
    prg32_audio_state_t *saved = malloc(sizeof(*saved));
    if (!saved) {
        return PRG32_AUDIO_STRESS_ERR_MEMORY;
    }
    /* Under the engine lock: the self-test holds it for its whole run and
     * checks s_active under it, so the two never run together. */
    prg32_audio_lock();
    if (s_active || prg32_audio_selftest_active()) {
        prg32_audio_unlock();
        free(saved);
        return PRG32_AUDIO_STRESS_ERR_BUSY;
    }
    memcpy(saved, &g_prg32_audio, sizeof(*saved));
    s_saved = saved;
    s_stop = STOP_NONE;
    s_active = true;
    prg32_audio_unlock();

    taskENTER_CRITICAL(&s_status_mux);
    memset(&s_status, 0, sizeof(s_status));
    s_status.state = PRG32_AUDIO_STRESS_RUNNING;
    s_status.run = ++s_runs;
    s_status.seconds = seconds;
    s_status.buffer_frames = PRG32_AUDIO_MIX_FRAMES;
#if PRG32_QEMU_AUDIO_REDIRECT
    s_status.queue_buffers = 0;
#else
    s_status.queue_buffers = prg32_audio_i2s_dma_buffers(g_prg32_audio.output_rate);
#endif
    s_started_us = 0;
    taskEXIT_CRITICAL(&s_status_mux);

    if (xTaskCreatePinnedToCore(stress_task, "prg32_astress", STRESS_TASK_STACK, NULL,
                                STRESS_TASK_PRIORITY, NULL, tskNO_AFFINITY) != pdPASS) {
        taskENTER_CRITICAL(&s_status_mux);
        s_status.state = PRG32_AUDIO_STRESS_FAILED;
        taskEXIT_CRITICAL(&s_status_mux);
        s_saved = NULL;
        free(saved);
        s_active = false;
        return PRG32_AUDIO_STRESS_ERR_MEMORY;
    }
    return PRG32_AUDIO_STRESS_OK;
}

void prg32_audio_stress_stop(void) {
    if (s_active && s_stop == STOP_NONE) {
        s_stop = STOP_REQUESTED;
    }
}

void prg32_audio_stress_abort(void) {
    if (!s_active) {
        return;
    }
    s_stop = STOP_ABORT;
    uint32_t waited = 0;
    while (s_active && waited < STRESS_ABORT_WAIT_MS) {
        vTaskDelay(1);
        waited += portTICK_PERIOD_MS;
    }
}

bool prg32_audio_stress_running(void) {
    return s_active;
}

void prg32_audio_stress_get(prg32_audio_stress_status_t *status) {
    if (!status) {
        return;
    }
    taskENTER_CRITICAL(&s_status_mux);
    memcpy(status, &s_status, sizeof(*status));
    taskEXIT_CRITICAL(&s_status_mux);
    if (status->state == PRG32_AUDIO_STRESS_RUNNING) {
        /* Live values; the task fills them in for good at the end. */
        prg32_audio_get_stats(&status->now);
        status->render_window_max_us = prg32_audio_render_window_max_us();
        status->audio_stack_free = prg32_audio_task_stack_free();
        int64_t started;
        taskENTER_CRITICAL(&s_status_mux);
        started = s_started_us;
        taskEXIT_CRITICAL(&s_status_mux);
        if (started != 0) {
            status->elapsed_us = (uint32_t)(esp_timer_get_time() - started);
        }
    }
}
