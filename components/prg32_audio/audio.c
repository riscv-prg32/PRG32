#include "audio_internal.h"
#include "prg32_audio_frame_clock.h"
#include "prg32_audio_selftest.h"
#include "prg32_audio_stats.h"
#include "prg32_audio_stress.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#if PRG32_QEMU_AUDIO_REDIRECT
extern void prg32_qemu_audio_write_pcm(const int16_t *buffer, size_t frames,
                                       int mode);
extern bool prg32_qemu_audio_read_ack(uint8_t *ack, uint32_t timeout_ms);
extern void prg32_qemu_audio_init(void);
#endif

prg32_audio_state_t g_prg32_audio;

static uint8_t g_default_master_volume = 96;

/* The engine lock (Phase D increment 15). g_prg32_audio.lock holds the same
 * handle, but the self-test resets g_prg32_audio for each scenario, so
 * prg32_audio_lock() reads this copy, which only prg32_audio_init() and
 * prg32_audio_shutdown() change. */
static SemaphoreHandle_t s_lock;

/* The audio self-test (prg32_audio_selftest_run): the task that runs it holds
 * s_lock for the whole run, and its own engine calls skip the lock. The audio
 * task is parked meanwhile: s_park asks, s_parked answers once the task is
 * between two buffers, outside every engine call. */
static TaskHandle_t s_selftest_owner;
static volatile bool s_park;
static volatile bool s_parked;

void prg32_audio_set_default_master_volume(uint8_t volume) {
  g_default_master_volume = volume;
}

#if PRG32_QEMU_AUDIO_REDIRECT
/* The audio frame clock (prg32_audio_frame_clock.h). While a cartridge runs, its frames
 * tell the audio task how many 20 ms buffers to render (work_) and wait until it has
 * (done_); between frames the task renders nothing. render_lock_ is held while the task
 * mixes a buffer on its own, so a cartridge starts between two buffers. It is never held
 * while the task waits for the host's credit: that wait can be long or endless, and a
 * cartridge waiting for the lock would then never start. These live outside
 * g_prg32_audio because a cartridge may call prg32_audio_init, which clears that state. */
static SemaphoreHandle_t render_lock_, work_, done_;
static volatile bool cartridge_clock_;
static uint32_t cartridge_pending_ms_;

/* How long the task waits for one credit before it decides that no audio player is
 * connected (`qemu run --no-audio`, or QEMU started with `wait=off` and no player). */
#define PRG32_QEMU_AUDIO_HOST_WAIT_MS 500
static bool host_absent_;

static uint32_t buffer_ms(void) {
  return (uint32_t)(PRG32_AUDIO_MIX_FRAMES * 1000u /
                    g_prg32_audio.config.sample_rate);
}

/* Advance the engine by one buffer, mix it and send it to the host (QEMU UART1).
 * 441 frames at 22050 Hz are exactly 20 ms on the logical audio clock. QEMU's
 * output rate is the engine rate, so the output stage passes the buffer
 * through unchanged. */
static void mix_and_send_buffer(int16_t *buffer) {
  prg32_audio_render_output(buffer, PRG32_AUDIO_MIX_FRAMES);
  prg32_qemu_audio_write_pcm(buffer, PRG32_AUDIO_MIX_FRAMES,
                             prg32_audio_get_mode());
}

/* Wait for the host's 1-byte credit for the buffer just sent: QEMU fast-forwards when
 * idle and would otherwise generate audio faster than real time. With no player the
 * credit never comes, so after one PRG32_QEMU_AUDIO_HOST_WAIT_MS timeout the task stops
 * waiting and the cartridge keeps running silently. A player that connects later sends
 * its credits first, and the first one found turns the wait back on. */
static void wait_for_host_credit(void) {
  uint8_t ack;
  if (host_absent_) {
    if (prg32_qemu_audio_read_ack(&ack, 0)) {
      host_absent_ = false;
      ESP_LOGI("prg32_audio", "QEMU audio player connected");
    }
    return;
  }
  if (!prg32_qemu_audio_read_ack(&ack, PRG32_QEMU_AUDIO_HOST_WAIT_MS)) {
    host_absent_ = true;
    ESP_LOGW("prg32_audio", "no QEMU audio player: audio is not paced");
  }
}

/* One buffer under the audio frame clock: mix it, send it, wait for its credit. */
static void render_buffer(int16_t *buffer) {
  mix_and_send_buffer(buffer);
  wait_for_host_credit();
}

