/* Host stand-in for the ESP-IDF ADC one-shot driver. Only declarations: the
 * golden controller harness (harness_controller.c) implements them with
 * scripted readings. */
#pragma once
#include "esp_err.h"

typedef struct prg32_host_adc_unit *adc_oneshot_unit_handle_t;
typedef int adc_channel_t;
typedef int adc_unit_t;
#define ADC_UNIT_1 0
#define ADC_UNIT_2 1
#define ADC_ATTEN_DB_12 3
#define ADC_BITWIDTH_12 12

typedef struct {
    adc_unit_t unit_id;
} adc_oneshot_unit_init_cfg_t;

typedef struct {
    int atten;
    int bitwidth;
} adc_oneshot_chan_cfg_t;

esp_err_t adc_oneshot_io_to_channel(int io_num, adc_unit_t *unit, adc_channel_t *channel);
esp_err_t adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t *cfg, adc_oneshot_unit_handle_t *handle);
esp_err_t adc_oneshot_config_channel(adc_oneshot_unit_handle_t handle, adc_channel_t channel,
                                     const adc_oneshot_chan_cfg_t *cfg);
esp_err_t adc_oneshot_del_unit(adc_oneshot_unit_handle_t handle);
esp_err_t adc_oneshot_read(adc_oneshot_unit_handle_t handle, adc_channel_t channel, int *out_raw);
