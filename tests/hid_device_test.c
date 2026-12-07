/* Host test of prg32_hid_device.c, run by tests/test_hid_device.py: one HID
 * device's report map read into its parts, and its reports decoded as the
 * USB driver (a report with its ID byte) and the Bluetooth LE driver (the ID
 * apart, put back by prg32_hid_device_ble_report) pass them. Exits non-zero
 * on the first failure. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "prg32.h"
#include "prg32_hid_device.h"

static int failures;

#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, \
                    #cond);                                                 \
            failures++;                                                     \
        }                                                                   \
    } while (0)

/* A keyboard with a touchpad, as Bluetooth keyboards often are: keyboard
 * (report ID 1: modifiers, six-key array) and mouse (ID 2: five buttons,
 * 12-bit X and Y, 8-bit wheel). The same shape as the wireless receiver of
 * tests/hid_keyboard_mouse_test.c. */
static const uint8_t COMBO_DESC[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x26, 0xFF, 0x00,
    0x19, 0x00, 0x2A, 0xFF, 0x00, 0x81, 0x00,
    0xC0,
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x02, 0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01,
    0x95, 0x05, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x03, 0x81, 0x01,
    0x05, 0x01, 0x16, 0x01, 0xF8, 0x26, 0xFF, 0x07, 0x75, 0x0C, 0x95, 0x02,
    0x09, 0x30, 0x09, 0x31, 0x81, 0x06,
    0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x09, 0x38, 0x81, 0x06,
    0xC0, 0xC0,
};

/* A gamepad without report IDs: eight buttons, then 8-bit X and Y. */
static const uint8_t PAD_DESC[] = {
    0x05, 0x01, 0x09, 0x05, 0xA1, 0x01,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x08, 0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7F,
    0x75, 0x08, 0x95, 0x02, 0x81, 0x02,
    0xC0,
};

/* Consumer controls only (media keys): nothing PRG32 reads. */
static const uint8_t MEDIA_DESC[] = {
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x03,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08,
    0x09, 0xE9, 0x09, 0xEA, 0x09, 0xE2, 0x09, 0xCD,
    0x09, 0xB5, 0x09, 0xB6, 0x09, 0xB7, 0x09, 0xB0, 0x81, 0x02,
    0xC0,
};

typedef struct {
    prg32_hid_device_layout_t layout;
    prg32_hid_device_state_t state;
    prg32_hid_keyboard_text_t text;
} device_t;

/* Decode a Bluetooth LE report (ID apart) as prg32_ble_hid.c does. */
static uint32_t ble_decode(device_t *d, uint8_t report_id, const uint8_t *data, size_t len,
                           uint32_t now_ms, uint16_t *typed, int *typed_count) {
    uint8_t report[65];
    size_t length = prg32_hid_device_ble_report(&d->layout, report_id, data, len, report,
                                                sizeof(report));
    return prg32_hid_device_decode(&d->layout, report, length, now_ms, &d->state, &d->text,
                                   typed, PRG32_HID_KEYBOARD_ARRAY_MAX, typed_count);
}

static void test_keyboard_with_touchpad(void) {
    device_t d;
    memset(&d, 0, sizeof(d));
    CHECK(prg32_hid_device_parse(COMBO_DESC, sizeof(COMBO_DESC), &d.layout) == 1);
    CHECK(d.layout.keyboard.valid && d.layout.mouse.valid && !d.layout.pad.valid);
    CHECK(prg32_hid_device_uses_report_ids(&d.layout));

    uint16_t typed[PRG32_HID_KEYBOARD_ARRAY_MAX];
    int count = -1;
    /* Z pressed (usage 0x1D): the A button, and 'z' typed. */
    const uint8_t z_down[] = {0x00, 0x1D, 0, 0, 0, 0, 0};
    uint32_t r = ble_decode(&d, 1, z_down, sizeof(z_down), 100, typed, &count);
    CHECK(r == (PRG32_HID_DEVICE_KEYBOARD | PRG32_HID_DEVICE_CHANGED));
    CHECK(count == 1 && typed[0] == 'z');
    CHECK(prg32_hid_device_buttons(&d.layout, &d.state, 100) == PRG32_BTN_A);

    /* The same report again: nothing changed, nothing typed. */
    r = ble_decode(&d, 1, z_down, sizeof(z_down), 110, typed, &count);
    CHECK(r == PRG32_HID_DEVICE_KEYBOARD);
    CHECK(count == 0);

    /* Touchpad: left button and 20 counts right (12-bit X = 20, Y = 0). */
    const uint8_t move[] = {0x01, 0x14, 0x00, 0x00, 0x00};
    r = ble_decode(&d, 2, move, sizeof(move), 120, typed, &count);
    CHECK(r == (PRG32_HID_DEVICE_MOUSE | PRG32_HID_DEVICE_CHANGED));
    CHECK(d.state.mouse.report_dx == 20 && d.state.mouse.report_dy == 0);
    CHECK(d.state.mouse.mouse_buttons == PRG32_MOUSE_LEFT);
    CHECK(count == 0);
    /* The key is still down; the mouse adds A (left) and RIGHT. */
    CHECK(prg32_hid_device_buttons(&d.layout, &d.state, 120) ==
          (PRG32_BTN_A | PRG32_BTN_RIGHT));

    /* Key released: the keyboard part changes, the mouse keeps its state. */
    const uint8_t up[] = {0x00, 0, 0, 0, 0, 0, 0};
    r = ble_decode(&d, 1, up, sizeof(up), 130, typed, &count);
    CHECK(r == (PRG32_HID_DEVICE_KEYBOARD | PRG32_HID_DEVICE_CHANGED));
    CHECK(d.state.keyboard_buttons == 0);
    CHECK(d.state.mouse.mouse_buttons == PRG32_MOUSE_LEFT);

    /* A report ID no part has (a battery or vendor report): nothing. */
    prg32_hid_device_state_t before = d.state;
    r = ble_decode(&d, 9, up, sizeof(up), 140, typed, &count);
    CHECK(r == 0);
    CHECK(memcmp(&before, &d.state, sizeof(before)) == 0);

    /* The USB form of the same keyboard report (ID first) decodes the same. */
    device_t u;
    memset(&u, 0, sizeof(u));
    CHECK(prg32_hid_device_parse(COMBO_DESC, sizeof(COMBO_DESC), &u.layout) == 1);
    const uint8_t usb_z[] = {0x01, 0x00, 0x1D, 0, 0, 0, 0, 0};
    r = prg32_hid_device_decode(&u.layout, usb_z, sizeof(usb_z), 100, &u.state, &u.text,
                                typed, PRG32_HID_KEYBOARD_ARRAY_MAX, &count);
    CHECK(r == (PRG32_HID_DEVICE_KEYBOARD | PRG32_HID_DEVICE_CHANGED));
    CHECK(u.state.keyboard_buttons == PRG32_BTN_A && count == 1);
}

