#ifndef PRG32_GFX_INTERNAL_H
#define PRG32_GFX_INTERNAL_H

#include <stdint.h>

/* Internal fast path. The caller owns the graphics lock and supplies clipped
 * coordinates; one dirty rectangle is recorded after the complete draw. */
void prg32_gfx_pixel_unlocked(int x, int y, uint16_t color);
void prg32_gfx_dirty_unlocked(int x, int y, int w, int h);
uint16_t *prg32_gfx_row_unlocked(int y);
uint8_t *prg32_gfx_indexed_row_unlocked(int y);
uint8_t prg32_gfx_index_for_rgb565_unlocked(uint16_t color);
int prg32_gfx_palette_matches_unlocked(uint8_t index, uint16_t color);
/* Wait until an asynchronous flush has finished reading the framebuffer
 * (CONFIG_PRG32_DISPLAY_ASYNC_FLUSH); returns at once otherwise. Called by
 * prg32_gfx_lock() before anything may change the framebuffer, the
 * palette, or the band caches the flush reads. */
void prg32_gfx_flush_wait(void);

static inline uint16_t prg32_gfx_native_color(uint16_t color) {
#if defined(CONFIG_PRG32_DISPLAY_ILI9341) && CONFIG_PRG32_DISPLAY_ILI9341
    return (uint16_t)((color << 8) | (color >> 8));
#else
    return color;
#endif
}

#endif
