#pragma once

#include <stdint.h>

/* One input snapshot per frame (Phase E increment 8, firmware-internal, not
 * in the cartridge ABI; docs/software/framework_manual.md#one-snapshot-per-frame).
 *
 * The main loop calls prg32_input_frame_begin() before a cartridge's init,
 * update, and draw, and prg32_input_frame_end() after them. In between, on
 * that task, prg32_input_read(), prg32_input_read_player(),
 * prg32_input_read_menu(), prg32_input_axis_x(), and prg32_input_axis_y()
 * return the snapshot: the button register and the axes read once, together,
 * so a cartridge never sees buttons from before a change and an axis from
 * after it. Other tasks, and every call outside a frame, read live. */

/* Read the controller and the analog axes once; returns the register. */
uint32_t prg32_input_frame_begin(void);

/* Stop returning the snapshot. */
void prg32_input_frame_end(void);

/* prg32_input_read_menu() read live, for firmware loops that wait for input
 * (setup menus, text entry, prg32_input_wait_released()). Called on the
 * frame's task during a frame, it also refreshes the snapshot, so a cartridge
 * that called such a loop reads the input as the loop left it. */
uint32_t prg32_input_menu_live(void);
