/* Espressif QEMU's virtual RGB panel; see prg32_qemu_rgb_panel.h.
 *
 * Register layout from Espressif QEMU include/hw/display/esp_rgb.h, the same
 * one Espressif's esp_lcd_qemu_rgb component writes. */
#include "prg32_qemu_rgb_panel.h"
#include "sdkconfig.h"

#if CONFIG_IDF_TARGET_ESP32C3
#include "soc/syscon_reg.h"
#endif

#define RGB_PANEL_REG_BASE   0x21000000u
#if CONFIG_IDF_TARGET_ESP32C3
#define RGB_PANEL_VRAM_BASE  0x20000000u
#else
/* The ESP32-C6 keeps its PLIC and CLINT at 0x20000000, so the patched
 * esp32c6 machine maps the VRAM higher in the same CPU subsystem window. */
#define RGB_PANEL_VRAM_BASE  0x22000000u
#endif

#define RGB_REG(offset) (*(volatile uint32_t *)(RGB_PANEL_REG_BASE + (offset)))
#define RGB_WIN_SIZE        RGB_REG(0x04) /* width << 16 | height */
#define RGB_UPDATE_FROM     RGB_REG(0x08) /* x << 16 | y, first pixel */
#define RGB_UPDATE_TO       RGB_REG(0x0c) /* x << 16 | y, one past the last */
#define RGB_UPDATE_CONTENT  RGB_REG(0x10) /* address of the new pixels */
#define RGB_UPDATE_STATUS   RGB_REG(0x14) /* write 1 to copy; reads 1 until done */
#define RGB_BPP             RGB_REG(0x18) /* 16 or 32 bits per pixel */

#define RGB_BPP_16 16u

static uint32_t xy(int x, int y) {
    return ((uint32_t)x << 16) | ((uint32_t)y & 0xffffu);
}

bool prg32_qemu_rgb_panel_present(void) {
#if CONFIG_IDF_TARGET_ESP32C3
    /* Espressif QEMU's ESP32-C3 machine answers "QEMU" in the word just
     * before the SYSCON date register; real chips do not. */
    const uint32_t qemu_origin = 0x51454d55u; /* "QEMU" */
    return *(volatile uint32_t *)(SYSCON_DATE_REG - 4) == qemu_origin;
#else
    return true;
#endif
}

uint16_t *prg32_qemu_rgb_panel_open(int width, int height) {
    RGB_WIN_SIZE = xy(width, height);
    RGB_BPP = RGB_BPP_16;
    return (uint16_t *)RGB_PANEL_VRAM_BASE;
}

void prg32_qemu_rgb_panel_update(int x0, int y0, int x1, int y1, const uint16_t *pixels) {
    RGB_UPDATE_FROM = xy(x0, y0);
    RGB_UPDATE_TO = xy(x1, y1);
    RGB_UPDATE_CONTENT = (uint32_t)(uintptr_t)pixels;
    RGB_UPDATE_STATUS = 1u;
    /* Wait until QEMU has copied the area, so the next frame cannot tear it. */
    while (RGB_UPDATE_STATUS & 1u) {
    }
}
