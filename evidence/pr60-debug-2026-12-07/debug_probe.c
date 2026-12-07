#include "prg32.h"

static uint32_t dbg_frame;

void dbgcheck_init(void) {
    dbg_frame = 0;
    prg32_debug("DBGCHECK init %d %s 0x%x", 42, "text", 0xbeefu);
}

void dbgcheck_update(void) {
    dbg_frame++;
    if (dbg_frame % 30 == 0) {
        prg32_debug("DBGCHECK frame %u", (unsigned)dbg_frame);
        prg32_debug("DBGCHECK long %s%s%s%s%s",
                    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                    "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
                    "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc",
                    "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd",
                    "END-NOT-SHOWN");
        prg32_debug(0);
    }
}

void dbgcheck_draw(void) {
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "DEBUG CHECK", PRG32_COLOR_WHITE, 0);
}
