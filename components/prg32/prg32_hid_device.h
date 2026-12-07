#ifndef PRG32_HID_DEVICE_H
#define PRG32_HID_DEVICE_H

/* One HID device as PRG32 reads it, whatever carries its reports: a USB HID
 * interface (prg32_usb_hid.c) or a Bluetooth LE HID device
 * (prg32_ble_hid.c). Its report descriptor can describe a game controller,
 * a keyboard, a mouse, or a keyboard and a mouse (a wireless receiver, or a
 * Bluetooth keyboard with a touchpad); each part that is present decodes
 * the reports with its report ID.
 *
 * The decoders are prg32_hid_gamepad.c, prg32_hid_keyboard.c, and
 * prg32_hid_mouse.c. Like them, this file does no I/O and takes no lock: the
 * driver keeps one state per device, decodes each report into a copy, and
 * publishes the copy under its own lock. tests/test_hid_device.py runs it on
 * a computer. See docs/hardware/usb_keyboard_mouse.md and
 * docs/hardware/ble_hid.md. */

#include <stddef.h>
#include <stdint.h>

#include "prg32_hid_gamepad.h"
#include "prg32_hid_keyboard.h"
#include "prg32_hid_mouse.h"

/* What a report descriptor holds; a part not present has valid = 0. */
typedef struct {
    prg32_hid_gamepad_layout_t pad;
    prg32_hid_keyboard_layout_t keyboard;
    prg32_hid_mouse_layout_t mouse;
} prg32_hid_device_layout_t;

/* The device after its latest report. Zero before the first. */
typedef struct {
    prg32_hid_gamepad_state_t pad;
    uint32_t keyboard_buttons;      /* PRG32_BTN_* of the keys down */
    prg32_hid_mouse_state_t mouse;
} prg32_hid_device_state_t;

/* What one report did (prg32_hid_device_decode's return value). */
#define PRG32_HID_DEVICE_PAD 0x01u      /* the controller's report */
#define PRG32_HID_DEVICE_KEYBOARD 0x02u /* the keyboard's report */
#define PRG32_HID_DEVICE_MOUSE 0x04u    /* the mouse's report */
#define PRG32_HID_DEVICE_CHANGED 0x08u  /* buttons, axes, or movement changed */

/* Read a report descriptor into layout. Returns 1 when it holds a game
 * controller, a keyboard, or a mouse; 0 otherwise. */
int prg32_hid_device_parse(const uint8_t *desc, size_t len,
                           prg32_hid_device_layout_t *layout);

/* Decode one input report, received at now_ms, into state. The characters
 * of newly pressed keys go to typed (up to max_typed, for prg32_read_key)
 * and their count to *typed_count; text keeps the keys down between
 * reports. Returns PRG32_HID_DEVICE_* bits, 0 for a report of no part. The
 * mouse's own movement is state->mouse.report_dx, _dy and _wheel when the
 * PRG32_HID_DEVICE_MOUSE bit is set. */
uint32_t prg32_hid_device_decode(const prg32_hid_device_layout_t *layout,
                                 const uint8_t *report, size_t len, uint32_t now_ms,
                                 prg32_hid_device_state_t *state,
                                 prg32_hid_keyboard_text_t *text,
                                 uint16_t *typed, int max_typed, int *typed_count);

/* The PRG32_BTN_* mask of a device at now_ms: its controller's buttons and
 * directions, its keyboard's keys, and its mouse's buttons and directions. */
uint32_t prg32_hid_device_buttons(const prg32_hid_device_layout_t *layout,
                                  const prg32_hid_device_state_t *state, uint32_t now_ms);

/* Whether the descriptor's reports start with a report ID byte. A USB
 * report carries that byte; a Bluetooth LE HID report does not (each report
 * is its own characteristic, with the ID in its Report Reference). */
int prg32_hid_device_uses_report_ids(const prg32_hid_device_layout_t *layout);

/* A Bluetooth LE input report as the decoders read it: the report ID byte
 * first when the descriptor uses report IDs, then the data, cut to
 * out_size. Returns the length written to out. */
size_t prg32_hid_device_ble_report(const prg32_hid_device_layout_t *layout,
                                   uint8_t report_id, const uint8_t *data, size_t len,
                                   uint8_t *out, size_t out_size);

#endif
