#include "prg32.h"

/* Input arbitration probe (Phase E increment 6): every frame it reads the
 * button register and both axes, and records each change (frame, buttons,
 * axis_x, axis_y), up to 48, in save slot 0. The host
 * (arbitration_probe.py) presses keys from two sources at once, the QEMU
 * keyboard and the device protocol's KEY message, and reads the save back. */

#define MAX_CHANGES 48

typedef struct {
    uint32_t frame;
    uint32_t buttons;
    int32_t axis_x;
    int32_t axis_y;
} change_t;

typedef struct {
    uint32_t magic;            /* 'ARB1' */
    uint32_t count;            /* changes seen */
    change_t changes[MAX_CHANGES];
} arbitration_record_t;

static arbitration_record_t rec;
static uint32_t s_frame;
static uint32_t s_saved;
static change_t s_last;

void arbitration_probe_init(void) {
    rec.magic = 0x31425241u;
    prg32_save_write(0, 1, &rec, sizeof(rec));
}

void arbitration_probe_update(void) {
    change_t now;
    now.frame = ++s_frame;
    now.buttons = prg32_input_read();
    now.axis_x = prg32_input_axis_x();
    now.axis_y = prg32_input_axis_y();
    if (now.buttons != s_last.buttons || now.axis_x != s_last.axis_x ||
        now.axis_y != s_last.axis_y) {
        if (rec.count < MAX_CHANGES) {
            rec.changes[rec.count] = now;
        }
        rec.count++;
        s_last = now;
    }
    if (rec.count != s_saved) {
        s_saved = rec.count;
        prg32_save_write(0, 1, &rec, sizeof(rec));
    }
}

void arbitration_probe_draw(void) {
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "PRG32 INPUT ARBITRATION PROBE", PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
}
