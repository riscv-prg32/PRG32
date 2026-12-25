/* The one logical framebuffer of every target; see prg32_framebuffer.h.
 *
 * One behaviour everywhere, the one the ESP32-C6 boards always had
 * (docs/software/platform_port.md#one-framebuffer):
 *   - the game area is 320x200 palette indices; RGB565 drawing calls store the
 *     nearest palette entry (the 8 named colours exactly, otherwise the
 *     6x6x6 colour cube);
 *   - palette entries 0..15 are the system colours, 16..255 the cube and a
 *     grey ramp;
 *   - changing a palette entry recolours the pixels already drawn with it;
 *   - the status bands are drawn when a frame is presented, never into the
 *     framebuffer;
 *   - a fullscreen request is ignored: drawing stays in the 320x200 area. */
#include "prg32.h"
#include "prg32_framebuffer.h"
#include "prg32_gfx_common.h"
#include "prg32_gfx_internal.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>

#if defined(CONFIG_PRG32_DISPLAY_ASYNC_FLUSH) && CONFIG_PRG32_DISPLAY_ASYNC_FLUSH
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#define PRG32_ASYNC_FLUSH 1
#else
#define PRG32_ASYNC_FLUSH 0
#endif

static const char *TAG = "prg32_gfx";

#define PRG32_VIEWPORT_Y ((PRG32_LCD_H - PRG32_GAME_H) / 2)

static int g_panel_ready;
static int g_band_color_set;
static int g_band_area_valid;
static uint16_t g_band_color;
static uint16_t g_last_band_color;
/* Only the 320x200 game area is kept in RAM. The status bands are rendered
 * row by row while presenting. */
static uint8_t g_game_fb[PRG32_GAME_W * PRG32_GAME_H] __attribute__((aligned(4)));
/* In the panel's native byte order, so expanding a row needs no swap. */
static uint16_t g_palette[256];
/* Counts palette changes: part of every game row's signature. */
static uint32_t g_palette_generation;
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

/* ---- Asynchronous flush (CONFIG_PRG32_DISPLAY_ASYNC_FLUSH) ----
 *
 * prg32_gfx_present() gives the dirty rectangle to the flush task and returns,
 * so the cartridge computes its next frame while the panel driver sends this
 * one (docs/software/display_presentation.md#asynchronous-flush). The flush
 * reads g_game_fb, g_palette, and the band caches without the graphics lock;
 * everything that changes them takes that lock first, and prg32_gfx_lock()
 * waits in prg32_gfx_flush_wait() until the flush is done. A cartridge that
 * keeps its own frame (Pompeii renders into its own buffer) works while the
 * flush runs; one that draws straight into the framebuffer waits at its
 * first drawing call, as it waited inside prg32_gfx_present() before. A
 * prg32_gfx_present() with nothing new to show does not wait. */
#if PRG32_ASYNC_FLUSH
#define PRG32_FLUSH_TASK_STACK 2560
#define PRG32_FLUSH_TASK_PRIORITY 4   /* under the audio task, over the main loop */
/* The HDMI flush makes RGB888 rows with the CPU: on core 1 it leaves core 0 to
 * the cartridge. The ILI9341 flush mostly waits for SPI and runs on either core. */
#if CONFIG_PRG32_DISPLAY_LT8912B && !CONFIG_FREERTOS_UNICORE
#define PRG32_FLUSH_TASK_CORE 1
#else
#define PRG32_FLUSH_TASK_CORE tskNO_AFFINITY
#endif

static TaskHandle_t g_flush_task;
static SemaphoreHandle_t g_flush_done;
static StaticSemaphore_t g_flush_done_storage;
static volatile int g_flush_busy;
static int g_flush_x0, g_flush_y0, g_flush_x1, g_flush_y1;

static void flush_task(void *arg) {
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        prg32_panel_flush(g_flush_x0, g_flush_y0, g_flush_x1, g_flush_y1);
        g_flush_busy = 0;
        xSemaphoreGive(g_flush_done);
    }
}

static void flush_start(void) {
    g_flush_done = xSemaphoreCreateBinaryStatic(&g_flush_done_storage);
    if (g_flush_done == NULL ||
        xTaskCreatePinnedToCore(flush_task, "prg32_flush", PRG32_FLUSH_TASK_STACK,
                                NULL, PRG32_FLUSH_TASK_PRIORITY, &g_flush_task,
                                PRG32_FLUSH_TASK_CORE) != pdPASS) {
        g_flush_task = NULL;
        ESP_LOGW(TAG, "no flush task: frames are sent inside prg32_gfx_present()");
    }
}
#endif

