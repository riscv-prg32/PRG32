/* Host stand-in for the QEMU RGB panel (components/prg32/prg32_qemu_rgb_panel.h):
 * a panel that is always present, whose memory is a host array as large as
 * QEMU's largest window (800x600), and that takes every update. The harness
 * reads logical frames back through prg32_gfx_snapshot_row_rgb565(), and the
 * panel memory itself through prg32_qemu_rgb_panel_host_vram(). */
#include "prg32_qemu_rgb_panel.h"
#include "prg32.h"

#define HOST_PANEL_MAX_W 800
#define HOST_PANEL_MAX_H 600

static uint16_t g_host_vram[HOST_PANEL_MAX_W * HOST_PANEL_MAX_H];
static int g_width;
static int g_height;

bool prg32_qemu_rgb_panel_present(void) { return true; }

uint16_t *prg32_qemu_rgb_panel_open(int width, int height) {
    g_width = width;
    g_height = height;
    return g_host_vram;
}

void prg32_qemu_rgb_panel_update(int x0, int y0, int x1, int y1, const uint16_t *pixels) {
    (void)x0;
    (void)y0;
    (void)x1;
    (void)y1;
    (void)pixels;
}

/* Harness only: the panel memory and its size as last opened. */
const uint16_t *prg32_qemu_rgb_panel_host_vram(int *width, int *height) {
    *width = g_width;
    *height = g_height;
    return g_host_vram;
}
