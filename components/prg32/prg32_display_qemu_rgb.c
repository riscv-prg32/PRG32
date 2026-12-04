/* QEMU panel driver (ESP32-C3 and ESP32-C6 machines): shows the common
 * framebuffer (prg32_framebuffer.c) on Espressif QEMU's virtual RGB panel.
 *
 * The panel is 320x240 by default, the console image pixel for pixel. A
 * build may make it larger or smaller (CONFIG_PRG32_QEMU_PANEL_WIDTH and
 * _HEIGHT, up to QEMU's 800x600) and choose the scaling, rotation, and
 * letterbox colour; the presentation layer (prg32_present.c) then lays the
 * image onto it. The logical framebuffer does not change. */
#include "prg32.h"
#include "prg32_framebuffer.h"
#include "prg32_gfx_internal.h"
#include "prg32_present.h"
#include "prg32_qemu_rgb_panel.h"
#include "esp_err.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "prg32_qemu";

#ifndef CONFIG_PRG32_QEMU_PANEL_WIDTH
#define CONFIG_PRG32_QEMU_PANEL_WIDTH PRG32_LCD_W
#endif
#ifndef CONFIG_PRG32_QEMU_PANEL_HEIGHT
#define CONFIG_PRG32_QEMU_PANEL_HEIGHT PRG32_LCD_H
#endif
#define PANEL_W CONFIG_PRG32_QEMU_PANEL_WIDTH
#define PANEL_H CONFIG_PRG32_QEMU_PANEL_HEIGHT

/* The panel's own RGB565 memory. It lives outside the emulated SRAM, so it
 * costs no internal RAM; rows are expanded into it from the indexed
 * framebuffer, and the panel shows them when asked to copy. */
static uint16_t *g_vram;
static prg32_present_layout_t g_layout;
/* One logical row, for layouts that scale or rotate. */
static uint16_t g_row[PRG32_LCD_W];

int prg32_panel_init(void) {
    if (!prg32_qemu_rgb_panel_present()) {
#if CONFIG_PRG32_QEMU_FAIL_ON_REAL_HW
        ESP_LOGE(TAG, "qemu panel is not available on real hardware");
        ESP_ERROR_CHECK(ESP_ERR_NOT_SUPPORTED);
#endif
        ESP_LOGE(TAG, "QEMU RGB panel unavailable: %s", esp_err_to_name(ESP_ERR_NOT_SUPPORTED));
        return 0;
    }
    prg32_present_config_t config;
    prg32_present_default_config(PANEL_W, PANEL_H, &config);
    config.letterbox = prg32_gfx_native_color(config.letterbox);
    if (prg32_present_layout(&config, PRG32_LCD_W, PRG32_LCD_H, &g_layout) != 0) {
        ESP_LOGE(TAG, "display layout refused: panel %dx%d rotation %d",
                 PANEL_W, PANEL_H, config.rotation);
        return 0;
    }
    g_vram = prg32_qemu_rgb_panel_open(PANEL_W, PANEL_H);
    ESP_LOGI(TAG, "QEMU RGB panel ready at %dx%d", PANEL_W, PANEL_H);
    ESP_LOGI(TAG, "display: image %dx%d at %d,%d of %dx%d, scale %s x%d, rotation %d, path %s",
             g_layout.dst_w, g_layout.dst_h, g_layout.dst_x, g_layout.dst_y,
             g_layout.view_w, g_layout.view_h, prg32_present_scale_name(g_layout.scale),
             g_layout.integer_factor, g_layout.config.rotation,
             g_layout.identity ? "identity" : "software");
    if (!g_layout.identity) {
        /* Letterbox, and the image area from the (cleared) framebuffer, once:
         * later frames send only what changed. */
        prg32_present_fill_letterbox(&g_layout, g_vram, PANEL_W);
        prg32_present_blit(&g_layout, 0, 0, PRG32_LCD_W - 1, PRG32_LCD_H - 1,
                           prg32_framebuffer_render_row, g_row, g_vram, PANEL_W);
        prg32_qemu_rgb_panel_update(0, 0, PANEL_W, PANEL_H, g_vram);
    }
    return 1;
}

void prg32_panel_flush(int x0, int y0, int x1, int y1) {
    if (g_layout.identity) {
        for (int y = y0; y <= y1; ++y) {
            prg32_framebuffer_render_row(y, x0, x1 - x0 + 1, &g_vram[y * PANEL_W + x0]);
        }
        /* The panel copies whole rows; columns outside x0..x1 still hold the
         * previous frame, which is what they should show. */
        prg32_qemu_rgb_panel_update(0, y0, PANEL_W, y1 + 1, &g_vram[y0 * PANEL_W]);
        return;
    }
    int px0, py0, px1, py1;
    if (!prg32_present_map_rect(&g_layout, x0, y0, x1, y1, &px0, &py0, &px1, &py1)) {
        return;
    }
    prg32_present_blit(&g_layout, x0, y0, x1, y1, prg32_framebuffer_render_row, g_row,
                       g_vram, PANEL_W);
    /* Whole panel rows again (px0..px1 is narrower, but the copy needs the
     * rows contiguous in VRAM). */
    prg32_qemu_rgb_panel_update(0, py0, PANEL_W, py1 + 1, &g_vram[py0 * PANEL_W]);
}

void prg32_display_log_memory(const char *checkpoint) { (void)checkpoint; }