void prg32_gfx_flush_wait(void) {
#if PRG32_ASYNC_FLUSH
    /* One volatile read on every drawing call while no flush runs. */
    if (!g_flush_busy || xTaskGetCurrentTaskHandle() == g_flush_task) {
        return;
    }
    while (g_flush_busy) {
        /* Hand the token back so every waiting task wakes; a token left
         * over is cleared before the next flush starts. */
        if (xSemaphoreTake(g_flush_done, portMAX_DELAY) == pdTRUE) {
            xSemaphoreGive(g_flush_done);
        }
    }
#endif
}

static void dirty_add_raw(int x, int y, int w, int h) {
    prg32_gfx_dirty_add_raw(&g_dirty, x, y, w, h);
}

/* Game-area rectangle, clipped to 320x200, recorded in panel coordinates. */
static void dirty_add(int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > PRG32_GAME_W) w = PRG32_GAME_W - x;
    if (y + h > PRG32_GAME_H) h = PRG32_GAME_H - y;
    if (w <= 0 || h <= 0) return;
    dirty_add_raw(x, y + PRG32_VIEWPORT_Y, w, h);
}

static void dirty_add_bands(void) {
    dirty_add_raw(0, 0, PRG32_LCD_W, PRG32_VIEWPORT_Y);
    dirty_add_raw(0, PRG32_VIEWPORT_Y + PRG32_GAME_H, PRG32_LCD_W, PRG32_VIEWPORT_Y);
}

/* ---- Palette ---- */

static uint16_t palette_default_color(uint8_t index) {
    static const uint16_t system[16] = {
        0x0000, 0xffff, 0xf800, 0x07e0, 0x001f, 0xffe0, 0x07ff, 0xf81f,
        0x8410, 0xc618, 0x8000, 0x0400, 0x0010, 0x8400, 0x0410, 0x8010,
    };
    if (index < 16) return system[index];
    return prg32_gfx_cube_color(index);
}

static void palette_init(void) {
    for (unsigned i = 0; i < 256; ++i) {
        g_palette[i] = prg32_gfx_native_color(palette_default_color((uint8_t)i));
    }
}

uint8_t prg32_gfx_index_for_rgb565_unlocked(uint16_t color) {
    static const uint16_t named[8] = {0x0000, 0xffff, 0xf800, 0x07e0,
                                      0x001f, 0xffe0, 0x07ff, 0xf81f};
    for (uint8_t i = 0; i < 8; ++i) {
        if (color == named[i]) return i;
    }
    return prg32_gfx_cube_index(color);
}

int prg32_gfx_palette_matches_unlocked(uint8_t index, uint16_t color) {
    return g_palette[index] == prg32_gfx_native_color(color);
}

void prg32_palette_set(uint8_t index, uint16_t rgb565) {
    prg32_gfx_lock_nowait();
    if (prg32_gfx_palette_matches_unlocked(index, rgb565)) {
        /* Nothing changes: no redraw, and no wait for a running flush. */
        prg32_gfx_unlock();
        return;
    }
    prg32_gfx_flush_wait();
    g_palette[index] = prg32_gfx_native_color(rgb565);
    g_palette_generation++;
    dirty_add(0, 0, PRG32_GAME_W, PRG32_GAME_H);
    prg32_gfx_unlock();
}

void prg32_palette_reset(void) {
    prg32_gfx_lock();
    palette_init();
    g_palette_generation++;
    dirty_add(0, 0, PRG32_GAME_W, PRG32_GAME_H);
    prg32_gfx_unlock();
}

uint16_t prg32_palette_get(uint8_t index) {
    prg32_gfx_lock();
    uint16_t color = prg32_gfx_native_color(g_palette[index]);
    prg32_gfx_unlock();
    return color;
}

/* ---- Status bands ---- */

/* 1 when a band must show something else than the last presented frame did.
 * Only reads the band caches, so it may run while a flush reads them too. */
static int band_changed(uint8_t band, uint32_t now) {
    if (!prg32_band_visible(band)) {
        return g_band_cache_valid[band];
    }
    return !g_band_cache_valid[band] ||
           g_band_fg_cache[band] != prg32_band_fg(band) ||
           g_band_bg_cache[band] != prg32_band_bg(band, g_last_band_color) ||
           strcmp(g_band_text_cache[band], prg32_band_render_text(band, now)) != 0;
}

