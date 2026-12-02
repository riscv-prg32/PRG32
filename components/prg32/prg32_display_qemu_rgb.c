#include "prg32.h"
#include "prg32_gfx_common.h"
#include "esp_err.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_qemu_rgb.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "prg32_qemu";

#define PRG32_VIEWPORT_Y ((PRG32_LCD_H - PRG32_GAME_H) / 2)

static esp_lcd_panel_handle_t g_panel;
static int g_fullscreen;
static int g_band_color_set;
static int g_band_area_valid;
static uint16_t g_band_color;
static uint16_t g_last_band_color;
#if CONFIG_PRG32_QEMU_FAIL_ON_REAL_HW
/* Draw straight into the QEMU RGB panel's own framebuffer. It lives outside
 * the emulated SRAM, so the 153,600-byte RGB565 frame costs no internal RAM
 * and leaves room for the 128 KiB cartridge window. The window still changes
 * only when prg32_gfx_present() asks the panel to copy the dirty rows. */
static uint16_t *g_fb;
#else
/* Without the fail-fast check the panel may be missing, so keep a private
 * SRAM frame that drawing can always use. */
static uint16_t g_fb_sram[PRG32_LCD_W * PRG32_LCD_H];
static uint16_t *g_fb = g_fb_sram;
#endif
static uint16_t g_palette[256];
static char g_band_text_cache[2][80];
static uint16_t g_band_fg_cache[2];
static uint16_t g_band_bg_cache[2];
static int g_band_cache_valid[2];
static prg32_gfx_dirty_t g_dirty;

void prg32_band_note_frame(uint32_t now_ms);
int prg32_band_visible(uint8_t band);
uint16_t prg32_band_fg(uint8_t band);
uint16_t prg32_band_bg(uint8_t band, uint16_t fallback);
const char *prg32_band_render_text(uint8_t band, uint32_t now_ms);
void prg32_gfx_lock_init(void);


static void dirty_reset(void) { prg32_gfx_dirty_reset(&g_dirty); }

static void dirty_add_raw(int x, int y, int w, int h) {
    prg32_gfx_dirty_add_raw(&g_dirty, x, y, w, h);
}

static int logical_h(void) {
    return g_fullscreen ? PRG32_LCD_H : PRG32_GAME_H;
}

static int logical_y_to_raw(int y) {
    return g_fullscreen ? y : y + PRG32_VIEWPORT_Y;
}

static void dirty_add(int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > PRG32_GAME_W) w = PRG32_GAME_W - x;
    if (y + h > logical_h()) h = logical_h() - y;
    if (w <= 0 || h <= 0) return;
    dirty_add_raw(x, logical_y_to_raw(y), w, h);
}


static void fill_raw_rect(int x, int y, int w, int h, uint16_t color) {
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > PRG32_LCD_W) {
        w = PRG32_LCD_W - x;
    }
    if (y + h > PRG32_LCD_H) {
        h = PRG32_LCD_H - y;
    }
    if (w <= 0 || h <= 0) {
        return;
    }
    for (int py = y; py < y + h; ++py) {
        for (int px = x; px < x + w; ++px) {
            g_fb[py * PRG32_LCD_W + px] = color;
        }
    }
    dirty_add_raw(x, y, w, h);
}

static void text8_raw(int x, int y, const char *s, uint16_t fg, uint16_t bg) {
    if (!s) {
        return;
    }
    int start_x = x;
    int chars = 0;
    while (*s && x < PRG32_LCD_W) {
        const uint8_t *glyph = prg32_gfx_font8_glyph((unsigned char)*s++);
        for (int row = 0; row < 8; ++row) {
            int py = y + row;
            if ((unsigned)py >= PRG32_LCD_H) {
                continue;
            }
            uint8_t bits = glyph[row];
            for (int col = 0; col < 8; ++col) {
                int px = x + col;
                if ((unsigned)px >= PRG32_LCD_W) {
                    continue;
                }
                g_fb[py * PRG32_LCD_W + px] =
                    (bits & (1u << (7 - col))) ? fg : bg;
            }
        }
        x += 8;
        chars++;
    }
    if (chars > 0) {
        dirty_add_raw(start_x, y, chars * 8, 8);
    }
}