/* Cartridge time has moved on by `ms`: the audio task renders the whole buffers that
 * fit, and the cartridge waits for them. */
static void cartridge_advance(uint32_t ms) {
  if (!g_prg32_audio.task || !g_prg32_audio.i2s_ready || !work_) {
    return;
  }
  cartridge_pending_ms_ += ms;
  uint32_t buffers = 0;
  while (cartridge_pending_ms_ >= buffer_ms()) {
    cartridge_pending_ms_ -= buffer_ms();
    xSemaphoreGive(work_);
    ++buffers;
  }
  while (buffers-- > 0) {
    xSemaphoreTake(done_, portMAX_DELAY);
  }
}
#endif

void prg32_audio_cartridge_start(void) {
#if PRG32_QEMU_AUDIO_REDIRECT
  if (!render_lock_) {
    return;
  }
  // Wait for a buffer the audio task is rendering on its own; after that it renders
  // only the buffers the cartridge's frames ask for.
  xSemaphoreTake(render_lock_, portMAX_DELAY);
  cartridge_clock_ = true;
  cartridge_pending_ms_ = 0;
  xSemaphoreGive(render_lock_);
#endif
}

void prg32_audio_cartridge_frame(uint32_t ms) {
#if PRG32_QEMU_AUDIO_REDIRECT
  if (cartridge_clock_) {
    cartridge_advance(ms);
  }
#else
  (void)ms;
#endif
}

void prg32_audio_cartridge_stop(void) {
#if PRG32_QEMU_AUDIO_REDIRECT
  cartridge_clock_ = false;
#endif
}

/* prg32_audio_notes waits between its notes. Under the audio frame clock that wait is
 * rendered, as the browser core does; otherwise the task sleeps. */
void prg32_audio_wait_ms(uint32_t ms) {
#if PRG32_QEMU_AUDIO_REDIRECT
  if (cartridge_clock_) {
    cartridge_advance(ms);
    return;
  }
#endif
  vTaskDelay(pdMS_TO_TICKS(ms));
}

#if !PRG32_QEMU_AUDIO_REDIRECT
/* CPU time of the audio task (Phase D increment 11, prg32_audio_stats.h):
 * microseconds spent rendering output buffers, the I2S wait left out, and the
 * longest single buffer. 32-bit so that another core reads each value whole;
 * g_render_us wraps every 71.6 minutes, and readers take differences modulo
 * 2^32. Outside g_prg32_audio because prg32_audio_init clears that state. */
static volatile uint32_t g_render_us;
static volatile uint32_t g_render_max_us;
/* The longest buffer since prg32_audio_render_window_restart(): the audio
 * stress test's window (Phase D increment 17), kept apart from the longest
 * since boot that /api/runtime reports. */
static volatile uint32_t g_render_window_max_us;
#endif

/* Given by the audio task just before it deletes itself. Created once and never
 * freed, because prg32_audio_shutdown() clears g_prg32_audio after taking it. */
static SemaphoreHandle_t task_exited_;

