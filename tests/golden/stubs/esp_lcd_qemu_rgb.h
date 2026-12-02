/* Host stand-in for the QEMU RGB panel: a panel handle that always exists.
 * The harness builds the backend without CONFIG_PRG32_QEMU_FAIL_ON_REAL_HW,
 * so it draws into its own SRAM frame, not the panel's. */
#pragma once
#include "esp_lcd_panel_ops.h"
typedef struct { int width, height, bpp; } esp_lcd_rgb_qemu_config_t;
#define RGB_QEMU_BPP_16 16
static inline esp_err_t esp_lcd_new_rgb_qemu(const esp_lcd_rgb_qemu_config_t *cfg, esp_lcd_panel_handle_t *out) {
    static int dummy;
    (void)cfg; *out = (esp_lcd_panel_handle_t)(void *)&dummy; return ESP_OK;
}
