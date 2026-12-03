/* Host stand-in for the QEMU RGB panel (components/prg32/prg32_qemu_rgb_panel.h):
 * a panel that is always present, whose memory is a host array, and that
 * takes every update. The harness reads frames back through
 * prg32_gfx_snapshot_row_rgb565(), not from this memory. */
#include "prg32_qemu_rgb_panel.h"
#include "prg32.h"

static uint16_t g_host_vram[PRG32_LCD_W * PRG32_LCD_H];

bool prg32_qemu_rgb_panel_present(void) { return true; }

uint16_t *prg32_qemu_rgb_panel_open(int width, int height) {
    (void)width;
    (void)height;
    return g_host_vram;
}

void prg32_qemu_rgb_panel_update(int x0, int y0, int x1, int y1, const uint16_t *pixels) {
    (void)x0;
    (void)y0;
    (void)x1;
    (void)y1;
    (void)pixels;
}