static void audio_task(void *arg) {
  (void)arg;
  int16_t buffer[PRG32_AUDIO_MIX_FRAMES * 2];
#if PRG32_QEMU_AUDIO_REDIRECT
  /* In QEMU nothing paces the task like the console's I2S DMA does, so the engine
   * advances by the audio it renders (one buffer per period), and the period is
   * kept on the emulated clock with vTaskDelayUntil. While a cartridge runs, its
   * frames ask for the buffers instead (the audio frame clock). */
  TickType_t next_wake = xTaskGetTickCount();
  // At least one tick: pdMS_TO_TICKS(4) is 0 at 100 Hz, and a task that never blocks
  // would starve the cartridge's lower-priority task.
  const TickType_t idle_ticks = pdMS_TO_TICKS(4) > 0 ? pdMS_TO_TICKS(4) : 1;

  while (!g_prg32_audio.task_stop) {
    if (s_park) {
      /* Self-test: render nothing and send nothing until it ends. */
      s_parked = true;
      vTaskDelay(idle_ticks);
      next_wake = xTaskGetTickCount();
      continue;
    }
    s_parked = false;
    if (cartridge_clock_) {
      if (xSemaphoreTake(work_, idle_ticks) == pdTRUE) {
        render_buffer(buffer);
        xSemaphoreGive(done_);
      }
      next_wake = xTaskGetTickCount();
      continue;
    }
    if (!g_prg32_audio.i2s_ready) {
      vTaskDelay(idle_ticks);
      next_wake = xTaskGetTickCount();
      continue;
    }
    bool sent = false;
    xSemaphoreTake(render_lock_, portMAX_DELAY);
    if (!cartridge_clock_) {
      mix_and_send_buffer(buffer);
      sent = true;
    }
    xSemaphoreGive(render_lock_);
    // Outside the lock, so that a cartridge can start while the host plays.
    if (sent) {
      wait_for_host_credit();
    }
    // Wait for the rest of this buffer's 20 ms on the emulated clock (441
    // frames at 22050 Hz), however long the acknowledgement took. When the
    // credit took longer than that, start the period again from now instead of
    // trying to catch up: rendering back to back would never block, and the
    // lower-priority main task would not run.
    if (xTaskDelayUntil(&next_wake, pdMS_TO_TICKS(buffer_ms())) == pdFALSE) {
      next_wake = xTaskGetTickCount();
    }
  }
#else
  /* The engine advances by the frames it renders (the logical audio clock),
   * and the I2S DMA queue paces the loop: a write blocks until the codec has
   * played a buffer. Until Phase D the tracker was stepped by elapsed
   * esp_timer milliseconds with the sub-millisecond rest dropped every
   * buffer (5.8 ms counted as 5 at 22050 Hz), so music ran about 14% slow
   * here and at another speed than on QEMU. Without I2S nothing paces the
   * loop, so it sleeps for about one buffer, and at least one tick, so that
   * it never starves lower-priority tasks; engine time then only roughly
   * follows real time, which no one can hear. */
  TickType_t idle_ticks =
      pdMS_TO_TICKS(PRG32_AUDIO_MIX_FRAMES * 1000u /
                    g_prg32_audio.output_rate);
  if (idle_ticks == 0) {
    idle_ticks = 1;
  }

  /* One buffer at the output rate: the engine renders at
   * PRG32_AUDIO_ENGINE_RATE and the output stage resamples when the codec
   * runs at another rate (the ESP32-P4's ES8311 at 16 kHz). */
  bool parked_output = false;
  prg32_audio_mode_t parked_mode = PRG32_AUDIO_MODE_MONO;
  while (!g_prg32_audio.task_stop) {
    if (s_park) {
      /* Self-test: keep the I2S DMA fed with silence, in the mode the output
       * had when the test began (the test changes g_prg32_audio meanwhile). */
      if (!s_parked) {
        parked_output = g_prg32_audio.i2s_ready;
        parked_mode = g_prg32_audio.config.mode;
        memset(buffer, 0, sizeof(buffer));
        s_parked = true;
      }
      if (parked_output) {
        prg32_audio_i2s_write(buffer, PRG32_AUDIO_MIX_FRAMES, parked_mode);
      } else {
        vTaskDelay(idle_ticks);
      }
      continue;
    }
    s_parked = false;
    int64_t render_start = esp_timer_get_time();
    prg32_audio_render_output(buffer, PRG32_AUDIO_MIX_FRAMES);
    uint32_t render_us = (uint32_t)(esp_timer_get_time() - render_start);
    g_render_us = g_render_us + render_us;
    if (render_us > g_render_max_us) {
      g_render_max_us = render_us;
    }
    if (render_us > g_render_window_max_us) {
      g_render_window_max_us = render_us;
    }

    if (g_prg32_audio.i2s_ready) {
      prg32_audio_i2s_write(buffer, PRG32_AUDIO_MIX_FRAMES,
                            g_prg32_audio.config.mode);
    } else {
      vTaskDelay(idle_ticks);
    }
  }
#endif

  /* The last thing this task does: prg32_audio_shutdown() frees the lock and
   * clears g_prg32_audio as soon as it takes this semaphore. */
  xSemaphoreGive(task_exited_);
  vTaskDelete(NULL);
}

