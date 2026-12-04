#ifndef PRG32_HID_GAMEPAD_H
#define PRG32_HID_GAMEPAD_H

/* USB HID game controllers turned into the PRG32 button mask and axes
 * (docs/hardware/usb_gamepad.md).
 *
 * A HID device describes its reports in a report descriptor. This file reads
 * that descriptor once, when the controller is plugged in, and records where
 * the X and Y axes, the hat switch, the D-pad, and the buttons sit in the
 * input report. Each input report is then decoded with that layout.
 *
 * Like prg32_input_common.c, it does no I/O and takes no lock: the USB host
 * driver (prg32_usb_hid.c, ESP32-P4 only) feeds it descriptors and reports,
 * and tests/test_hid_gamepad.py runs it on a computer. Every loop is bounded
 * by the descriptor or report length, so a malformed descriptor can only be
 * refused, never read past its end. */

#include <stddef.h>
#include <stdint.h>

/* HID buttons 1..16 are mapped; higher button numbers are ignored. */
#define PRG32_HID_MAX_BUTTONS 16

/* Axis dead zone and direction threshold, in -127..127 units. A worn
 * controller rarely rests exactly at its centre, so the dead zone is wider
 * than the analog stick's default. */
#define PRG32_HID_AXIS_DEADZONE 24
#define PRG32_HID_DIRECTION_THRESHOLD 64

/* Where one value sits in an input report. bit_size 0 means "not present". */
typedef struct {
    uint16_t bit_offset;    /* from the first byte after the report ID */
    uint8_t bit_size;       /* 1..32 */
    int32_t logical_min;
    int32_t logical_max;
} prg32_hid_field_t;

/* What the report descriptor says about one game controller. */
typedef struct {
    int valid;              /* a Joystick or Gamepad collection with inputs */
    int uses_report_ids;    /* every report starts with a report ID byte */
    uint8_t report_id;      /* the ID of the controller's input report */
    uint16_t usage;         /* 0x04 Joystick or 0x05 Gamepad */
    prg32_hid_field_t x;
    prg32_hid_field_t y;
    prg32_hid_field_t hat;
    prg32_hid_field_t dpad[4];                    /* up, down, right, left */
    prg32_hid_field_t buttons[PRG32_HID_MAX_BUTTONS]; /* HID button 1 = [0] */
    uint8_t button_count;   /* highest HID button number found, up to 16 */
    /* PRG32 bit of each HID button ([0] = button 1): the generic table after
     * parsing, or a known controller's table (prg32_hid_gamepad_use_device). */
    uint32_t button_map[PRG32_HID_MAX_BUTTONS];
} prg32_hid_gamepad_layout_t;

/* The controller after its latest report. */
typedef struct {
    uint32_t buttons;       /* PRG32_BTN_* mask, directions included */
    int x;                  /* -127 (left) .. 127 (right), 0 at rest */
    int y;                  /* -127 (up) .. 127 (down), 0 at rest */
    int has_axes;           /* the controller has an X and a Y axis */
    uint32_t axis_directions; /* directions from the axes alone (hysteresis) */
} prg32_hid_gamepad_state_t;

/* Read a report descriptor. Returns 1 and fills layout when the descriptor
 * holds a Generic Desktop Joystick or Gamepad application collection with at
 * least one mapped input; returns 0 (layout->valid = 0) otherwise, for
 * keyboards, mice, and malformed descriptors. Only the first such
 * collection is used. */
int prg32_hid_gamepad_parse(const uint8_t *desc, size_t len,
                            prg32_hid_gamepad_layout_t *layout);

/* Decode one input report into state. state must hold the previous state
 * (zero before the first report): its axis_directions give the axis
 * hysteresis. Returns 1 when the report was the controller's input report and
 * state was updated, 0 when it was another report and state is unchanged. */
int prg32_hid_gamepad_decode(const prg32_hid_gamepad_layout_t *layout,
                             const uint8_t *report, size_t len,
                             prg32_hid_gamepad_state_t *state);

/* The PRG32 button of HID button number (1..16) on a controller with
 * button_count buttons in the generic table; 0 when the button is not mapped. */
uint32_t prg32_hid_gamepad_button_bit(int hid_button, int button_count);

/* Use the button table of a known controller, found by its USB vendor and
 * product ID, in place of the generic one. Returns the controller's name, or
 * NULL (layout unchanged) when the controller is not in the table. Call it
 * after prg32_hid_gamepad_parse(). */
const char *prg32_hid_gamepad_use_device(prg32_hid_gamepad_layout_t *layout,
                                         uint16_t vendor_id, uint16_t product_id);

#endif