/* Notes what each band must show; the pixels are made in
 * prg32_framebuffer_render_row(). */
static void update_bands(uint32_t now) {
    for (uint8_t band = PRG32_BAND_TOP; band <= PRG32_BAND_BOTTOM; ++band) {
        if (!band_changed(band, now)) {
            continue;
        }
        int y = band == PRG32_BAND_TOP ? 0 : PRG32_VIEWPORT_Y + PRG32_GAME_H;
        dirty_add_raw(0, y, PRG32_LCD_W, PRG32_VIEWPORT_Y);
        if (!prg32_band_visible(band)) {
            g_band_cache_valid[band] = 0;
            g_band_text_cache[band][0] = '\0';
            continue;
        }
        snprintf(g_band_text_cache[band], sizeof(g_band_text_cache[band]), "%s",
                 prg32_band_render_text(band, now));
        g_band_fg_cache[band] = prg32_band_fg(band);
        g_band_bg_cache[band] = prg32_band_bg(band, g_last_band_color);
        g_band_cache_valid[band] = 1;
    }
}

void prg32_gfx_set_band_color(uint16_t color) {
    prg32_gfx_lock();
    g_band_color = color;
    g_last_band_color = color;
    g_band_color_set = 1;
    g_band_cache_valid[PRG32_BAND_TOP] = 0;
    g_band_cache_valid[PRG32_BAND_BOTTOM] = 0;
    dirty_add_bands();
    prg32_gfx_unlock();
}

void prg32_gfx_use_background_bands(void) {
    prg32_gfx_lock();
    g_band_color_set = 0;
    g_band_cache_valid[PRG32_BAND_TOP] = 0;
    g_band_cache_valid[PRG32_BAND_BOTTOM] = 0;
    prg32_gfx_unlock();
}

void prg32_framebuffer_render_row(int panel_y, int x0, int width, uint16_t *out) {
    if (panel_y >= PRG32_VIEWPORT_Y && panel_y < PRG32_VIEWPORT_Y + PRG32_GAME_H) {
        const uint8_t *src = &g_game_fb[(panel_y - PRG32_VIEWPORT_Y) * PRG32_GAME_W + x0];
        for (int x = 0; x < width; ++x) out[x] = g_palette[src[x]];
        return;
    }

    uint8_t band = panel_y < PRG32_VIEWPORT_Y ? PRG32_BAND_TOP : PRG32_BAND_BOTTOM;
    uint16_t bg = g_band_cache_valid[band] ? g_band_bg_cache[band] : g_last_band_color;
    uint16_t fg = g_band_cache_valid[band] ? g_band_fg_cache[band] : PRG32_COLOR_WHITE;
    uint16_t native_bg = prg32_gfx_native_color(bg);
    for (int x = 0; x < width; ++x) {
        out[x] = native_bg;
    }
    if (!g_band_cache_valid[band]) {
        return;
    }

    int band_y = band == PRG32_BAND_TOP ? 0 : PRG32_VIEWPORT_Y + PRG32_GAME_H;
    int glyph_row = panel_y - (band_y + 6);
    if (glyph_row < 0 || glyph_row >= 8) {
        return;
    }
    const char *text = g_band_text_cache[band];
    for (int character = 0; text[character]; ++character) {
        int glyph_x = 4 + character * 8;
        const uint8_t *glyph = prg32_gfx_font8_glyph((unsigned char)text[character]);
        uint8_t bits = glyph[glyph_row];
        for (int col = 0; col < 8; ++col) {
            int x = glyph_x + col;
            if (x >= x0 && x < x0 + width) {
                out[x - x0] = prg32_gfx_native_color((bits & (1u << (7 - col))) ? fg : bg);
            }
        }
    }
}

/* One step of the row signature. For a given hash every word gives another
 * result, and for a given word every hash does, so a single changed word
 * always changes the signature of the row. */
static uint32_t signature_add(uint32_t hash, uint32_t word) {
    hash ^= word;
    hash = (hash << 5) | (hash >> 27);
    return hash * 0x9e3779b1u;
}