static prg32_audio_config_t default_config(void) {
  prg32_audio_config_t config = {
      .sample_rate = CONFIG_PRG32_AUDIO_SAMPLE_RATE,
      .mode = PRG32_AUDIO_DEFAULT_MODE,
      .max_voices = CONFIG_PRG32_AUDIO_MAX_VOICES,
#if CONFIG_PRG32_AUDIO_ES8311
      /* ESP32-P4 DEV-KIT onboard codec; its amplifier enable is switched by
       * audio_es8311.c, so no SD pin. */
      .gpio_bclk = CONFIG_PRG32_AUDIO_ES8311_BCLK_GPIO,
      .gpio_lrclk = CONFIG_PRG32_AUDIO_ES8311_WS_GPIO,
      .gpio_data = CONFIG_PRG32_AUDIO_ES8311_DOUT_GPIO,
      .gpio_sd = -1,
#elif CONFIG_PRG32_AUDIO_UDA1334
      /* External UDA1334A on the profile's I2S pins. The SD pin is the
       * MAX98357A's active-high enable; driven high it would be the
       * UDA1334A's active-high MUTE, so it is not used: audio_uda1334.c
       * drives the mute line (CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO). */
      .gpio_bclk = CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO,
      .gpio_lrclk = CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO,
      .gpio_data = CONFIG_PRG32_AUDIO_I2S_DATA_GPIO,
      .gpio_sd = -1,
#else
      .gpio_bclk = CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO,
      .gpio_lrclk = CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO,
      .gpio_data = CONFIG_PRG32_AUDIO_I2S_DATA_GPIO,
      .gpio_sd = CONFIG_PRG32_AUDIO_I2S_SD_GPIO,
#endif
  };
  return config;
}

bool prg32_audio_selftest_active(void) {
  return s_selftest_owner != NULL;
}

static bool selftest_caller(void) {
  return s_selftest_owner != NULL &&
         s_selftest_owner == xTaskGetCurrentTaskHandle();
}

void prg32_audio_lock(void) {
  if (s_lock && !selftest_caller()) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
  }
}

void prg32_audio_unlock(void) {
  if (s_lock && !selftest_caller()) {
    xSemaphoreGive(s_lock);
  }
}

/* prg32_audio_restore_defaults() lives in audio_assets.c, with the other
 * platform-independent engine code, so that host tests render the same default
 * instrument as the firmware. */

bool prg32_audio_init(const prg32_audio_config_t *config) {
#if !CONFIG_PRG32_AUDIO_ENABLED
  (void)config;
  return false;
#else
  prg32_audio_config_t chosen = config ? *config : default_config();
  if (chosen.sample_rate == 0) {
    chosen.sample_rate = CONFIG_PRG32_AUDIO_SAMPLE_RATE;
  }
  if (chosen.mode != PRG32_AUDIO_MODE_STEREO) {
    chosen.mode = PRG32_AUDIO_MODE_MONO;
  }
  if (chosen.max_voices == 0 ||
      chosen.max_voices > CONFIG_PRG32_AUDIO_MAX_VOICES) {
    chosen.max_voices = CONFIG_PRG32_AUDIO_MAX_VOICES;
  }

  if (!g_prg32_audio.lock) {
    g_prg32_audio.lock = xSemaphoreCreateMutex();
  }

  prg32_audio_shutdown();
  prg32_audio_engine_reset(&chosen, g_default_master_volume);
  g_prg32_audio.lock = xSemaphoreCreateMutex();
  s_lock = g_prg32_audio.lock;

#if PRG32_QEMU_AUDIO_REDIRECT
  prg32_qemu_audio_init();
  g_prg32_audio.i2s_ready = true;
#else
  g_prg32_audio.i2s_ready = prg32_audio_i2s_start(&chosen) == 0;
#endif
  g_prg32_audio.initialized = true;

  prg32_audio_restore_defaults();

#if PRG32_QEMU_AUDIO_REDIRECT
  if (!render_lock_) {
    render_lock_ = xSemaphoreCreateMutex();
    work_ = xSemaphoreCreateCounting(1000, 0);
    done_ = xSemaphoreCreateCounting(1000, 0);
  }
#endif
  /* Above the tasks that can lend their priority to the main loop: the HTTP
   * server (tskIDLE_PRIORITY + 5) and the device protocol task (5) wait for
   * the cartridge and graphics locks that the main loop holds for a whole
   * frame, and priority inheritance then runs that frame at their priority.
   * At + 2 the audio task got no CPU for the rest of the frame (80-220 ms
   * measured with /api/runtime and /api/screenshot.bmp requests) and the
   * 23 ms I2S DMA queue ran dry: the speaker buzzed while frames slowed.
   * Below lwIP and Wi-Fi. The task blocks on every buffer (I2S DMA on ESP32-C6,
   * the host's credit or the frame clock on QEMU), so it cannot starve them. */
  if (!task_exited_) {
    task_exited_ = xSemaphoreCreateBinary();
  }
#if PRG32_QEMU_AUDIO_REDIRECT
  // Frame-clock requests left over from the previous task belong to it.
  while (xSemaphoreTake(work_, 0) == pdTRUE) {
  }
  while (xSemaphoreTake(done_, 0) == pdTRUE) {
  }
#endif
  int priority = tskIDLE_PRIORITY + 6;
  /* On a two-core chip (the ESP32-P4) the task is pinned to
   * CONFIG_PRG32_AUDIO_TASK_CORE, core 1 by default, away from the main task
   * on core 0 that runs the cartridge; -1, the only value on single-core
   * chips, leaves it free (docs/software/audio_engine.md#audio-task-core). */
  /* On the boards 3,072 bytes (4,096 before 2026-12-07): the stress test,
   * every voice busy with the MOD player, left 3,000 of 4,096 free on the C6
   * and the P4 (evidence/phase-d-inc17-2026-12-05/checks.txt); its limit is
   * 512. QEMU keeps 4,096: its mix buffer on this stack is 441 frames
   * (1,764 bytes) instead of 128 (512 bytes), and 3,072 overflowed. */
#if PRG32_QEMU_AUDIO_REDIRECT
  enum { PRG32_AUDIO_TASK_STACK = 4096 };
#else
  enum { PRG32_AUDIO_TASK_STACK = 3072 };
#endif
  const BaseType_t core = CONFIG_PRG32_AUDIO_TASK_CORE < 0
                              ? tskNO_AFFINITY
                              : (BaseType_t)CONFIG_PRG32_AUDIO_TASK_CORE;
  xTaskCreatePinnedToCore(audio_task, "prg32_audio", PRG32_AUDIO_TASK_STACK, NULL, priority,
                          &g_prg32_audio.task, core);
  return g_prg32_audio.i2s_ready;
#endif
}

