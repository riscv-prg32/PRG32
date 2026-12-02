/* Host stand-in: GPIO calls succeed and do nothing. */
#pragma once
#include "esp_err.h"
typedef int gpio_num_t;
#define GPIO_FLOATING 0
#define GPIO_DRIVE_CAP_3 3
#define GPIO_MODE_OUTPUT 2
#define GPIO_MODE_INPUT 1
static inline esp_err_t gpio_reset_pin(gpio_num_t p) { (void)p; return ESP_OK; }
static inline esp_err_t gpio_set_pull_mode(gpio_num_t p, int m) { (void)p; (void)m; return ESP_OK; }
static inline esp_err_t gpio_set_drive_capability(gpio_num_t p, int c) { (void)p; (void)c; return ESP_OK; }
static inline esp_err_t gpio_set_direction(gpio_num_t p, int m) { (void)p; (void)m; return ESP_OK; }
static inline esp_err_t gpio_set_level(gpio_num_t p, uint32_t l) { (void)p; (void)l; return ESP_OK; }
static inline int gpio_get_level(gpio_num_t p) { (void)p; return 0; }