static void draw_band_overlays(void) {
    if (g_fullscreen) {
        return;
    }
    uint32_t now = prg32_ticks_ms();
    for (uint8_t band = PRG32_BAND_TOP; band <= PRG32_BAND_BOTTOM; ++band) {
        int y = band == PRG32_BAND_TOP ? 0 : PRG32_VIEWPORT_Y + PRG32_GAME_H;
        if (!prg32_band_visible(band)) {
            if (g_band_cache_valid[band]) {
                fill_raw_rect(0, y, PRG32_LCD_W, PRG32_VIEWPORT_Y, g_last_band_color);
                g_band_cache_valid[band] = 0;
                g_band_text_cache[band][0] = '\0';
            }
            continue;
        }
        uint16_t bg = prg32_band_bg(band, g_last_band_color);
        uint16_t fg = prg32_band_fg(band);
        const char *text = prg32_band_render_text(band, now);
        if (g_band_cache_valid[band] &&
            g_band_fg_cache[band] == fg &&
            g_band_bg_cache[band] == bg &&
            strcmp(g_band_text_cache[band], text) == 0) {
            continue;
        }
        fill_raw_rect(0, y, PRG32_LCD_W, PRG32_VIEWPORT_Y, bg);
        text8_raw(4,
                  y + 6,
                  text,
                  fg,
                  bg);
        snprintf(g_band_text_cache[band],
                 sizeof(g_band_text_cache[band]),
                 "%s",
                 text);
        g_band_fg_cache[band] = fg;
        g_band_bg_cache[band] = bg;
        g_band_cache_valid[band] = 1;
    }
}

static void palette_init(void) {
    for (unsigned i = 0; i < 256; ++i) {
        if (i < 16) g_palette[i] = 0;
        else g_palette[i] = prg32_gfx_cube_color((uint8_t)i);
    }
    g_palette[0] = PRG32_COLOR_BLACK;
    g_palette[1] = PRG32_COLOR_WHITE;
    g_palette[2] = PRG32_COLOR_RED;
    g_palette[3] = PRG32_COLOR_GREEN;
    g_palette[4] = PRG32_COLOR_BLUE;
    g_palette[5] = PRG32_COLOR_YELLOW;
    g_palette[6] = PRG32_COLOR_CYAN;
    g_palette[7] = PRG32_COLOR_MAGENTA;
}

void prg32_display_init(void) {
    prg32_gfx_lock_init();
    palette_init();
    esp_lcd_rgb_qemu_config_t cfg = {
        .width = PRG32_LCD_W,
        .height = PRG32_LCD_H,
        .bpp = RGB_QEMU_BPP_16,
    };

    esp_err_t err = esp_lcd_new_rgb_qemu(&cfg, &g_panel);
#if CONFIG_PRG32_QEMU_FAIL_ON_REAL_HW
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_lcd_rgb_qemu_get_frame_buffer(g_panel, (void **)&g_fb));
#else
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "QEMU RGB panel unavailable: %s", esp_err_to_name(err));
        dirty_reset();
        return;
    }
#endif

    ESP_ERROR_CHECK(esp_lcd_panel_reset(g_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(g_panel));
    ESP_LOGI(TAG, "QEMU RGB framebuffer ready at %dx%d", PRG32_LCD_W, PRG32_LCD_H);
    dirty_reset();
}

void prg32_display_log_memory(const char *checkpoint) { (void)checkpoint; }

/* prg32_ticks_ms() is defined once, in prg32_port.c. */

