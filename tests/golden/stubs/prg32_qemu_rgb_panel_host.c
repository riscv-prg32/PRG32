/* Host stand-in for the QEMU RGB panel (components/prg32/prg32_qemu_rgb_panel.h):
 * a panel that is always present and takes every update. The harness builds
 * the backend without CONFIG_PRG32_QEMU_FAIL_ON_REAL_HW, so it draws into its
 * own SRAM frame, not the panel's. */
#include "prg32_qemu_rgb_panel.h"
#include <stddef.h>

bool prg32_qemu_rgb_panel_present(void) { return true; }

uint16_t *prg32_qemu_rgb_panel_open(int width, int height) {
    (void)width;
    (void)height;
    return NULL;
}

void prg32_qemu_rgb_panel_update(int x0, int y0, int x1, int y1, const uint16_t *pixels) {
    (void)x0;
    (void)y0;
    (void)x1;
    (void)y1;
    (void)pixels;
}