static void test_gamepad_without_ids(void) {
    device_t d;
    memset(&d, 0, sizeof(d));
    CHECK(prg32_hid_device_parse(PAD_DESC, sizeof(PAD_DESC), &d.layout) == 1);
    CHECK(d.layout.pad.valid && !d.layout.keyboard.valid && !d.layout.mouse.valid);
    CHECK(!prg32_hid_device_uses_report_ids(&d.layout));

    /* Without report IDs no byte is put in front of the data. */
    const uint8_t data[] = {0x01, 0x7F, 0x00};
    uint8_t report[8];
    CHECK(prg32_hid_device_ble_report(&d.layout, 0, data, sizeof(data), report,
                                      sizeof(report)) == sizeof(data));
    CHECK(memcmp(report, data, sizeof(data)) == 0);

    uint16_t typed[PRG32_HID_KEYBOARD_ARRAY_MAX];
    int count = -1;
    uint32_t r = ble_decode(&d, 0, data, sizeof(data), 100, typed, &count);
    CHECK(r == (PRG32_HID_DEVICE_PAD | PRG32_HID_DEVICE_CHANGED));
    CHECK(count == 0);
    CHECK(d.state.pad.x == 127 && d.state.pad.y == 0 && d.state.pad.has_axes);
    uint32_t buttons = prg32_hid_device_buttons(&d.layout, &d.state, 100);
    CHECK((buttons & PRG32_BTN_RIGHT) != 0);
    CHECK((buttons & ~(uint32_t)(PRG32_BTN_RIGHT | PRG32_BTN_LEFT | PRG32_BTN_UP |
                                 PRG32_BTN_DOWN)) != 0);  /* button 1 maps */
    r = ble_decode(&d, 0, data, sizeof(data), 110, typed, &count);
    CHECK(r == PRG32_HID_DEVICE_PAD);
}

static void test_nothing_to_read(void) {
    device_t d;
    memset(&d, 0, sizeof(d));
    CHECK(prg32_hid_device_parse(MEDIA_DESC, sizeof(MEDIA_DESC), &d.layout) == 0);
    CHECK(!d.layout.pad.valid && !d.layout.keyboard.valid && !d.layout.mouse.valid);
    uint8_t garbage[3] = {0x03, 0xFF, 0xFF};
    uint16_t typed[PRG32_HID_KEYBOARD_ARRAY_MAX];
    int count = -1;
    CHECK(prg32_hid_device_decode(&d.layout, garbage, sizeof(garbage), 0, &d.state, &d.text,
                                  typed, PRG32_HID_KEYBOARD_ARRAY_MAX, &count) == 0);
    CHECK(count == 0);
    CHECK(prg32_hid_device_buttons(&d.layout, &d.state, 0) == 0);
}

static void test_ble_report_bounds(void) {
    prg32_hid_device_layout_t layout;
    memset(&layout, 0, sizeof(layout));
    CHECK(prg32_hid_device_parse(COMBO_DESC, sizeof(COMBO_DESC), &layout) == 1);
    uint8_t data[100];
    for (size_t i = 0; i < sizeof(data); ++i) {
        data[i] = (uint8_t)i;
    }
    /* A report longer than the buffer is cut after the ID byte. */
    uint8_t out[8];
    CHECK(prg32_hid_device_ble_report(&layout, 2, data, sizeof(data), out, sizeof(out)) ==
          sizeof(out));
    CHECK(out[0] == 2 && out[1] == 0 && out[7] == 6);
    /* No room at all, an empty report, and no data pointer. */
    CHECK(prg32_hid_device_ble_report(&layout, 2, data, sizeof(data), out, 0) == 0);
    CHECK(prg32_hid_device_ble_report(&layout, 2, data, 0, out, sizeof(out)) == 1);
    CHECK(prg32_hid_device_ble_report(&layout, 2, NULL, 0, out, sizeof(out)) == 1);
}

int main(void) {
    test_keyboard_with_touchpad();
    test_gamepad_without_ids();
    test_nothing_to_read();
    test_ble_report_bounds();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("hid_device_test: all checks passed\n");
    return 0;
}
