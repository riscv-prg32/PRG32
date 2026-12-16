/* External UDA1334A I2S stereo DAC (CONFIG_PRG32_AUDIO_UDA1334).
 *
 * The PRG32 mixer does not change: audio_i2s.c sends the same 16-bit Philips
 * I2S frames it sends to a MAX98357A, on the same BCLK, WS, and DATA pins of
 * the pin profile, with no master clock. The DAC needs no setup over a bus.
 * In its audio mode (pin PLL0 low, the Adafruit breakout's default) its PLL
 * regenerates the system clock from WS, for sample rates from 16 to 50 kHz
 * (SYSCLK/PLL1 low; NXP UDA1334ATS data sheet, 2000 Jul 31, table 1).
 *
 * This file only checks that the output rate is in that range and drives the
 * optional MUTE line, which mutes the output when high (data sheet, table 6):
 * high until the I2S clocks run, low while audio plays, high before they
 * stop, so the DAC soft-mutes instead of losing its clock mid-sound.
 *
 * Wiring and the mute GPIO: docs/hardware/audio.md#uda1334a-stereo-dac. */
#include "audio_internal.h"
#include "sdkconfig.h"

#if CONFIG_PRG32_AUDIO_ENABLED && CONFIG_PRG32_AUDIO_UDA1334

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include <stdio.h>

static const char *TAG = "prg32_uda1334";

static void mute_set(int muted) {
    /* A preprocessor test, not an if: with no mute pin (-1, MUTE tied to
     * GND) the shift in mute_setup() would be negative. */
#if CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO >= 0
    gpio_set_level(CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO, muted ? 1 : 0);
#else
    (void)muted;
#endif
}

static esp_err_t mute_setup(void) {
#if CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO >= 0
    gpio_config_t mute = {
        .pin_bit_mask = 1ULL << CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&mute);
    if (err == ESP_OK) {
        mute_set(1);
    }
    return err;
#else
    return ESP_OK;
#endif
}

int prg32_audio_uda1334_check_rate(uint32_t sample_rate,
                                   char *error,
                                   size_t error_size) {
    if (sample_rate < PRG32_AUDIO_UDA1334_MIN_RATE ||
        sample_rate > PRG32_AUDIO_UDA1334_MAX_RATE) {
        snprintf(error, error_size, "UDA1334A needs %u-%u Hz, not %lu",
                 (unsigned)PRG32_AUDIO_UDA1334_MIN_RATE,
                 (unsigned)PRG32_AUDIO_UDA1334_MAX_RATE,
                 (unsigned long)sample_rate);
        return -1;
    }
    return 0;
}

int prg32_audio_uda1334_start(uint32_t sample_rate,
                              char *error,
                              size_t error_size) {
    esp_err_t err = mute_setup();
    if (err != ESP_OK) {
        snprintf(error, error_size, "UDA1334A MUTE GPIO: %s",
                 esp_err_to_name(err));
        return -1;
    }
    /* BCLK and WS already run (audio_i2s.c enables the channel first), so the
     * DAC's PLL can lock on WS before the output is unmuted. */
    mute_set(0);
    ESP_LOGI(TAG, "UDA1334A ready: %lu Hz, no MCLK, MUTE GPIO %d",
             (unsigned long)sample_rate,
             CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO);
    return 0;
}

void prg32_audio_uda1334_stop(void) {
    mute_set(1);
}

#endif