uint32_t prg32_framebuffer_row_signature(int panel_y) {
    uint32_t hash;
    if (panel_y >= PRG32_VIEWPORT_Y && panel_y < PRG32_VIEWPORT_Y + PRG32_GAME_H) {
        const uint8_t *row = __builtin_assume_aligned(
            &g_game_fb[(panel_y - PRG32_VIEWPORT_Y) * PRG32_GAME_W], 4);
        hash = signature_add(1u, g_palette_generation);
        for (int x = 0; x < PRG32_GAME_W; x += 4) {
            uint32_t four_pixels;
            memcpy(&four_pixels, &row[x], sizeof(four_pixels));
            hash = signature_add(hash, four_pixels);
        }
    } else {
        /* What prg32_framebuffer_render_row() reads for a band row. */
        uint8_t band = panel_y < PRG32_VIEWPORT_Y ? PRG32_BAND_TOP : PRG32_BAND_BOTTOM;
        int band_y = band == PRG32_BAND_TOP ? 0 : PRG32_VIEWPORT_Y + PRG32_GAME_H;
        int glyph_row = panel_y - (band_y + 6);
        int valid = g_band_cache_valid[band];
        hash = signature_add(1u, valid ? g_band_bg_cache[band] : g_last_band_color);
        if (valid && glyph_row >= 0 && glyph_row < 8) {
            hash = signature_add(hash, g_band_fg_cache[band]);
            for (const char *c = g_band_text_cache[band]; *c; ++c) {
                hash = signature_add(hash, (unsigned char)*c);
            }
        }
    }
    return hash != 0u ? hash : 1u;
}

/* ---- Set-up, fullscreen ---- */

void prg32_display_init(void) {
    prg32_gfx_lock_init();
    palette_init();
    ESP_LOGI(TAG, "indexed framebuffer=%u palette=%u bytes",
             (unsigned)sizeof(g_game_fb), (unsigned)sizeof(g_palette));
    g_panel_ready = prg32_panel_init();
    dirty_reset();
#if PRG32_ASYNC_FLUSH
    if (g_panel_ready) {
        flush_start();
    }
#endif
}

void prg32_gfx_set_fullscreen(int enabled) {
    if (enabled) {
        ESP_LOGW(TAG, "fullscreen requested; drawing stays in the 320x200 game area");
    }
}

int prg32_gfx_fullscreen_enabled(void) {
    return 0;
}

/* ---- RGB565 drawing ---- */

void prg32_gfx_clear(uint16_t color) {
    prg32_gfx_lock();
    uint16_t band = g_band_color_set ? g_band_color : color;
    if (!g_band_area_valid || band != g_last_band_color) {
        dirty_add_bands();
        g_last_band_color = band;
        g_band_area_valid = 1;
        g_band_cache_valid[PRG32_BAND_TOP] = 0;
        g_band_cache_valid[PRG32_BAND_BOTTOM] = 0;
    }
    memset(g_game_fb, prg32_gfx_index_for_rgb565_unlocked(color), sizeof(g_game_fb));
    dirty_add(0, 0, PRG32_GAME_W, PRG32_GAME_H);
    prg32_gfx_unlock();
}

void prg32_gfx_pixel(int x, int y, uint16_t color) {
    prg32_gfx_lock();
    if ((unsigned)x < PRG32_GAME_W && (unsigned)y < PRG32_GAME_H) {
        g_game_fb[(size_t)y * PRG32_GAME_W + x] = prg32_gfx_index_for_rgb565_unlocked(color);
        dirty_add(x, y, 1, 1);
    }
    prg32_gfx_unlock();
}

void prg32_gfx_rect(int x, int y, int w, int h, uint16_t color) {
    prg32_gfx_rect_indexed(x, y, w, h, prg32_gfx_index_for_rgb565_unlocked(color));
}

void prg32_gfx_text8(int x, int y, const char *s, uint16_t fg, uint16_t bg) {
    if (!s) {
        return;
    }
    uint8_t fg_index = prg32_gfx_index_for_rgb565_unlocked(fg);
    uint8_t bg_index = prg32_gfx_index_for_rgb565_unlocked(bg);
    prg32_gfx_lock();
    while (*s) {
        const uint8_t *glyph = prg32_gfx_font8_glyph((unsigned char)*s++);
        for (int row = 0; row < 8; ++row) {
            int py = y + row;
            if ((unsigned)py >= PRG32_GAME_H) {
                continue;
            }
            uint8_t bits = glyph[row];
            for (int col = 0; col < 8; ++col) {
                int px = x + col;
                if ((unsigned)px >= PRG32_GAME_W) {
                    continue;
                }
                g_game_fb[(size_t)py * PRG32_GAME_W + px] =
                    (bits & (1u << (7 - col))) ? fg_index : bg_index;
            }
        }
        dirty_add(x, y, 8, 8);
        x += 8;
    }
    prg32_gfx_unlock();
}

