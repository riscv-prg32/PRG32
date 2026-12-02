#ifndef PRG32_GFX_COMMON_H
#define PRG32_GFX_COMMON_H

/* Graphics code shared by every display backend (prg32_display_*.c).
 *
 * Only code that was byte-for-byte identical in both backends lives here: the
 * 8x8 font, the dirty-rectangle tracker in panel coordinates, and the 6x6x6
 * colour cube and grey ramp of the default palette. What still differs
 * between backends (framebuffer format, palette entries 8-15, named-colour
 * lookup, fullscreen) is listed in docs/software/platform_port.md and frozen
 * by the golden display vectors (tests/golden/).
 *
 * The helpers are static inline: the backends call them per pixel. */

#include <stdint.h>
#include "prg32.h"

/* ---- Font ---------------------------------------------------------------- */

/* Printable ASCII 32..126, 8 bytes per glyph, most significant bit leftmost. */
extern const uint8_t prg32_gfx_font8[96][8];

/* Glyph for a character; anything outside 32..126 draws as '?'. */
static inline const uint8_t *prg32_gfx_font8_glyph(unsigned ch) {
    if (ch < 32 || ch > 126) {
        ch = '?';
    }
    return prg32_gfx_font8[ch - 32];
}

/* ---- Dirty rectangle (panel coordinates, 320x240) ------------------------ */

typedef struct {
    int x0;
    int y0;
    int x1;  /* inclusive; x1 < x0 means nothing is dirty */
    int y1;
} prg32_gfx_dirty_t;

static inline void prg32_gfx_dirty_reset(prg32_gfx_dirty_t *d) {
    d->x0 = 9999;
    d->y0 = 9999;
    d->x1 = -1;
    d->y1 = -1;
}

/* Grow the dirty rectangle by a panel-coordinate area, clipped to the panel. */
static inline void prg32_gfx_dirty_add_raw(prg32_gfx_dirty_t *d,
                                           int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > PRG32_LCD_W) w = PRG32_LCD_W - x;
    if (y + h > PRG32_LCD_H) h = PRG32_LCD_H - y;
    if (w <= 0 || h <= 0) return;
    if (x < d->x0) d->x0 = x;
    if (y < d->y0) d->y0 = y;
    if (x + w - 1 > d->x1) d->x1 = x + w - 1;
    if (y + h - 1 > d->y1) d->y1 = y + h - 1;
}

/* ---- Default palette: entries 16..255 ------------------------------------ */

/* Entries 16..231 are a 6x6x6 RGB cube, 232..255 a 24-step grey ramp.
 * (Entries 0..15 are backend-specific today.) */
static inline uint16_t prg32_gfx_cube_color(uint8_t index) {
    if (index < 232) {
        unsigned value = index - 16u;
        unsigned r = value / 36u;
        unsigned g = (value / 6u) % 6u;
        unsigned b = value % 6u;
        return (uint16_t)(((r * 31u / 5u) << 11) |
                          ((g * 63u / 5u) << 5) | (b * 31u / 5u));
    }
    unsigned gray = (unsigned)(index - 232u) * 255u / 23u;
    return (uint16_t)(((gray * 31u / 255u) << 11) |
                      ((gray * 63u / 255u) << 5) |
                      (gray * 31u / 255u));
}

/* Nearest-below cube entry (16..231) for an RGB565 colour. */
static inline uint8_t prg32_gfx_cube_index(uint16_t color) {
    unsigned r = ((color >> 11) & 31u) * 5u / 31u;
    unsigned g = ((color >> 5) & 63u) * 5u / 63u;
    unsigned b = (color & 31u) * 5u / 31u;
    return (uint8_t)(16u + r * 36u + g * 6u + b);
}

#endif
