#ifndef PRG32_HID_MOUSE_H
#define PRG32_HID_MOUSE_H

/* USB HID mice turned into the PRG32 axes and buttons
 * (docs/hardware/usb_keyboard_mouse.md).
 *
 * A mouse reports movement, not a position: each report says how far it moved
 * since the last one, and a still mouse sends nothing. The movement is added
 * up over windows of PRG32_HID_MOUSE_WINDOW_MS, and the axes read the
 * movement of the current or the last window, whichever is larger, scaled so
 * that PRG32_HID_MOUSE_FULL_COUNTS counts in a window is full deflection
 * (127). Two windows without movement bring the axes back to 0, as a released
 * stick. Moving past half deflection presses the direction, like a stick.
 *
 * Buttons: left A, right B, middle SELECT, back L, forward R. The wheel
 * moves no button or axis.
 *
 * Each report's own movement (X, Y, and the wheel) and buttons are also kept
 * as they are, for prg32_read_mouse() (ABI 1.16): the USB host driver adds
 * them to the firmware's mouse movement (prg32_mouse_move).
 *
 * No I/O and no lock: the USB host driver (prg32_usb_hid.c, ESP32-P4 only)
 * feeds it reports with their arrival time, and
 * tests/test_hid_keyboard_mouse.py runs it on a computer. */

#include <stddef.h>
#include <stdint.h>

#include "prg32_hid_descriptor.h"

/* Mouse buttons read: left, right, middle, back, forward. */
#define PRG32_HID_MOUSE_BUTTONS 5

/* Movement window, and the counts in one window that read as full
 * deflection. A first value, to be tuned on the board: 24 counts in 25 ms is
 * about 2.4 cm/s on an 800 dpi mouse. */
#define PRG32_HID_MOUSE_WINDOW_MS 25u
#define PRG32_HID_MOUSE_FULL_COUNTS 24
/* Counts in a window that still read 0 (sensor jitter). */
#define PRG32_HID_MOUSE_DEADZONE_COUNTS 1
/* Axis value that presses a direction (the controller's half deflection). */
#define PRG32_HID_MOUSE_DIRECTION_THRESHOLD 64

/* What the report descriptor says about one mouse. */
typedef struct {
    int valid;              /* a Mouse collection with X and Y */
    int uses_report_ids;
    uint8_t report_id;
    prg32_hid_field_t x;    /* relative movement */
    prg32_hid_field_t y;
    prg32_hid_field_t wheel;    /* relative, 0 bits when the mouse has none */
    prg32_hid_field_t buttons[PRG32_HID_MOUSE_BUTTONS];
} prg32_hid_mouse_layout_t;

/* The mouse after its latest report. Only the decoder writes it. */
typedef struct {
    uint32_t buttons;       /* PRG32_BTN_* of the mouse buttons */
    uint32_t window_ms;     /* start of the current window */
    int32_t x_counts;       /* movement in the current window */
    int32_t y_counts;
    int32_t last_x_counts;  /* movement in the window before it */
    int32_t last_y_counts;
    int started;            /* a report has arrived */
    /* The latest report as sent, for prg32_read_mouse(). */
    int32_t report_dx;
    int32_t report_dy;
    int32_t report_wheel;   /* + away from the user, as sent */
    uint8_t mouse_buttons;  /* PRG32_MOUSE_* down */
} prg32_hid_mouse_state_t;

/* Read a report descriptor. Returns 1 and fills layout when it holds a
 * top-level Generic Desktop Mouse application collection with relative X and
 * Y; returns 0 (layout->valid = 0) otherwise. */
int prg32_hid_mouse_parse(const uint8_t *desc, size_t len, prg32_hid_mouse_layout_t *layout);

/* Add one input report, received at now_ms, to state (zero before the
 * first). Returns 1 when it was the mouse's report, 0 otherwise. */
int prg32_hid_mouse_decode(const prg32_hid_mouse_layout_t *layout,
                           const uint8_t *report, size_t len, uint32_t now_ms,
                           prg32_hid_mouse_state_t *state);

/* The axes at now_ms (-127..127, +y down) from a state, without changing it:
 * the reader and the decoder run in different tasks. */
void prg32_hid_mouse_axes(const prg32_hid_mouse_state_t *state, uint32_t now_ms,
                          int *out_x, int *out_y);

/* Buttons and directions at now_ms (PRG32_BTN_* mask). */
uint32_t prg32_hid_mouse_buttons(const prg32_hid_mouse_state_t *state, uint32_t now_ms);

/* The report descriptor of the boot mouse (HID 1.11, appendix B.2). */
extern const uint8_t PRG32_HID_BOOT_MOUSE_DESCRIPTOR[];
extern const size_t PRG32_HID_BOOT_MOUSE_DESCRIPTOR_SIZE;

#endif
