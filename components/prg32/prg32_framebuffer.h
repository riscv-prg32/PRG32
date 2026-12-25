#ifndef PRG32_FRAMEBUFFER_H
#define PRG32_FRAMEBUFFER_H

/* The one logical framebuffer of every target (prg32_framebuffer.c) and the
 * small interface each display panel driver implements.
 *
 * The framebuffer is 320x200 bytes of palette indices, the game area of the
 * 320x240 panel. Every graphics call of the cartridge ABI draws into it; the
 * status bands above and below it are drawn only when a frame is presented.
 * A panel driver (prg32_display_ili9341.c, prg32_display_qemu_rgb.c) only
 * brings its panel up and sends the rectangles the framebuffer asks for,
 * reading each row with prg32_framebuffer_render_row().
 *
 * Firmware-internal: cartridges never see this header. */

#include <stdint.h>

/* ---- Implemented by the panel driver ---- */

/* Bring the panel up. Returns 1 when it can show frames, 0 when it cannot
 * (drawing then still works, and nothing is sent). */
int prg32_panel_init(void);

/* Send panel rows y0..y1, columns x0..x1 (inclusive, 320x240 panel
 * coordinates). Called with the graphics lock held. */
void prg32_panel_flush(int x0, int y0, int x1, int y1);

/* ---- Provided by the framebuffer ---- */

/* Pixels of one panel row, columns x0..x0+width-1, in the panel's native
 * RGB565 byte order (prg32_gfx_native_color()): game rows come from the
 * framebuffer through the palette, band rows from the band state. */
void prg32_framebuffer_render_row(int panel_y, int x0, int width, uint16_t *out);

/* A 32-bit signature, never 0, of everything prg32_framebuffer_render_row()
 * shows on one whole panel row. A driver with a slow bus keeps the signature
 * of each row it sent and skips the row while it stays the same. Rows that
 * differ in one 4-pixel word never share a signature; others may, about once
 * in 2^32, so such a driver must also send every row again from time to time. */
uint32_t prg32_framebuffer_row_signature(int panel_y);

#endif
