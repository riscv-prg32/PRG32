#include "prg32.h"

/* C6 buzz probe: one steady default-instrument tone, retriggered at each
 * phase, while the screen work changes every 5 s:
 *   phase 1 QUIET  nothing drawn: no SPI flush, no shared-LED latch;
 *   phase 2 FULL   the whole screen redrawn every frame;
 *   phase 3 SMALL  a 4x4 square toggled every frame (tiny flush + latch). */

static uint32_t start_ms;
static int phase = -1;
static int toggle;

void noise_probe_init(void) {
    start_ms = prg32_ticks_ms();
}

void noise_probe_update(void) {
    int now = (int)(((prg32_ticks_ms() - start_ms) / 5000u) % 3u);
    if (now != phase) {
        phase = now;
        prg32_audio_note(0, PRG32_DEFAULT_INSTRUMENT_ID, 57, 110, 6000);
    }
}

void noise_probe_draw(void) {
    static int labelled = -1;
    if (labelled != phase) {
        labelled = phase;
        prg32_gfx_clear(0);
        prg32_gfx_text8(8, 8, phase == 0 ? "1 QUIET" : phase == 1 ? "2 FULL" : "3 SMALL",
                        PRG32_COLOR_WHITE, 0);
        return;
    }
    toggle ^= 1;
    if (phase == 1) {
        prg32_gfx_clear(toggle ? 0x001f : 0xf800);
        prg32_gfx_text8(8, 8, "2 FULL", PRG32_COLOR_WHITE, 0);
    } else if (phase == 2) {
        prg32_gfx_rect(150, 100, 4, 4, toggle ? PRG32_COLOR_WHITE : 0);
    }
}
