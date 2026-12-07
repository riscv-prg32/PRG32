#include "prg32.h"
/* Scratch probe: one score per run, one bar per stored score. */
static int g_count;
void scoreprobe_init(void) {
    g_count = prg32_score_count("scoreprobe");
    prg32_score_submit("scoreprobe", "PROBE", (uint32_t)(g_count + 1));
    g_count = prg32_score_count("scoreprobe");
}
void scoreprobe_update(void) {}
void scoreprobe_draw(void) {
    prg32_gfx_rect(0, 0, 320, 200, 0x0000);
    for (int i = 0; i < g_count && i < 20; i++) {
        prg32_gfx_rect(10 + i * 15, 50, 10, 100, 0xFFFF);
    }
}
