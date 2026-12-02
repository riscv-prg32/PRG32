/* Host stand-in for the ESP-IDF LCD panel API used by the QEMU RGB backend. */
#pragma once
#include "esp_err.h"
typedef struct host_lcd_panel *esp_lcd_panel_handle_t;
static inline esp_err_t esp_lcd_panel_reset(esp_lcd_panel_handle_t p) { (void)p; return ESP_OK; }
static inline esp_err_t esp_lcd_panel_init(esp_lcd_panel_handle_t p) { (void)p; return ESP_OK; }
static inline esp_err_t esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t p, int x0, int y0, int x1, int y1, const void *data) {
    (void)p; (void)x0; (void)y0; (void)x1; (void)y1; (void)data; return ESP_OK;
}
