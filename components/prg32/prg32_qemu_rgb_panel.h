#ifndef PRG32_QEMU_RGB_PANEL_H
#define PRG32_QEMU_RGB_PANEL_H

/* Espressif QEMU's virtual RGB panel, driven through its registers
 * (docs/usage/qemu.md#virtual-rgb-panel).
 *
 * The panel is a QEMU device, not ESP32 hardware: hw/display/esp_rgb.c in
 * Espressif QEMU. Its seven registers sit at 0x21000000 and its pixel memory
 * (VRAM) outside the emulated SRAM: at 0x20000000 on the ESP32-C3 machine,
 * at 0x22000000 on the ESP32-C6 machine, which has the panel once patched
 * (docs/usage/qemu.md). PRG32
 * used Espressif's esp_lcd_qemu_rgb component for this until it needed the
 * ESP32-C6, which that component does not build for; these functions do the
 * same register writes on both targets. */

#include <stdbool.h>
#include <stdint.h>

/* True when the panel answers: on the ESP32-C3, the QEMU machine's "QEMU"
 * origin register says so. The ESP32-C6 machine has no such register, so
 * there it is always true, and on a real ESP32-C6 the first panel access
 * stops the CPU with a load access fault. */
bool prg32_qemu_rgb_panel_present(void);

/* Size the panel window to width x height RGB565 pixels and return the
 * panel's VRAM, large enough for that frame. */
uint16_t *prg32_qemu_rgb_panel_open(int width, int height);

/* Copy pixels to the window area x0..x1-1, y0..y1-1 and wait until the panel
 * has taken them. pixels holds (x1 - x0) * (y1 - y0) RGB565 values, row after
 * row; it may be the VRAM or internal RAM. */
void prg32_qemu_rgb_panel_update(int x0, int y0, int x1, int y1, const uint16_t *pixels);

#endif