/* Stop the audio task and wait until it has really exited, without a time
 * limit: every wait in the task is bounded (one I2S DMA buffer on ESP32-C6; the
 * frame clock's 4 ms, the 20 ms period or the host's 500 ms credit on QEMU).
 * A shorter cap let a task that was waiting for the QEMU audio player's credit
 * outlive the wait. The lock was then freed under it, the memset below cleared
 * its stop flag, and the old and the new task ran together: when the old one
 * finally exited it cleared the new task's handle, and the kernel's lists were
 * corrupted (QEMU hung in vListInsert while starting a cartridge). */
void prg32_audio_shutdown(void) {
  if (g_prg32_audio.task) {
    g_prg32_audio.task_stop = true;
    xSemaphoreTake(task_exited_, portMAX_DELAY);
    g_prg32_audio.task = NULL;
  }
  prg32_audio_i2s_stop();
  s_lock = NULL;
  if (g_prg32_audio.lock) {
    vSemaphoreDelete(g_prg32_audio.lock);
  }
  memset(&g_prg32_audio, 0, sizeof(g_prg32_audio));
}

/* ---- Audio self-test (Phase D increment 15) ------------------------------ */

/* How long the audio task may take to reach its next buffer: one I2S DMA
 * buffer on a board, the frame clock's 4 ms or the host's 500 ms credit on
 * QEMU. */
#define SELFTEST_PARK_WAIT_MS 2000u

int prg32_audio_selftest_run(const prg32_audio_selftest_sink_t *sink) {
  if (!sink || !g_prg32_audio.initialized || !s_lock) {
    return PRG32_AUDIO_SELFTEST_ERR_NOT_READY;
  }
  prg32_audio_state_t *saved = malloc(sizeof(*saved));
  if (!saved) {
    return PRG32_AUDIO_SELFTEST_ERR_MEMORY;
  }
  /* Park the audio task first, without the lock: it may be waiting for the
   * lock inside a buffer, and it parks only between two buffers. */
  if (g_prg32_audio.task) {
    s_park = true;
    uint32_t waited = 0;
    while (!s_parked && waited < SELFTEST_PARK_WAIT_MS) {
      vTaskDelay(1);
      waited += portTICK_PERIOD_MS;
    }
    if (!s_parked) {
      s_park = false;
      free(saved);
      return PRG32_AUDIO_SELFTEST_ERR_BUSY;
    }
  }
  /* Every other engine call now waits for the lock until the state is back. */
  xSemaphoreTake(s_lock, portMAX_DELAY);
  /* The stress test (increment 17) marks its run under this lock: the two
   * never run together. */
  if (prg32_audio_stress_running()) {
    xSemaphoreGive(s_lock);
    s_park = false;
    free(saved);
    return PRG32_AUDIO_SELFTEST_ERR_BUSY;
  }
  s_selftest_owner = xTaskGetCurrentTaskHandle();
  memcpy(saved, &g_prg32_audio, sizeof(*saved));
  int result = prg32_audio_selftest_render(sink, prg32_audio_selftest_builtin_data());
  memcpy(&g_prg32_audio, saved, sizeof(*saved));
  s_selftest_owner = NULL;
  xSemaphoreGive(s_lock);
  s_park = false;
  free(saved);
  return result;
}

