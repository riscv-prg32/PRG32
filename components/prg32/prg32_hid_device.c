/* One HID device as PRG32 reads it (prg32_hid_device.h): the parse and
 * decode steps that the USB and the Bluetooth LE drivers share. No I/O and
 * no lock. */
#include "prg32_hid_device.h"

#include <string.h>

int prg32_hid_device_parse(const uint8_t *desc, size_t len,
                           prg32_hid_device_layout_t *layout) {
    int has_pad = prg32_hid_gamepad_parse(desc, len, &layout->pad);
    int has_keyboard = prg32_hid_keyboard_parse(desc, len, &layout->keyboard);
    int has_mouse = prg32_hid_mouse_parse(desc, len, &layout->mouse);
    return has_pad || has_keyboard || has_mouse;
}

uint32_t prg32_hid_device_decode(const prg32_hid_device_layout_t *layout,
                                 const uint8_t *report, size_t len, uint32_t now_ms,
                                 prg32_hid_device_state_t *state,
                                 prg32_hid_keyboard_text_t *text,
                                 uint16_t *typed, int max_typed, int *typed_count) {
    uint32_t result = 0;
    /* A report belongs to one part of the device: the report ID tells
     * which, and the other decoders return 0. */
    prg32_hid_gamepad_state_t pad = state->pad;
    if (prg32_hid_gamepad_decode(&layout->pad, report, len, &pad)) {
        result |= PRG32_HID_DEVICE_PAD;
        if (pad.buttons != state->pad.buttons || pad.x != state->pad.x ||
            pad.y != state->pad.y) {
            result |= PRG32_HID_DEVICE_CHANGED;
        }
        state->pad = pad;
    }
    uint32_t keys = state->keyboard_buttons;
    if (prg32_hid_keyboard_decode(&layout->keyboard, report, len, &keys)) {
        result |= PRG32_HID_DEVICE_KEYBOARD;
        if (keys != state->keyboard_buttons) {
            result |= PRG32_HID_DEVICE_CHANGED;
        }
        state->keyboard_buttons = keys;
    }
    /* Newly pressed keys also become typed characters (ABI 1.16). */
    int count = prg32_hid_keyboard_typed(&layout->keyboard, report, len, text, typed,
                                         max_typed);
    if (typed_count) {
        *typed_count = count;
    }
    prg32_hid_mouse_state_t mouse = state->mouse;
    if (prg32_hid_mouse_decode(&layout->mouse, report, len, now_ms, &mouse)) {
        result |= PRG32_HID_DEVICE_MOUSE;
        if (mouse.buttons != state->mouse.buttons || mouse.report_dx != 0 ||
            mouse.report_dy != 0) {
            result |= PRG32_HID_DEVICE_CHANGED;
        }
        state->mouse = mouse;
    }
    return result;
}

uint32_t prg32_hid_device_buttons(const prg32_hid_device_layout_t *layout,
                                  const prg32_hid_device_state_t *state, uint32_t now_ms) {
    uint32_t buttons = state->pad.buttons | state->keyboard_buttons;
    if (layout->mouse.valid) {
        buttons |= prg32_hid_mouse_buttons(&state->mouse, now_ms);
    }
    return buttons;
}

int prg32_hid_device_uses_report_ids(const prg32_hid_device_layout_t *layout) {
    return (layout->pad.valid && layout->pad.uses_report_ids) ||
           (layout->keyboard.valid && layout->keyboard.uses_report_ids) ||
           (layout->mouse.valid && layout->mouse.uses_report_ids);
}

size_t prg32_hid_device_ble_report(const prg32_hid_device_layout_t *layout,
                                   uint8_t report_id, const uint8_t *data, size_t len,
                                   uint8_t *out, size_t out_size) {
    size_t used = 0;
    if (out_size == 0) {
        return 0;
    }
    if (prg32_hid_device_uses_report_ids(layout)) {
        out[used++] = report_id;
    }
    size_t room = out_size - used;
    size_t copy = len < room ? len : room;
    if (copy > 0 && data != NULL) {
        memcpy(out + used, data, copy);
    }
    return used + copy;
}