void prg32_gfx_clear(uint16_t color) {
    prg32_gfx_lock();
    if (g_fullscreen) {
        g_last_band_color = color;
        g_band_area_valid = 0;
        for (int i = 0; i < PRG32_LCD_W * PRG32_LCD_H; ++i) {
            g_fb[i] = color;
        }
        dirty_add_raw(0, 0, PRG32_LCD_W, PRG32_LCD_H);
        prg32_gfx_unlock();
        return;
    }

    uint16_t band = g_band_color_set ? g_band_color : color;
    if (!g_band_area_valid || band != g_last_band_color) {
        fill_raw_rect(0, 0, PRG32_LCD_W, PRG32_VIEWPORT_Y, band);
        fill_raw_rect(0,
                      PRG32_VIEWPORT_Y + PRG32_GAME_H,
                      PRG32_LCD_W,
                      PRG32_VIEWPORT_Y,
                      band);
        g_last_band_color = band;
        g_band_area_valid = 1;
        g_band_cache_valid[PRG32_BAND_TOP] = 0;
        g_band_cache_valid[PRG32_BAND_BOTTOM] = 0;
    }
    fill_raw_rect(0, PRG32_VIEWPORT_Y, PRG32_GAME_W, PRG32_GAME_H, color);
    prg32_gfx_unlock();
}

void prg32_gfx_pixel(int x, int y, uint16_t color) {
    prg32_gfx_lock();
    if ((unsigned)x >= PRG32_GAME_W || (unsigned)y >= (unsigned)logical_h()) {
        prg32_gfx_unlock();
        return;
    }
    int raw_y = logical_y_to_raw(y);
    g_fb[raw_y * PRG32_LCD_W + x] = color;
    dirty_add(x, y, 1, 1);
    prg32_gfx_unlock();
}

void prg32_gfx_pixel_unlocked(int x, int y, uint16_t color) {
    int raw_y = logical_y_to_raw(y);
    g_fb[raw_y * PRG32_LCD_W + x] = color;
}

uint16_t *prg32_gfx_row_unlocked(int y) {
    int raw_y = logical_y_to_raw(y);
    return &g_fb[raw_y * PRG32_LCD_W];
}

uint8_t *prg32_gfx_indexed_row_unlocked(int y) {
    (void)y;
    return NULL;
}

uint8_t prg32_gfx_index_for_rgb565_unlocked(uint16_t color) {
    return prg32_gfx_cube_index(color);
}
int prg32_gfx_palette_matches_unlocked(uint8_t index, uint16_t color) {
    return g_palette[index] == color;
}

void prg32_palette_set(uint8_t index, uint16_t rgb565) { g_palette[index] = rgb565; }
void prg32_palette_reset(void) {
    prg32_gfx_lock();
    palette_init();
    prg32_gfx_unlock();
}
uint16_t prg32_palette_get(uint8_t index) { return g_palette[index]; }
void prg32_gfx_pixel_indexed(int x, int y, uint8_t index) {
    prg32_gfx_pixel(x, y, g_palette[index]);
}
void prg32_gfx_rect_indexed(int x, int y, int w, int h, uint8_t index) {
    prg32_gfx_rect(x, y, w, h, g_palette[index]);
}
void prg32_gfx_clear_indexed(uint8_t index) { prg32_gfx_clear(g_palette[index]); }

void prg32_gfx_dirty_unlocked(int x, int y, int w, int h) {
    dirty_add(x, y, w, h);
}

void prg32_gfx_rect(int x, int y, int w, int h, uint16_t color) {
    prg32_gfx_lock();
    if (w <= 0 || h <= 0) {
        prg32_gfx_unlock();
        return;
    }
    int x0 = x;
    int y0 = y;
    int x1 = x + w;
    int y1 = y + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > PRG32_GAME_W) x1 = PRG32_GAME_W;
    if (y1 > logical_h()) y1 = logical_h();
    if (x0 >= x1 || y0 >= y1) {
        prg32_gfx_unlock();
        return;
    }
    for (int py = y0; py < y1; ++py) {
        int raw_y = logical_y_to_raw(py);
        for (int px = x0; px < x1; ++px) {
            g_fb[raw_y * PRG32_LCD_W + px] = color;
        }
    }
    dirty_add(x0, y0, x1 - x0, y1 - y0);
    prg32_gfx_unlock();
}