prg32_audio_mode_t prg32_audio_get_mode(void) {
  if (!g_prg32_audio.initialized) {
    return PRG32_AUDIO_DEFAULT_MODE;
  }
  return g_prg32_audio.config.mode;
}

void prg32_audio_set_mode(prg32_audio_mode_t mode) {
  if (mode != PRG32_AUDIO_MODE_MONO && mode != PRG32_AUDIO_MODE_STEREO) {
    return;
  }
  prg32_audio_lock();
  g_prg32_audio.config.mode = mode;
  prg32_audio_unlock();
}

int prg32_audio_is_ready(void) { return g_prg32_audio.initialized ? 1 : 0; }

void prg32_audio_get_stats(prg32_audio_stats_t *stats) {
  if (!stats) {
    return;
  }
  memset(stats, 0, sizeof(*stats));
  stats->engine_rate = PRG32_AUDIO_ENGINE_RATE;
  stats->output_rate = g_prg32_audio.initialized ? g_prg32_audio.output_rate
                                                 : CONFIG_PRG32_AUDIO_SAMPLE_RATE;
  stats->running = g_prg32_audio.initialized && g_prg32_audio.i2s_ready;
  stats->engine_frames = g_prg32_audio.rendered_frames;
  stats->voices_stolen = g_prg32_audio.loss[PRG32_AUDIO_LOSS_STOLEN];
  stats->voices_overridden = g_prg32_audio.loss[PRG32_AUDIO_LOSS_OVERRIDDEN];
  stats->notes_dropped = g_prg32_audio.loss[PRG32_AUDIO_LOSS_DROPPED];
  stats->scheduled_late = g_prg32_audio.loss[PRG32_AUDIO_LOSS_LATE];
  stats->scheduled_refused = g_prg32_audio.loss[PRG32_AUDIO_LOSS_QUEUE_FULL];
  stats->voices = g_prg32_audio.max_voices;
  stats->reserve_refused = g_prg32_audio.loss[PRG32_AUDIO_LOSS_RESERVED];
  uint32_t position = prg32_audio_mod_position();
  stats->mod_position =
      position == PRG32_AUDIO_MOD_STOPPED ? -1 : (int32_t)position;
  stats->task_core = CONFIG_PRG32_AUDIO_TASK_CORE;
  stats->mix_mode = g_prg32_audio.mix_mode;
  stats->stale_handles = g_prg32_audio.loss[PRG32_AUDIO_LOSS_STALE];
#if !PRG32_QEMU_AUDIO_REDIRECT
  prg32_audio_i2s_counters(&stats->output_buffers, &stats->underruns);
  stats->render_us = g_render_us;
  stats->render_max_us = g_render_max_us;
  prg32_audio_i2s_gaps(&stats->output_gap_max_us, &stats->output_starved,
                       &stats->output_starved_us);
#endif
}

void prg32_audio_render_window_restart(void) {
#if !PRG32_QEMU_AUDIO_REDIRECT
  g_render_window_max_us = 0;
#endif
}

uint32_t prg32_audio_render_window_max_us(void) {
#if !PRG32_QEMU_AUDIO_REDIRECT
  return g_render_window_max_us;
#else
  return 0;
#endif
}

uint32_t prg32_audio_task_stack_free(void) {
  TaskHandle_t task = g_prg32_audio.task;
  return task ? (uint32_t)uxTaskGetStackHighWaterMark(task) : 0u;
}

/* The master, channel volume, and channel pan setters live in audio_mixer.c
 * with the rest of the platform-independent engine. */
