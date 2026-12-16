#include "audio_internal.h"
#include "prg32_audio_output.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_err.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "soc/soc_caps.h"
#include <stdbool.h>
#include <stdio.h>

static i2s_chan_handle_t g_i2s_tx;
static char g_i2s_error[64] = "not started";

/* Output counters (prg32_audio_stats.h). The I2S driver keeps a queue of the
 * DMA buffers that have been played and may be refilled. When that queue is
 * already full as the DMA finishes another buffer, no buffer was refilled in
 * time and the DMA plays an old one again: an underrun. Before the first
 * write every buffer is free, so counting starts with it. */
static volatile uint32_t g_underruns;
static volatile uint32_t g_buffers_written;
static volatile bool g_counting;

/* Output gaps (Phase F increments 4 and 5, prg32_audio_stats.h), measured by
 * the audio task itself. Before increment 5 the underrun interrupt above could
 * not run while the flash was busy (an erase or a write turns off the cache),
 * so a long stall reached it as one event at most; the common profile now
 * keeps it in IRAM. The task also keeps the time at which the sound it has queued
 * runs out: each buffer written adds one buffer's time, and the queue never
 * holds more than g_queue_us (a write blocks while it is full). A write that
 * comes after that time found the output dry, for the difference. This also
 * catches two stalls with a single buffer written between them, which the
 * time between two writes (kept as g_gap_max_us) does not. */
static volatile uint32_t g_gap_max_us;
static volatile uint32_t g_starved;
static volatile uint32_t g_starved_us;
static int64_t g_last_write_us;    /* 0 until the first write after a start */
static int64_t g_sound_end_us;     /* when the queued sound runs out; 0 before the first write */
static uint32_t g_queue_us;        /* time the DMA queue holds at the output rate */
static uint32_t g_buffer_us;       /* time one buffer plays at the output rate */

/* A full queue (Phase F increment 8, prg32_audio_output.h). ESP-IDF's I2S
 * driver keeps the DMA buffers that have been played, and may be written
 * again, in a queue of desc_num - 1 entries: the DMA interrupt adds each
 * buffer it finishes (on_sent), dropping the oldest entry when the queue is
 * already full (on_send_q_ovf, an underrun), and every write of one buffer
 * takes one entry, waiting while there is none. Counted from the start of
 * the channel, the free buffers are therefore the ones sent, less the ones
 * dropped and the ones written; none free means every buffer holds sound
 * not yet played. Timing the writes instead, and taking a slow one for a
 * full queue, failed on the ESP32-P4, where other tasks interrupt a write. */
static volatile uint32_t g_sent;
static volatile uint32_t g_dropped;

#if CONFIG_PRG32_AUDIO_ENABLED && !CONFIG_PRG32_DISPLAY_QEMU_RGB
static bool IRAM_ATTR audio_i2s_on_underrun(i2s_chan_handle_t handle,
                                            i2s_event_data_t *event,
                                            void *user_ctx) {
    (void)handle;
    (void)event;
    (void)user_ctx;
    g_dropped = g_dropped + 1u;
    if (g_counting) {
        g_underruns = g_underruns + 1u;
    }
    return false;
}

static bool IRAM_ATTR audio_i2s_on_sent(i2s_chan_handle_t handle,
                                        i2s_event_data_t *event,
                                        void *user_ctx) {
    (void)handle;
    (void)event;
    (void)user_ctx;
    g_sent = g_sent + 1u;
    return false;
}
#endif

/* Kconfig PRG32_AUDIO_QUEUE_MIN_MS (Phase F increment 5); 0 without audio. */
#ifndef CONFIG_PRG32_AUDIO_QUEUE_MIN_MS
#define CONFIG_PRG32_AUDIO_QUEUE_MIN_MS 0
#endif

/* The DMA queue holds at least as much time as four buffers at the engine
 * rate (4 x 128 frames at 22050 Hz, 23.2 ms): the audio task may be kept from
 * running that long without an underrun. A buffer is always 128 frames, so a
 * faster output rate needs more of them: 4 at 22050 Hz and below, 8 at
 * 44100 Hz (23.2 ms), 9 at 48000 Hz (24.0 ms), where 4 would last only
 * 10.7 ms. The audio stress test (increment 17) reports the same number.
 * A profile may ask for a longer queue with CONFIG_PRG32_AUDIO_QUEUE_MIN_MS:
 * the ESP32-P4 asks for 64 ms (24 buffers at 48 kHz), because one 4 KiB
 * sector erase of its flash stops the audio task for about 45 ms
 * (docs/software/save_abi.md#audio-during-a-compaction). Every sound then
 * reaches the codec up to that much later. */
uint32_t prg32_audio_i2s_dma_buffers(uint32_t sample_rate) {
    uint32_t dma_buffers =
        (4u * sample_rate + PRG32_AUDIO_ENGINE_RATE - 1u) / PRG32_AUDIO_ENGINE_RATE;
    uint32_t for_min_ms = (uint32_t)(((uint64_t)CONFIG_PRG32_AUDIO_QUEUE_MIN_MS * sample_rate +
                                      1000u * PRG32_AUDIO_MIX_FRAMES - 1u) /
                                     (1000u * PRG32_AUDIO_MIX_FRAMES));
    if (for_min_ms > dma_buffers) {
        dma_buffers = for_min_ms;
    }
    return dma_buffers < 4u ? 4u : dma_buffers;
}