/* ---- Indexed drawing ---- */

void prg32_gfx_pixel_indexed(int x, int y, uint8_t index) {
    prg32_gfx_lock();
    if ((unsigned)x < PRG32_GAME_W && (unsigned)y < PRG32_GAME_H) {
        g_game_fb[(size_t)y * PRG32_GAME_W + x] = index;
        dirty_add(x, y, 1, 1);
    }
    prg32_gfx_unlock();
}

void prg32_gfx_rect_indexed(int x, int y, int w, int h, uint8_t index) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > PRG32_GAME_W ? PRG32_GAME_W : x + w;
    int y1 = y + h > PRG32_GAME_H ? PRG32_GAME_H : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    prg32_gfx_lock();
    for (int py = y0; py < y1; ++py) {
        memset(&g_game_fb[(size_t)py * PRG32_GAME_W + x0], index, (size_t)(x1 - x0));
    }
    dirty_add(x0, y0, x1 - x0, y1 - y0);
    prg32_gfx_unlock();
}

void prg32_gfx_clear_indexed(uint8_t index) {
    prg32_gfx_lock();
    memset(g_game_fb, index, sizeof(g_game_fb));
    dirty_add(0, 0, PRG32_GAME_W, PRG32_GAME_H);
    prg32_gfx_unlock();
}

/* ---- Fast path for sprites and tiles (prg32_gfx_internal.h) ---- */

void prg32_gfx_pixel_unlocked(int x, int y, uint16_t color) {
    g_game_fb[(size_t)y * PRG32_GAME_W + x] = prg32_gfx_index_for_rgb565_unlocked(color);
}

/* No RGB565 rows: callers take their indexed or per-pixel path. */
uint16_t *prg32_gfx_row_unlocked(int y) {
    (void)y;
    return NULL;
}

uint8_t *prg32_gfx_indexed_row_unlocked(int y) {
    return &g_game_fb[(size_t)y * PRG32_GAME_W];
}

void prg32_gfx_dirty_unlocked(int x, int y, int w, int h) {
    dirty_add(x, y, w, h);
}

/* ---- Read-back and present ---- */

int prg32_gfx_snapshot_row_rgb565(int y, uint16_t *out, size_t pixels) {
    prg32_gfx_lock();
    if (!out || pixels < PRG32_LCD_W || (unsigned)y >= PRG32_LCD_H) {
        prg32_gfx_unlock();
        return -1;
    }
    prg32_framebuffer_render_row(y, 0, PRG32_LCD_W, out);
    for (int x = 0; x < PRG32_LCD_W; ++x) out[x] = prg32_gfx_native_color(out[x]);
    prg32_gfx_unlock();
    return PRG32_LCD_W;
}

void prg32_gfx_present(void) {
    uint32_t now = prg32_ticks_ms();
    prg32_gfx_lock_nowait();
    if (!g_panel_ready) {
        prg32_gfx_unlock();
        return;
    }
    if (g_dirty.x1 < g_dirty.x0 && !band_changed(PRG32_BAND_TOP, now) &&
        !band_changed(PRG32_BAND_BOTTOM, now)) {
        /* Nothing to send, for example the main loop's present after a
         * cartridge presented the frame itself. Waiting here for that frame's
         * flush would hold back the next update() for the whole transfer. */
        prg32_band_note_frame(now);
        prg32_gfx_unlock();
        return;
    }
    prg32_gfx_flush_wait();
    update_bands(now);
    if (g_dirty.x1 >= g_dirty.x0) {
#if PRG32_ASYNC_FLUSH
        if (g_flush_task != NULL) {
            /* prg32_gfx_flush_wait() above waited for the previous flush. */
            g_flush_x0 = g_dirty.x0;
            g_flush_y0 = g_dirty.y0;
            g_flush_x1 = g_dirty.x1;
            g_flush_y1 = g_dirty.y1;
            dirty_reset();
            (void)xSemaphoreTake(g_flush_done, 0);  /* drop a stale token */
            g_flush_busy = 1;
            xTaskNotifyGive(g_flush_task);
        } else {
            prg32_panel_flush(g_dirty.x0, g_dirty.y0, g_dirty.x1, g_dirty.y1);
            dirty_reset();
        }
#else
        prg32_panel_flush(g_dirty.x0, g_dirty.y0, g_dirty.x1, g_dirty.y1);
        dirty_reset();
#endif
    }
    prg32_band_note_frame(prg32_ticks_ms());
    prg32_gfx_unlock();
}
