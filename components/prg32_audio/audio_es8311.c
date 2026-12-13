/* Onboard ES8311 codec of the ESP32-P4 DEV-KIT (CONFIG_PRG32_AUDIO_ES8311).
 *
 * The PRG32 mixer does not change: audio_i2s.c still sends 16-bit Philips
 * I2S frames, now with a master clock (MCLK = 256 x sample rate) on the
 * codec's MCLK pin. This file only sets the codec up over I2C, using
 * Espressif's es8311 driver (managed component espressif/es8311, Apache-2.0),
 * and switches the speaker amplifier on and off.
 *
 * Pins come from the pin profile (profiles/sdkconfig.pins.p4devkit1_ili9341). */
#include "audio_internal.h"
#include "sdkconfig.h"

#if CONFIG_PRG32_AUDIO_ENABLED && CONFIG_PRG32_AUDIO_ES8311

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "es8311.h"
#include "esp_err.h"
#include "esp_log.h"
#include <stdio.h>

static const char *TAG = "prg32_es8311";

#define ES8311_I2C_PORT I2C_NUM_0
#define ES8311_I2C_HZ 100000

static es8311_handle_t g_codec;
static int g_i2c_ready;

static void amplifier_set(int on) {
    if (CONFIG_PRG32_AUDIO_ES8311_PA_GPIO < 0) {
        return;
    }
    gpio_set_level(CONFIG_PRG32_AUDIO_ES8311_PA_GPIO, on ? 1 : 0);
}

int prg32_audio_es8311_start(uint32_t sample_rate, char *error, size_t error_size) {
    if (CONFIG_PRG32_AUDIO_ES8311_I2C_SDA_GPIO < 0 ||
        CONFIG_PRG32_AUDIO_ES8311_I2C_SCL_GPIO < 0) {
        snprintf(error, error_size, "ES8311 I2C pins not configured");
        return -1;
    }
    if (CONFIG_PRG32_AUDIO_ES8311_PA_GPIO >= 0) {
        gpio_config_t pa = {
            .pin_bit_mask = 1ULL << CONFIG_PRG32_AUDIO_ES8311_PA_GPIO,
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&pa);
        amplifier_set(0);
    }

    if (!g_i2c_ready) {
        i2c_config_t bus = {
            .mode = I2C_MODE_MASTER,
            .sda_io_num = CONFIG_PRG32_AUDIO_ES8311_I2C_SDA_GPIO,
            .scl_io_num = CONFIG_PRG32_AUDIO_ES8311_I2C_SCL_GPIO,
            .sda_pullup_en = GPIO_PULLUP_ENABLE,
            .scl_pullup_en = GPIO_PULLUP_ENABLE,
            .master.clk_speed = ES8311_I2C_HZ,
        };
        esp_err_t err = i2c_param_config(ES8311_I2C_PORT, &bus);
        if (err == ESP_OK) {
            err = i2c_driver_install(ES8311_I2C_PORT, I2C_MODE_MASTER, 0, 0, 0);
            if (err == ESP_ERR_INVALID_STATE) {
                /* Already installed on shared I2C_NUM_0 (e.g. DSI bridge). */
                err = ESP_OK;
            }
        }
        if (err != ESP_OK) {
            snprintf(error, error_size, "ES8311 I2C: %s", esp_err_to_name(err));
            return -1;
        }
        g_i2c_ready = 1;
    }

    if (!g_codec) {
        g_codec = es8311_create(ES8311_I2C_PORT, ES8311_ADDRESS_0);
        if (!g_codec) {
            snprintf(error, error_size, "ES8311 create failed");
            return -1;
        }
    }
    /* Slave mode: the P4 drives MCLK, BCLK, and WS. */
    const es8311_clock_config_t clock = {
        .mclk_inverted = false,
        .sclk_inverted = false,
        .mclk_from_mclk_pin = true,
        .mclk_frequency = (int)(sample_rate * PRG32_AUDIO_ES8311_MCLK_MULTIPLE),
        .sample_frequency = (int)sample_rate,
    };
    esp_err_t err = es8311_init(g_codec, &clock, ES8311_RESOLUTION_16,
                                ES8311_RESOLUTION_16);
    if (err == ESP_OK) {
        err = es8311_voice_volume_set(g_codec,
                                      CONFIG_PRG32_AUDIO_ES8311_VOLUME_PCT, NULL);
    }
    if (err == ESP_OK) {
        err = es8311_voice_mute(g_codec, false);
    }
    if (err != ESP_OK) {
        snprintf(error, error_size, "ES8311 init: %s", esp_err_to_name(err));
        return -1;
    }
    amplifier_set(1);
    ESP_LOGI(TAG, "ES8311 ready: %lu Hz, MCLK %lu Hz, volume %d%%",
             (unsigned long)sample_rate,
             (unsigned long)(sample_rate * PRG32_AUDIO_ES8311_MCLK_MULTIPLE),
             CONFIG_PRG32_AUDIO_ES8311_VOLUME_PCT);
    return 0;
}

void prg32_audio_es8311_stop(void) {
    amplifier_set(0);
    if (g_codec) {
        es8311_voice_mute(g_codec, true);
    }
}

#endif