void prg32_audio_i2s_counters(uint32_t *buffers, uint32_t *underruns) {
    if (buffers) {
        *buffers = g_buffers_written;
    }
    if (underruns) {
        *underruns = g_underruns;
    }
}

void prg32_audio_i2s_gaps(uint32_t *gap_max_us, uint32_t *starved, uint32_t *starved_us) {
    if (gap_max_us) {
        *gap_max_us = g_gap_max_us;
    }
    if (starved) {
        *starved = g_starved;
    }
    if (starved_us) {
        *starved_us = g_starved_us;
    }
}

/* Called after every buffer written: see g_gap_max_us above. */
static void note_output_gap(void) {
    int64_t now = esp_timer_get_time();
    if (g_last_write_us != 0) {
        uint32_t gap = (uint32_t)(now - g_last_write_us);
        if (gap > g_gap_max_us) {
            g_gap_max_us = gap;
        }
    }
    g_last_write_us = now;
    if (g_sound_end_us != 0 && now > g_sound_end_us) {
        g_starved = g_starved + 1u;
        g_starved_us = g_starved_us + (uint32_t)(now - g_sound_end_us);
    }
    if (g_sound_end_us < now) {
        g_sound_end_us = now;       /* the queue was empty: this buffer plays from now */
    }
    g_sound_end_us += g_buffer_us;
    if (g_sound_end_us > now + g_queue_us) {
        g_sound_end_us = now + g_queue_us;   /* a full queue: the write waited for room */
    }
}

static int audio_i2s_fail(const char *reason) {
    snprintf(g_i2s_error, sizeof(g_i2s_error), "%s", reason);
    return -1;
}

static int audio_i2s_fail_err(const char *step, esp_err_t err) {
    snprintf(g_i2s_error,
             sizeof(g_i2s_error),
             "%s: %s",
             step,
             esp_err_to_name(err));
    return -1;
}

const char *prg32_audio_last_error(void) {
    return g_i2s_error;
}

