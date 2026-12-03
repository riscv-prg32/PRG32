/* QEMU panel driver (ESP32-C3 and ESP32-C6 machines): shows the common
 * framebuffer (prg32_framebuffer.c) on Espressif QEMU's virtual RGB panel. */
#include "prg32.h"
#include "prg32_framebuffer.h"
#include "prg32_qemu_rgb_panel.h"
#include "esp_err.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "prg32_qemu";

/* The panel's own 320x240 RGB565 memory. It lives outside the emulated SRAM,
 * so it costs no internal RAM; rows are expanded into it from the indexed
 * framebuffer, and the panel shows them when asked to copy. */
static uint16_t *g_vram;

int prg32_panel_init(void) {
    if (!prg32_qemu_rgb_panel_present()) {
#if CONFIG_PRG32_QEMU_FAIL_ON_REAL_HW
        ESP_LOGE(TAG, "qemu panel is not available on real hardware");
        ESP_ERROR_CHECK(ESP_ERR_NOT_SUPPORTED);
#endif
        ESP_LOGE(TAG, "QEMU RGB panel unavailable: %s", esp_err_to_name(ESP_ERR_NOT_SUPPORTED));
        return 0;
    }
    g_vram = prg32_qemu_rgb_panel_open(PRG32_LCD_W, PRG32_LCD_H);
    ESP_LOGI(TAG, "QEMU RGB panel ready at %dx%d", PRG32_LCD_W, PRG32_LCD_H);
    return 1;
}

void prg32_panel_flush(int x0, int y0, int x1, int y1) {
    for (int y = y0; y <= y1; ++y) {
        prg32_framebuffer_render_row(y, x0, x1 - x0 + 1, &g_vram[y * PRG32_LCD_W + x0]);
    }
    /* The panel copies whole rows; columns outside x0..x1 still hold the
     * previous frame, which is what they should show. */
    prg32_qemu_rgb_panel_update(0, y0, PRG32_LCD_W, y1 + 1, &g_vram[y0 * PRG32_LCD_W]);
}

void prg32_display_log_memory(const char *checkpoint) { (void)checkpoint; }