void prg32_gfx_text8(int x, int y, const char *s, uint16_t fg, uint16_t bg) {
    prg32_gfx_lock();
    if (!s) {
        prg32_gfx_unlock();
        return;
    }
    while (*s) {
        const uint8_t *glyph = prg32_gfx_font8_glyph((unsigned char)*s++);
        for (int row = 0; row < 8; ++row) {
            uint8_t bits = glyph[row];
            int py = y + row;
            if ((unsigned)py >= (unsigned)logical_h()) {
                continue;
            }
            int raw_y = logical_y_to_raw(py);
            for (int col = 0; col < 8; ++col) {
                int px = x + col;
                if ((unsigned)px >= PRG32_GAME_W) {
                    continue;
                }
                g_fb[raw_y * PRG32_LCD_W + px] =
                    (bits & (1u << (7 - col))) ? fg : bg;
            }
        }
        dirty_add(x, y, 8, 8);
        x += 8;
    }
    prg32_gfx_unlock();
}

int prg32_gfx_snapshot_row_rgb565(int y, uint16_t *out, size_t pixels) {
    prg32_gfx_lock();
    if (!out || pixels < PRG32_LCD_W || (unsigned)y >= PRG32_LCD_H) {
        prg32_gfx_unlock();
        return -1;
    }
    memcpy(out, &g_fb[y * PRG32_LCD_W], PRG32_LCD_W * sizeof(g_fb[0]));
    prg32_gfx_unlock();
    return PRG32_LCD_W;
}

void prg32_gfx_present(void) {
    prg32_gfx_lock();
    if (!g_panel) {
        prg32_gfx_unlock();
        return;
    }
    draw_band_overlays();
    if (g_dirty.x1 < g_dirty.x0 || !g_panel) {
        prg32_band_note_frame(prg32_ticks_ms());
        prg32_gfx_unlock();
        return;
    }
    if (g_dirty.x0 == 0 && g_dirty.x1 == PRG32_LCD_W - 1) {
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(
            g_panel,
            0,
            g_dirty.y0,
            PRG32_LCD_W,
            g_dirty.y1 + 1,
            &g_fb[g_dirty.y0 * PRG32_LCD_W]));
    } else {
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(g_panel,
                                                  0,
                                                  0,
                                                  PRG32_LCD_W,
                                                  PRG32_LCD_H,
                                                  g_fb));
    }
    dirty_reset();
    prg32_band_note_frame(prg32_ticks_ms());
    prg32_gfx_unlock();
}

void prg32_gfx_set_fullscreen(int enabled) {
    prg32_gfx_lock();
    g_fullscreen = enabled ? 1 : 0;
    if (g_fullscreen) {
        g_band_area_valid = 0;
        g_band_cache_valid[PRG32_BAND_TOP] = 0;
        g_band_cache_valid[PRG32_BAND_BOTTOM] = 0;
    }
    prg32_gfx_unlock();
}

int prg32_gfx_fullscreen_enabled(void) {
    prg32_gfx_lock();
    int enabled = g_fullscreen;
    prg32_gfx_unlock();
    return enabled;
}

void prg32_gfx_set_band_color(uint16_t color) {
    prg32_gfx_lock();
    g_band_color = color;
    g_last_band_color = color;
    g_band_color_set = 1;
    g_band_cache_valid[PRG32_BAND_TOP] = 0;
    g_band_cache_valid[PRG32_BAND_BOTTOM] = 0;
    if (!g_fullscreen) {
        for (int y = 0; y < PRG32_VIEWPORT_Y; ++y) {
            for (int x = 0; x < PRG32_LCD_W; ++x) {
                g_fb[y * PRG32_LCD_W + x] = color;
            }
        }
        for (int y = PRG32_VIEWPORT_Y + PRG32_GAME_H; y < PRG32_LCD_H; ++y) {
            for (int x = 0; x < PRG32_LCD_W; ++x) {
                g_fb[y * PRG32_LCD_W + x] = color;
            }
        }
        dirty_add_raw(0, 0, PRG32_LCD_W, PRG32_VIEWPORT_Y);
        dirty_add_raw(0,
                      PRG32_VIEWPORT_Y + PRG32_GAME_H,
                      PRG32_LCD_W,
                      PRG32_VIEWPORT_Y);
    }
    prg32_gfx_unlock();
}

void prg32_gfx_use_background_bands(void) {
    prg32_gfx_lock();
    g_band_color_set = 0;
    g_band_cache_valid[PRG32_BAND_TOP] = 0;
    g_band_cache_valid[PRG32_BAND_BOTTOM] = 0;
    prg32_gfx_unlock();
}