int prg32_audio_i2s_start(const prg32_audio_config_t *config) {
#if !CONFIG_PRG32_AUDIO_ENABLED || CONFIG_PRG32_DISPLAY_QEMU_RGB
    (void)config;
#if !CONFIG_PRG32_AUDIO_ENABLED
    return audio_i2s_fail("audio disabled in Kconfig");
#else
    return audio_i2s_fail("I2S disabled in QEMU build");
#endif
#else
    if (!config || config->gpio_bclk < 0 || config->gpio_lrclk < 0 ||
        config->gpio_data < 0) {
        return audio_i2s_fail("I2S pins not configured");
    }
#if CONFIG_PRG32_AUDIO_UDA1334
    /* Refuse a rate the DAC's PLL cannot follow before taking any pin. */
    if (prg32_audio_uda1334_check_rate(config->sample_rate, g_i2s_error,
                                       sizeof(g_i2s_error)) != 0) {
        return -1;
    }
#endif

    if (config->gpio_sd >= 0) {
        gpio_config_t sd = {
            .pin_bit_mask = 1ULL << config->gpio_sd,
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        esp_err_t err = gpio_config(&sd);
        if (err != ESP_OK) {
            return audio_i2s_fail_err("SD GPIO config", err);
        }
        err = gpio_set_level(config->gpio_sd, 1);
        if (err != ESP_OK) {
            return audio_i2s_fail_err("SD GPIO level", err);
        }
    }

    i2s_chan_config_t chan_cfg =
        I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = prg32_audio_i2s_dma_buffers(config->sample_rate);
    chan_cfg.dma_frame_num = PRG32_AUDIO_MIX_FRAMES;

    esp_err_t err = i2s_new_channel(&chan_cfg, &g_i2s_tx, NULL);
    if (err != ESP_OK) {
        g_i2s_tx = NULL;
        return audio_i2s_fail_err("I2S channel", err);
    }
    g_counting = false;
    g_underruns = 0;
    g_buffers_written = 0;
    g_gap_max_us = 0;
    g_starved = 0;
    g_starved_us = 0;
    g_last_write_us = 0;
    g_sound_end_us = 0;
    g_sent = 0;
    g_dropped = 0;
    g_buffer_us = (uint32_t)((uint64_t)PRG32_AUDIO_MIX_FRAMES * 1000000u / config->sample_rate);
    g_queue_us = g_buffer_us * (uint32_t)chan_cfg.dma_desc_num;
    const i2s_event_callbacks_t callbacks = {
        .on_sent = audio_i2s_on_sent,
        .on_send_q_ovf = audio_i2s_on_underrun,
    };
    err = i2s_channel_register_event_callback(g_i2s_tx, &callbacks, NULL);
    if (err != ESP_OK) {
        i2s_del_channel(g_i2s_tx);
        g_i2s_tx = NULL;
        return audio_i2s_fail_err("I2S callbacks", err);
    }

#if CONFIG_PRG32_AUDIO_ES8311
    /* The ES8311 needs a master clock; MAX98357A and UDA1334A boards do
     * not (the UDA1334A regenerates its clock from WS). */
    const int gpio_mclk = CONFIG_PRG32_AUDIO_ES8311_MCLK_GPIO;
#else
    const int gpio_mclk = I2S_GPIO_UNUSED;
#endif
    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(config->sample_rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_16BIT,
            I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = gpio_mclk,
            .bclk = config->gpio_bclk,
            .ws = config->gpio_lrclk,
            .dout = config->gpio_data,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

#if CONFIG_PRG32_AUDIO_ES8311 && SOC_I2S_SUPPORTS_APLL
    /* The ES8311 builds its DAC timing from MCLK (256 x the sample rate). From
     * the default crystal clock that needs a fractional divider (40 MHz /
     * 4.096 MHz on the ESP32-P4), whose uneven periods were heard as noise
     * and distortion. The audio PLL produces the exact frequency. */
    std_cfg.clk_cfg.clk_src = I2S_CLK_SRC_APLL;
#endif
    err = i2s_channel_init_std_mode(g_i2s_tx, &std_cfg);
    if (err == ESP_OK) {
        err = i2s_channel_enable(g_i2s_tx);
    }
    if (err != ESP_OK) {
        i2s_del_channel(g_i2s_tx);
        g_i2s_tx = NULL;
        return audio_i2s_fail_err("I2S std mode", err);
    }
#if CONFIG_PRG32_AUDIO_ES8311
    /* MCLK now runs, so the codec can be set up. */
    if (prg32_audio_es8311_start(config->sample_rate, g_i2s_error,
                                 sizeof(g_i2s_error)) != 0) {
        i2s_channel_disable(g_i2s_tx);
        i2s_del_channel(g_i2s_tx);
        g_i2s_tx = NULL;
        return -1;
    }
#endif
#if CONFIG_PRG32_AUDIO_UDA1334
    /* BCLK and WS now run, so the DAC's PLL can lock; unmute it. */
    if (prg32_audio_uda1334_start(config->sample_rate, g_i2s_error,
                                  sizeof(g_i2s_error)) != 0) {
        i2s_channel_disable(g_i2s_tx);
        i2s_del_channel(g_i2s_tx);
        g_i2s_tx = NULL;
        return -1;
    }
#endif
    snprintf(g_i2s_error, sizeof(g_i2s_error), "OK");
    return 0;
#endif
}

void prg32_audio_i2s_stop(void) {
    g_counting = false;
    g_last_write_us = 0;
    g_sound_end_us = 0;
    if (g_i2s_tx) {
#if CONFIG_PRG32_AUDIO_ES8311
        prg32_audio_es8311_stop();
#endif
#if CONFIG_PRG32_AUDIO_UDA1334
        /* Mute while the clocks still run: a soft mute, not a lost clock. */
        prg32_audio_uda1334_stop();
#endif
        i2s_channel_disable(g_i2s_tx);
        i2s_del_channel(g_i2s_tx);
        g_i2s_tx = NULL;
    }
}

int prg32_audio_i2s_write(const int16_t *samples,
                          size_t frames,
                          prg32_audio_mode_t mode) {
    if (!g_i2s_tx || !samples || frames == 0) {
        return -1;
    }
    size_t written = 0;
    size_t channels = mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
    size_t bytes = frames * channels * sizeof(int16_t);
    if (mode == PRG32_AUDIO_MODE_MONO) {
        static int16_t stereo[PRG32_AUDIO_MIX_FRAMES * 2];
        if (frames > PRG32_AUDIO_MIX_FRAMES) {
            return -1;
        }
        for (size_t i = 0; i < frames; ++i) {
            stereo[i * 2] = samples[i];
            stereo[i * 2 + 1] = samples[i];
        }
        samples = stereo;
        bytes = frames * 2u * sizeof(int16_t);
    }
    esp_err_t err = i2s_channel_write(g_i2s_tx,
                                      samples,
                                      bytes,
                                      &written,
                                      portMAX_DELAY);
    if (err == ESP_OK && written == bytes) {
        g_buffers_written = g_buffers_written + 1u;
        g_counting = true;
        note_output_gap();
        return 0;
    }
    return -1;
}

/* Played buffers not yet written again: see g_sent above. The three
 * counters are read one after the other while the interrupt may add to
 * them, so the result can be one buffer off for a moment. */
static int32_t free_dma_buffers(void) {
    return (int32_t)(g_sent - g_dropped - g_buffers_written);
}

bool prg32_audio_wait_output_full(uint32_t max_wait_ms) {
    if (!g_i2s_tx || !g_counting) {
        return false;
    }
    const int64_t start = esp_timer_get_time();
    for (;;) {
        /* At most one buffer free: the audio task renders the next one while
         * the DMA plays the rest, so a busy task seldom shows none. */
        if (free_dma_buffers() <= 1) {
            return true;
        }
        if (esp_timer_get_time() - start >= (int64_t)max_wait_ms * 1000) {
            return false;
        }
        vTaskDelay(1);
    }
}
