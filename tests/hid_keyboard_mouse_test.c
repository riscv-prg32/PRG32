/* Host test of prg32_hid_keyboard.c and prg32_hid_mouse.c, run by
 * tests/test_hid_keyboard_mouse.py.
 *
 * The descriptors follow shapes real devices send: the boot keyboard and boot
 * mouse of HID 1.11 appendix B, an n-key-rollover keyboard with a key bitmap
 * and a report ID, a wireless receiver with a keyboard (ID 1) and a mouse
 * with 12-bit axes and a wheel (ID 2) in one interface, and a game
 * controller, which neither decoder may take. Exits non-zero on the first
 * failure. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "prg32.h"
#include "prg32_hid_gamepad.h"
#include "prg32_hid_keyboard.h"
#include "prg32_hid_mouse.h"
#include "prg32_input_common.h"

static int failures;

#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, \
                    #cond);                                                 \
            failures++;                                                     \
        }                                                                   \
    } while (0)

#define DIRS (PRG32_BTN_LEFT | PRG32_BTN_RIGHT | PRG32_BTN_UP | PRG32_BTN_DOWN)

/* N-key rollover keyboard: report ID 3, modifier bits, then one bit for each
 * key code 0x00..0x67 (104 bits). */
static const uint8_t NKRO_DESC[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x03,
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x19, 0x00, 0x29, 0x67, 0x95, 0x68, 0x81, 0x02,
    0xC0,
};

/* Wireless receiver: keyboard (ID 1, six-key array) and mouse (ID 2: five
 * buttons, 12-bit X and Y, 8-bit wheel) in one interface. */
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

/* A gamepad: neither a keyboard nor a mouse. */
static const uint8_t PAD_DESC[] = {
    0x05, 0x01, 0x09, 0x05, 0xA1, 0x01,
    0x09, 0x30, 0x09, 0x31, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x02,
    0x81, 0x02,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x08, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0xC0,
};

/* A pen tablet: absolute X and Y in a Mouse collection, not movement. */
static const uint8_t ABSOLUTE_DESC[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01,
    0x09, 0x30, 0x09, 0x31, 0x15, 0x00, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x02,
    0x81, 0x02, 0xC0,
};

static void test_key_table(void) {
    /* The QEMU keyboard mapper's keys (docs/usage/qemu.md). */
    CHECK(prg32_hid_keyboard_key_bit(0x52) == PRG32_BTN_UP);
    CHECK(prg32_hid_keyboard_key_bit(0x51) == PRG32_BTN_DOWN);
    CHECK(prg32_hid_keyboard_key_bit(0x50) == PRG32_BTN_LEFT);
    CHECK(prg32_hid_keyboard_key_bit(0x4F) == PRG32_BTN_RIGHT);
    CHECK(prg32_hid_keyboard_key_bit(0x1A) == PRG32_BTN_UP);      /* W */
    CHECK(prg32_hid_keyboard_key_bit(0x04) == PRG32_BTN_LEFT);    /* A */
    CHECK(prg32_hid_keyboard_key_bit(0x16) == PRG32_BTN_DOWN);    /* S */
    CHECK(prg32_hid_keyboard_key_bit(0x07) == PRG32_BTN_RIGHT);   /* D */
    CHECK(prg32_hid_keyboard_key_bit(0x28) == PRG32_BTN_SELECT);  /* Enter */
    CHECK(prg32_hid_keyboard_key_bit(0x2C) == PRG32_BTN_SELECT);  /* Space */
    CHECK(prg32_hid_keyboard_key_bit(0x0B) == PRG32_BTN_A);       /* H */
    CHECK(prg32_hid_keyboard_key_bit(0x1D) == PRG32_BTN_A);       /* Z */
    CHECK(prg32_hid_keyboard_key_bit(0x0D) == PRG32_BTN_B);       /* J */
    CHECK(prg32_hid_keyboard_key_bit(0x1B) == PRG32_BTN_B);       /* X */
    CHECK(prg32_hid_keyboard_key_bit(0x2A) == PRG32_BTN_B);       /* Backspace */
    CHECK(prg32_hid_keyboard_key_bit(0x29) == PRG32_BTN_B);       /* Esc */
    CHECK(prg32_hid_keyboard_key_bit(0x0E) == PRG32_BTN_C);       /* K */
    CHECK(prg32_hid_keyboard_key_bit(0x06) == PRG32_BTN_C);       /* C */
    CHECK(prg32_hid_keyboard_key_bit(0x0F) == PRG32_BTN_D);       /* L */
    CHECK(prg32_hid_keyboard_key_bit(0x19) == PRG32_BTN_D);       /* V */
    CHECK(prg32_hid_keyboard_key_bit(0x14) == PRG32_BTN_L);       /* Q */
    CHECK(prg32_hid_keyboard_key_bit(0x08) == PRG32_BTN_R);       /* E */
    CHECK(prg32_hid_keyboard_key_bit(0x05) == 0);                 /* B: none */
    CHECK(prg32_hid_keyboard_key_bit(0xE1) == 0);                 /* Shift */
}

static void test_boot_keyboard(void) {
    prg32_hid_keyboard_layout_t layout;
    CHECK(prg32_hid_keyboard_parse(PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR,
                                   PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR_SIZE, &layout) == 1);
    CHECK(layout.valid && !layout.uses_report_ids);
    CHECK(layout.array.bit_offset == 16 && layout.array.bit_size == 8);
    CHECK(layout.array_count == 6 && layout.array_usage_min == 0);

    uint32_t buttons = 0xFFFF;
    uint8_t none[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(prg32_hid_keyboard_decode(&layout, none, sizeof(none), &buttons) == 1);
    CHECK(buttons == 0);

    /* Left Shift held (not mapped), Up arrow, Z, and B (not mapped). */
    uint8_t keys[8] = {0x02, 0, 0x52, 0x1D, 0x05, 0, 0, 0};
    CHECK(prg32_hid_keyboard_decode(&layout, keys, sizeof(keys), &buttons) == 1);
    CHECK(buttons == (PRG32_BTN_UP | PRG32_BTN_A));

    /* Opposite keys both down: both bits, the digital axis then reads 0. */
    uint8_t both[8] = {0, 0, 0x50, 0x4F, 0, 0, 0, 0};
    CHECK(prg32_hid_keyboard_decode(&layout, both, sizeof(both), &buttons) == 1);
    CHECK(buttons == (PRG32_BTN_LEFT | PRG32_BTN_RIGHT));

    /* Rollover: every entry ErrorRollOver; the last good keys stay. */
    uint8_t rollover[8] = {0, 0, 1, 1, 1, 1, 1, 1};
    CHECK(prg32_hid_keyboard_decode(&layout, rollover, sizeof(rollover), &buttons) == 0);
    CHECK(buttons == (PRG32_BTN_LEFT | PRG32_BTN_RIGHT));

    /* Release all. */
    CHECK(prg32_hid_keyboard_decode(&layout, none, sizeof(none), &buttons) == 1);
    CHECK(buttons == 0);

    /* A short report: entries past the end are no keys. */
    uint8_t short_report[3] = {0, 0, 0x2C};
    CHECK(prg32_hid_keyboard_decode(&layout, short_report, sizeof(short_report),
                                    &buttons) == 1);
    CHECK(buttons == PRG32_BTN_SELECT);

    /* A boot keyboard is not a mouse or a game controller. */
    prg32_hid_mouse_layout_t mouse;
    prg32_hid_gamepad_layout_t pad;
    CHECK(prg32_hid_mouse_parse(PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR,
                                PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR_SIZE, &mouse) == 0);
    CHECK(prg32_hid_gamepad_parse(PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR,
                                  PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR_SIZE, &pad) == 0);
}

static void set_bit(uint8_t *report, int bit) {
    report[bit / 8] |= (uint8_t)(1u << (bit % 8));
}

static void test_nkro_keyboard(void) {
    prg32_hid_keyboard_layout_t layout;
    CHECK(prg32_hid_keyboard_parse(NKRO_DESC, sizeof(NKRO_DESC), &layout) == 1);
    CHECK(layout.uses_report_ids && layout.report_id == 3);
    CHECK(layout.array.bit_size == 0);

    /* Report: ID, modifiers, 13 bytes of key bits (key code k at bit 8 + k). */
    uint8_t report[15];
    memset(report, 0, sizeof(report));
    report[0] = 3;
    set_bit(report + 1, 8 + 0x1A);   /* W */
    set_bit(report + 1, 8 + 0x07);   /* D */
    set_bit(report + 1, 8 + 0x08);   /* E */
    set_bit(report + 1, 8 + 0x29);   /* Esc */
    uint32_t buttons = 0;
    CHECK(prg32_hid_keyboard_decode(&layout, report, sizeof(report), &buttons) == 1);
    CHECK(buttons == (PRG32_BTN_UP | PRG32_BTN_RIGHT | PRG32_BTN_R | PRG32_BTN_B));

    /* Another report ID leaves the buttons alone. */
    report[0] = 4;
    CHECK(prg32_hid_keyboard_decode(&layout, report, sizeof(report), &buttons) == 0);
    CHECK(buttons == (PRG32_BTN_UP | PRG32_BTN_RIGHT | PRG32_BTN_R | PRG32_BTN_B));
}

static void test_boot_mouse(void) {
    prg32_hid_mouse_layout_t layout;
    CHECK(prg32_hid_mouse_parse(PRG32_HID_BOOT_MOUSE_DESCRIPTOR,
                                PRG32_HID_BOOT_MOUSE_DESCRIPTOR_SIZE, &layout) == 1);
    CHECK(layout.valid && !layout.uses_report_ids);
    CHECK(layout.x.bit_offset == 8 && layout.y.bit_offset == 16);
    CHECK(layout.buttons[0].bit_offset == 0 && layout.buttons[2].bit_offset == 2);
    CHECK(layout.buttons[3].bit_size == 0);

    prg32_hid_mouse_state_t state;
    memset(&state, 0, sizeof(state));
    int x = 99;
    int y = 99;
    prg32_hid_mouse_axes(&state, 1000, &x, &y);
    CHECK(x == 0 && y == 0);                     /* no report yet */

    /* Left button, 13 counts right (past half deflection), 1 count up
     * (jitter: 0). */
    uint8_t move[3] = {0x01, 13, 0xFF};
    CHECK(prg32_hid_mouse_decode(&layout, move, sizeof(move), 1000, &state) == 1);
    prg32_hid_mouse_axes(&state, 1000, &x, &y);
    CHECK(x == 13 * 127 / PRG32_HID_MOUSE_FULL_COUNTS && y == 0);
    CHECK(prg32_hid_mouse_buttons(&state, 1000) == (PRG32_BTN_A | PRG32_BTN_RIGHT));

    /* More movement in the same window adds up, and saturates at 127. */
    uint8_t more[3] = {0x00, 40, 0};
    CHECK(prg32_hid_mouse_decode(&layout, more, sizeof(more), 1010, &state) == 1);
    prg32_hid_mouse_axes(&state, 1010, &x, &y);
    CHECK(x == 127);
    CHECK(prg32_hid_mouse_buttons(&state, 1010) == PRG32_BTN_RIGHT);

    /* The mouse stops: the axis holds the last window, then reads 0. */
    prg32_hid_mouse_axes(&state, 1000 + PRG32_HID_MOUSE_WINDOW_MS, &x, &y);
    CHECK(x == 127);
    prg32_hid_mouse_axes(&state, 1000 + 2 * PRG32_HID_MOUSE_WINDOW_MS, &x, &y);
    CHECK(x == 0 && y == 0);
    CHECK(prg32_hid_mouse_buttons(&state, 1000 + 2 * PRG32_HID_MOUSE_WINDOW_MS) == 0);

    /* Small movement down after a pause: down below half deflection. */
    uint8_t down[3] = {0x02, 0, 6};
    CHECK(prg32_hid_mouse_decode(&layout, down, sizeof(down), 2000, &state) == 1);
    prg32_hid_mouse_axes(&state, 2000, &x, &y);
    CHECK(x == 0 && y == 6 * 127 / PRG32_HID_MOUSE_FULL_COUNTS);
    CHECK(prg32_hid_mouse_buttons(&state, 2000) == PRG32_BTN_B);

    /* The clock wraps: windows still end. */
    memset(&state, 0, sizeof(state));
    uint8_t left[3] = {0x00, (uint8_t)-30, 0};
    CHECK(prg32_hid_mouse_decode(&layout, left, sizeof(left), 0xFFFFFFF0u, &state) == 1);
    prg32_hid_mouse_axes(&state, 0xFFFFFFF0u, &x, &y);
    CHECK(x == -127);
    prg32_hid_mouse_axes(&state, 0xFFFFFFF0u + 2 * PRG32_HID_MOUSE_WINDOW_MS, &x, &y);
    CHECK(x == 0);
}

static void test_receiver(void) {
    prg32_hid_keyboard_layout_t keyboard;
    prg32_hid_mouse_layout_t mouse;
    prg32_hid_gamepad_layout_t pad;
    CHECK(prg32_hid_keyboard_parse(COMBO_DESC, sizeof(COMBO_DESC), &keyboard) == 1);
    CHECK(prg32_hid_mouse_parse(COMBO_DESC, sizeof(COMBO_DESC), &mouse) == 1);
    CHECK(prg32_hid_gamepad_parse(COMBO_DESC, sizeof(COMBO_DESC), &pad) == 0);
    CHECK(keyboard.report_id == 1 && mouse.report_id == 2);
    CHECK(mouse.x.bit_size == 12 && mouse.x.bit_offset == 8 && mouse.y.bit_offset == 20);
    CHECK(mouse.buttons[4].bit_offset == 4);

    /* Keyboard report: K down. The mouse ignores it. */
    uint8_t key_report[9] = {1, 0, 0x0E, 0, 0, 0, 0, 0, 0};
    uint32_t buttons = 0;
    prg32_hid_mouse_state_t state;
    memset(&state, 0, sizeof(state));
    CHECK(prg32_hid_keyboard_decode(&keyboard, key_report, sizeof(key_report), &buttons) == 1);
    CHECK(buttons == PRG32_BTN_C);
    CHECK(prg32_hid_mouse_decode(&mouse, key_report, sizeof(key_report), 50, &state) == 0);

    /* Mouse report: forward button; X = -100 (0xF9C), Y = +100 (0x064) as
     * two 12-bit fields from bit 8: bytes 9C, 4F, 06. */
    uint8_t mouse_report[6] = {2, 0x10, 0x9C, 0x4F, 0x06, 0x00};
    CHECK(prg32_hid_mouse_decode(&mouse, mouse_report, sizeof(mouse_report), 60, &state) == 1);
    CHECK(prg32_hid_keyboard_decode(&keyboard, mouse_report, sizeof(mouse_report),
                                    &buttons) == 0);
    int x;
    int y;
    prg32_hid_mouse_axes(&state, 60, &x, &y);
    CHECK(x == -127 && y == 127);
    CHECK(prg32_hid_mouse_buttons(&state, 60) ==
          (PRG32_BTN_R | PRG32_BTN_LEFT | PRG32_BTN_DOWN));
    /* prg32_read_mouse sees the report as sent: 12-bit counts, no wheel. */
    CHECK(state.report_dx == -100 && state.report_dy == 100 && state.report_wheel == 0);
    CHECK(state.mouse_buttons == PRG32_MOUSE_FORWARD);
}

static void test_refused(void) {
    prg32_hid_keyboard_layout_t keyboard;
    prg32_hid_mouse_layout_t mouse;
    CHECK(prg32_hid_keyboard_parse(PAD_DESC, sizeof(PAD_DESC), &keyboard) == 0);
    CHECK(prg32_hid_mouse_parse(PAD_DESC, sizeof(PAD_DESC), &mouse) == 0);
    CHECK(prg32_hid_mouse_parse(ABSOLUTE_DESC, sizeof(ABSOLUTE_DESC), &mouse) == 0);
    CHECK(prg32_hid_keyboard_parse(NULL, 0, &keyboard) == 0);
    CHECK(prg32_hid_mouse_parse(NULL, 0, &mouse) == 0);

    /* Every truncation is refused or parsed, never read past its end (the
     * test runs under AddressSanitizer when the compiler has it). */
    for (size_t n = 0; n < sizeof(COMBO_DESC); ++n) {
        uint8_t *copy = malloc(n ? n : 1);
        memcpy(copy, COMBO_DESC, n);
        (void)prg32_hid_keyboard_parse(copy, n, &keyboard);
        (void)prg32_hid_mouse_parse(copy, n, &mouse);
        free(copy);
    }
    /* Random descriptors and reports: never a crash. */
    srand(64);
    for (int round = 0; round < 3000; ++round) {
        uint8_t noise[96];
        for (size_t i = 0; i < sizeof(noise); ++i) {
            noise[i] = (uint8_t)rand();
        }
        /* Every third round starts like a keyboard or a mouse collection so
         * that the decoders run too. */
        if (round % 3 == 1) {
            memcpy(noise, COMBO_DESC, 8);
        } else if (round % 3 == 2) {
            memcpy(noise, COMBO_DESC + 41, 12);
        }
        uint32_t buttons = 0;
        prg32_hid_mouse_state_t state;
        memset(&state, 0, sizeof(state));
        if (prg32_hid_keyboard_parse(noise, sizeof(noise), &keyboard)) {
            (void)prg32_hid_keyboard_decode(&keyboard, noise, sizeof(noise), &buttons);
            prg32_hid_keyboard_text_t text;
            uint16_t typed[8];
            memset(&text, 0, sizeof(text));
            (void)prg32_hid_keyboard_typed(&keyboard, noise, sizeof(noise), &text, typed, 8);
        }
        if (prg32_hid_mouse_parse(noise, sizeof(noise), &mouse)) {
            (void)prg32_hid_mouse_decode(&mouse, noise, sizeof(noise), 7, &state);
            (void)prg32_hid_mouse_buttons(&state, 9);
        }
    }
}

/* Typed characters (prg32_read_key, ABI 1.16) from a boot keyboard. */
static int type_report(const prg32_hid_keyboard_layout_t *layout, prg32_hid_keyboard_text_t *text,
                       uint8_t modifiers, uint8_t k1, uint8_t k2, uint16_t *keys) {
    uint8_t report[8] = {modifiers, 0, k1, k2, 0, 0, 0, 0};
    return prg32_hid_keyboard_typed(layout, report, sizeof(report), text, keys, 8);
}

static void test_typed_keys(void) {
    prg32_hid_keyboard_layout_t layout;
    CHECK(prg32_hid_keyboard_parse(PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR,
                                   PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR_SIZE, &layout) == 1);
    CHECK(layout.modifiers[1].bit_offset == 1 && layout.modifiers[5].bit_offset == 5);
    prg32_hid_keyboard_text_t text;
    memset(&text, 0, sizeof(text));
    uint16_t keys[8];

    CHECK(type_report(&layout, &text, 0, 0x0B, 0, keys) == 1 && keys[0] == 'h');
    CHECK(type_report(&layout, &text, 0, 0x0B, 0, keys) == 0);         /* held: no repeat */
    CHECK(type_report(&layout, &text, 0, 0x0B, 0x08, keys) == 1 && keys[0] == 'e');
    CHECK(type_report(&layout, &text, 0, 0, 0, keys) == 0);            /* release */
    CHECK(type_report(&layout, &text, 0x02, 0x0B, 0, keys) == 1 && keys[0] == 'H');
    CHECK(type_report(&layout, &text, 0x20, 0x1E, 0, keys) == 1 && keys[0] == '!');
    CHECK(type_report(&layout, &text, 0, 0, 0, keys) == 0);
    /* Two keys new in one report: the report's order. */
    CHECK(type_report(&layout, &text, 0, 0x1F, 0x1E, keys) == 2 && keys[0] == '2' &&
          keys[1] == '1');
    CHECK(type_report(&layout, &text, 0, 0, 0, keys) == 0);
    /* Enter, Backspace, Tab, Escape, Space, Delete, keypad; arrows type none. */
    CHECK(type_report(&layout, &text, 0, 0x28, 0x2A, keys) == 2 && keys[0] == PRG32_KEY_ENTER &&
          keys[1] == PRG32_KEY_BACKSPACE);
    CHECK(type_report(&layout, &text, 0, 0x2B, 0x29, keys) == 2 && keys[0] == PRG32_KEY_TAB &&
          keys[1] == PRG32_KEY_ESCAPE);
    CHECK(type_report(&layout, &text, 0, 0x2C, 0x4C, keys) == 2 && keys[0] == ' ' &&
          keys[1] == PRG32_KEY_DELETE);
    CHECK(type_report(&layout, &text, 0, 0x59, 0x55, keys) == 2 && keys[0] == '1' &&
          keys[1] == '*');
    CHECK(type_report(&layout, &text, 0, 0x50, 0x3A, keys) == 0);      /* Left, F1 */
    /* Caps Lock turns letters only; Shift turns them back. */
    CHECK(type_report(&layout, &text, 0, 0x39, 0, keys) == 0 && text.caps_lock);
    CHECK(type_report(&layout, &text, 0, 0x04, 0, keys) == 1 && keys[0] == 'A');
    CHECK(type_report(&layout, &text, 0x02, 0x04, 0x1E, keys) == 1 && keys[0] == '!');
    CHECK(type_report(&layout, &text, 0x02, 0, 0, keys) == 0);
    CHECK(type_report(&layout, &text, 0x02, 0x04, 0, keys) == 1 && keys[0] == 'a');
    CHECK(type_report(&layout, &text, 0, 0x39, 0, keys) == 0 && !text.caps_lock);
    /* Ctrl and Alt (ABI 1.20): the high byte, either side, on every key typed
     * with them, Shift still in the character; alone they type nothing. */
    CHECK(type_report(&layout, &text, 0, 0, 0, keys) == 0);
    CHECK(type_report(&layout, &text, 0x01, 0, 0, keys) == 0);
    CHECK(type_report(&layout, &text, 0x01, 0x06, 0, keys) == 1 &&
          keys[0] == (PRG32_KEY_MOD_CTRL | 'c'));
    CHECK(type_report(&layout, &text, 0, 0, 0, keys) == 0);
    CHECK(type_report(&layout, &text, 0x10 | 0x02, 0x06, 0, keys) == 1 &&
          keys[0] == (PRG32_KEY_MOD_CTRL | 'C'));
    CHECK(type_report(&layout, &text, 0, 0, 0, keys) == 0);
    CHECK(type_report(&layout, &text, 0x04, 0x1E, 0, keys) == 1 &&
          keys[0] == (PRG32_KEY_MOD_ALT | '1'));
    CHECK(type_report(&layout, &text, 0, 0, 0, keys) == 0);
    CHECK(type_report(&layout, &text, 0x40 | 0x01, 0x28, 0, keys) == 1 &&
          keys[0] == (PRG32_KEY_MOD_CTRL | PRG32_KEY_MOD_ALT | PRG32_KEY_ENTER));
    CHECK((keys[0] & PRG32_KEY_CHAR_MASK) == PRG32_KEY_ENTER);
    CHECK(type_report(&layout, &text, 0, 0, 0, keys) == 0);
    /* Rollover: nothing typed and the keys down are kept, so the key still
     * held after it types nothing. */
    CHECK(type_report(&layout, &text, 0, 0x0B, 0, keys) == 1 && keys[0] == 'h');
    uint8_t rollover[8] = {0, 0, 1, 1, 1, 1, 1, 1};
    CHECK(prg32_hid_keyboard_typed(&layout, rollover, sizeof(rollover), &text, keys, 8) == 0);
    CHECK(type_report(&layout, &text, 0, 0x0B, 0, keys) == 0);
    /* max_keys bounds the output. */
    CHECK(type_report(&layout, &text, 0, 0x04, 0x05, keys) >= 1);
    CHECK(type_report(&layout, &text, 0, 0, 0, keys) == 0);
    {
        uint8_t report[8] = {0, 0, 0x04, 0x05, 0x06, 0, 0, 0};
        CHECK(prg32_hid_keyboard_typed(&layout, report, sizeof(report), &text, keys, 2) == 2);
    }
    /* The table: every letter, digit row, and symbol. */
    CHECK(prg32_hid_keyboard_ascii(0x1D, 0) == 'z' && prg32_hid_keyboard_ascii(0x1D, 1) == 'Z');
    CHECK(prg32_hid_keyboard_ascii(0x27, 0) == '0' && prg32_hid_keyboard_ascii(0x27, 1) == ')');
    CHECK(prg32_hid_keyboard_ascii(0x31, 0) == '\\' && prg32_hid_keyboard_ascii(0x31, 1) == '|');
    CHECK(prg32_hid_keyboard_ascii(0x34, 1) == '"' && prg32_hid_keyboard_ascii(0x38, 1) == '?');
    CHECK(prg32_hid_keyboard_ascii(0x63, 0) == '.' && prg32_hid_keyboard_ascii(0x58, 0) == '\n');
    CHECK(prg32_hid_keyboard_ascii(0xE1, 0) == 0 && prg32_hid_keyboard_ascii(0x00, 0) == 0);
    for (uint16_t usage = 0; usage < 256; ++usage) {
        uint16_t a = prg32_hid_keyboard_ascii(usage, 0);
        uint16_t b = prg32_hid_keyboard_ascii(usage, 1);
        CHECK(a < 128 && b < 128);
    }
}

/* Typed characters from the n-key-rollover bitmap, with Right Shift. */
static void test_typed_bitmap(void) {
    prg32_hid_keyboard_layout_t layout;
    CHECK(prg32_hid_keyboard_parse(NKRO_DESC, sizeof(NKRO_DESC), &layout) == 1);
    CHECK(layout.bitmap_count == 0x68 && layout.bitmap_usage_min == 0 &&
          layout.bitmap.bit_offset == 8);
    prg32_hid_keyboard_text_t text;
    memset(&text, 0, sizeof(text));
    uint16_t keys[8];
    uint8_t report[15];
    memset(report, 0, sizeof(report));
    report[0] = 3;
    report[1] = 0x20;                 /* Right Shift */
    set_bit(report + 1, 8 + 0x0B);   /* H */
    set_bit(report + 1, 8 + 0x2C);   /* Space */
    CHECK(prg32_hid_keyboard_typed(&layout, report, sizeof(report), &text, keys, 8) == 2);
    CHECK(keys[0] == 'H' && keys[1] == ' ');
    CHECK(prg32_hid_keyboard_typed(&layout, report, sizeof(report), &text, keys, 8) == 0);
    report[0] = 4;                    /* another report ID */
    CHECK(prg32_hid_keyboard_typed(&layout, report, sizeof(report), &text, keys, 8) == 0);
}

/* The typed-key queue behind prg32_read_key. */
static void test_key_queue(void) {
    prg32_input_key_queue_t queue;
    memset(&queue, 0, sizeof(queue));
    CHECK(prg32_input_key_pop(&queue) == 0);
    CHECK(prg32_input_key_push(&queue, 0) == 1 && queue.count == 0);   /* 0 is no key */
    for (int i = 0; i < PRG32_INPUT_KEY_QUEUE; ++i) {
        CHECK(prg32_input_key_push(&queue, (uint16_t)('a' + i % 26)) == 1);
    }
    CHECK(prg32_input_key_push(&queue, 'X') == 0 && queue.dropped == 1);
    CHECK(prg32_input_key_pop(&queue) == 'a' && prg32_input_key_pop(&queue) == 'b');
    CHECK(prg32_input_key_push(&queue, '!') == 1);                  /* wraps */
    for (int i = 2; i < PRG32_INPUT_KEY_QUEUE; ++i) {
        CHECK(prg32_input_key_pop(&queue) == (uint16_t)('a' + i % 26));
    }
    CHECK(prg32_input_key_pop(&queue) == '!' && prg32_input_key_pop(&queue) == 0);
    CHECK(prg32_input_key_push(&queue, 'q') == 1);
    prg32_input_key_clear(&queue);
    CHECK(prg32_input_key_pop(&queue) == 0);
}

/* A five-button wheel mouse: buttons, 3 bits padding, X, Y, wheel (relative
 * signed bytes). */
static const uint8_t WHEEL_MOUSE_DESC[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01,
    0x95, 0x05, 0x75, 0x01, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x03, 0x81, 0x01,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7F,
    0x75, 0x08, 0x95, 0x03, 0x81, 0x06,
    0xC0, 0xC0,
};

/* What prg32_read_mouse gets from a report: its own movement, the wheel,
 * and the PRG32_MOUSE_* buttons. */
/* The TYPE message's rules: a text goes in whole or not at all, and only
 * the characters a keyboard types are accepted. */
static void test_type_text(void) {
    CHECK(prg32_input_type_char('a') == 'a' && prg32_input_type_char(' ') == ' ');
    CHECK(prg32_input_type_char('~') == '~');
    CHECK(prg32_input_type_char('\n') == PRG32_KEY_ENTER);
    CHECK(prg32_input_type_char(8) == PRG32_KEY_BACKSPACE);
    CHECK(prg32_input_type_char('\t') == PRG32_KEY_TAB);
    CHECK(prg32_input_type_char(27) == PRG32_KEY_ESCAPE);
    CHECK(prg32_input_type_char(127) == PRG32_KEY_DELETE);
    CHECK(prg32_input_type_char('\r') == 0);      /* a newline is one key */
    CHECK(prg32_input_type_char(0) == 0 && prg32_input_type_char(1) == 0);
    CHECK(prg32_input_type_char(0xC3) == 0);      /* UTF-8 of a non-ASCII letter */

    prg32_input_key_queue_t queue;
    memset(&queue, 0, sizeof(queue));
    uint16_t text[PRG32_INPUT_KEY_QUEUE + 1];
    for (int i = 0; i < PRG32_INPUT_KEY_QUEUE + 1; ++i) {
        text[i] = (uint16_t)('A' + i % 26);
    }
    /* Too long for an empty queue: refused, nothing added, nothing counted. */
    CHECK(prg32_input_key_push_all(&queue, text, PRG32_INPUT_KEY_QUEUE + 1) == 0);
    CHECK(queue.count == 0 && queue.dropped == 0);
    CHECK(prg32_input_key_push_all(&queue, text, 30) == 1 && queue.count == 30);
    CHECK(prg32_input_key_push_all(&queue, text, 3) == 0 && queue.count == 30);
    uint16_t two_and_none[3] = {'x', 0, 'y'};      /* 0 needs no room */
    CHECK(prg32_input_key_push_all(&queue, two_and_none, 3) == 1);
    CHECK(queue.count == PRG32_INPUT_KEY_QUEUE);
    for (int i = 0; i < 30; ++i) {
        CHECK(prg32_input_key_pop(&queue) == (uint16_t)('A' + i % 26));
    }
    CHECK(prg32_input_key_pop(&queue) == 'x' && prg32_input_key_pop(&queue) == 'y');
    CHECK(prg32_input_key_pop(&queue) == 0);
    CHECK(prg32_input_key_push_all(&queue, text, 0) == 1 && queue.count == 0);
}

/* Arbitration between input sources (Phase E increment 6). */
static void test_cancel_opposing(void) {
    const uint32_t L = PRG32_BTN_LEFT, R = PRG32_BTN_RIGHT;
    const uint32_t U = PRG32_BTN_UP, D = PRG32_BTN_DOWN;
    CHECK(prg32_input_cancel_opposing(0) == 0);
    CHECK(prg32_input_cancel_opposing(L) == L && prg32_input_cancel_opposing(D) == D);
    CHECK(prg32_input_cancel_opposing(L | U) == (L | U));          /* a diagonal stays */
    CHECK(prg32_input_cancel_opposing(L | R) == 0);
    CHECK(prg32_input_cancel_opposing(U | D) == 0);
    CHECK(prg32_input_cancel_opposing(L | R | U) == U);            /* only the pair goes */
    CHECK(prg32_input_cancel_opposing(L | R | U | D | PRG32_BTN_A) == PRG32_BTN_A);
    CHECK(prg32_input_cancel_opposing(PRG32_INPUT_BUTTONS_MASK) ==
          (PRG32_INPUT_BUTTONS_MASK & ~(L | R | U | D)));
    CHECK(prg32_input_cancel_opposing(1u << 11 | L | R) == (1u << 11));
}

/* The restart hotkey's rule: held on every read for the whole time. */
static void test_long_press(void) {
    prg32_input_long_press_t p;
    memset(&p, 0, sizeof(p));
    /* A tap, however often it is repeated, never counts. */
    for (uint32_t t = 0; t < 10000; t += 100) {
        CHECK(!prg32_input_long_press(&p, t % 500 != 400, t, 2000));
    }
    CHECK(!prg32_input_long_press(&p, false, 10000, 2000));
    /* Held: true at 2000 ms, not one read before, and only once per hold time. */
    for (uint32_t t = 0; t < 2000; t += 33) {
        CHECK(!prg32_input_long_press(&p, true, 20000 + t, 2000));
    }
    CHECK(!prg32_input_long_press(&p, true, 21999, 2000));
    CHECK(prg32_input_long_press(&p, true, 22000, 2000));
    CHECK(!prg32_input_long_press(&p, true, 22033, 2000));
    /* Two presses with no read in between are not one hold. */
    CHECK(!prg32_input_long_press(&p, false, 30000, 2000));
    CHECK(!prg32_input_long_press(&p, true, 30000, 2000));
    CHECK(!prg32_input_long_press(&p, true, 32500, 2000));
    CHECK(!prg32_input_long_press(&p, true, 33500, 2000));
    CHECK(prg32_input_long_press(&p, true, 34500, 2000));
    /* The millisecond clock wraps during the hold. */
    CHECK(!prg32_input_long_press(&p, false, 0xfffffc00u, 2000));
    CHECK(!prg32_input_long_press(&p, true, 0xfffffc18u, 2000));   /* 1000 ms before 0 */
    CHECK(!prg32_input_long_press(&p, true, 0u, 2000));
    CHECK(!prg32_input_long_press(&p, true, 999u, 2000));
    CHECK(prg32_input_long_press(&p, true, 1000u, 2000));
}

static void test_analog_select(void) {
    prg32_input_analog_arbiter_t arb;
    memset(&arb, 0, sizeof(arb));
    int x[3] = {0, 0, 0};
    int y[3] = {0, 0, 0};
    CHECK(prg32_input_analog_select(&arb, x, y, 3) == -1 && arb.active == 0);
    /* Source 1 moves first and takes the axes... */
    x[1] = 80;
    CHECK(prg32_input_analog_select(&arb, x, y, 3) == 1);
    /* ...and keeps them while source 0, earlier in priority, moves too. */
    y[0] = -127;
    CHECK(prg32_input_analog_select(&arb, x, y, 3) == 1);
    /* Any axis off rest keeps a source active. */
    x[1] = 0;
    y[1] = 5;
    CHECK(prg32_input_analog_select(&arb, x, y, 3) == 1);
    /* Back at rest: the first source off rest takes over. */
    y[1] = 0;
    CHECK(prg32_input_analog_select(&arb, x, y, 3) == 0);
    /* Two sources leaving rest at once: priority order decides. */
    y[0] = 0;
    CHECK(prg32_input_analog_select(&arb, x, y, 3) == -1 && arb.active == 0);
    x[0] = 10;
    x[2] = 10;
    CHECK(prg32_input_analog_select(&arb, x, y, 3) == 0);
    /* A disconnected source reads as at rest, so the axes pass on. */
    x[0] = 0;
    CHECK(prg32_input_analog_select(&arb, x, y, 3) == 2);
    /* An active index beyond a smaller count is not used. */
    CHECK(prg32_input_analog_select(&arb, x, y, 2) == -1);
}

static void test_mouse_report(void) {
    prg32_hid_mouse_layout_t layout;
    CHECK(prg32_hid_mouse_parse(WHEEL_MOUSE_DESC, sizeof(WHEEL_MOUSE_DESC), &layout) == 1);
    CHECK(layout.wheel.bit_size == 8 && layout.wheel.bit_offset == 24);
    prg32_hid_mouse_state_t state;
    memset(&state, 0, sizeof(state));
    /* Middle and back down, 5 right, 3 up, wheel one notch toward the user. */
    uint8_t report[4] = {0x0C, 5, (uint8_t)-3, (uint8_t)-1};
    CHECK(prg32_hid_mouse_decode(&layout, report, sizeof(report), 100, &state) == 1);
    CHECK(state.report_dx == 5 && state.report_dy == -3 && state.report_wheel == -1);
    CHECK(state.mouse_buttons == (PRG32_MOUSE_MIDDLE | PRG32_MOUSE_BACK));
    CHECK(prg32_hid_mouse_buttons(&state, 100) == (PRG32_BTN_SELECT | PRG32_BTN_L));
    /* The next report replaces the last one's movement; the windows add. */
    uint8_t next[4] = {0x01, 2, 0, 2};
    CHECK(prg32_hid_mouse_decode(&layout, next, sizeof(next), 110, &state) == 1);
    CHECK(state.report_dx == 2 && state.report_dy == 0 && state.report_wheel == 2);
    CHECK(state.mouse_buttons == PRG32_MOUSE_LEFT && state.x_counts == 7);
    /* A short report: what it lacks reads as no movement. */
    CHECK(prg32_hid_mouse_decode(&layout, next, 1, 120, &state) == 1);
    CHECK(state.report_dx == 0 && state.report_wheel == 0);

    /* The boot mouse has no wheel. */
    CHECK(prg32_hid_mouse_parse(PRG32_HID_BOOT_MOUSE_DESCRIPTOR,
                                PRG32_HID_BOOT_MOUSE_DESCRIPTOR_SIZE, &layout) == 1);
    CHECK(layout.wheel.bit_size == 0);
    uint8_t boot[3] = {0x02, (uint8_t)-7, 9};
    CHECK(prg32_hid_mouse_decode(&layout, boot, sizeof(boot), 200, &state) == 1);
    CHECK(state.report_dx == -7 && state.report_dy == 9 && state.report_wheel == 0);
    CHECK(state.mouse_buttons == PRG32_MOUSE_RIGHT);
}

/* The movement behind prg32_read_mouse: added up, taken in int16/int8
 * parts with the rest kept, saturating far out. */
static void test_mouse_motion(void) {
    prg32_input_mouse_motion_t motion;
    memset(&motion, 0, sizeof(motion));
    int16_t dx;
    int16_t dy;
    int8_t wheel;
    prg32_input_mouse_take(&motion, &dx, &dy, &wheel);
    CHECK(dx == 0 && dy == 0 && wheel == 0);
    prg32_input_mouse_add(&motion, 5, -3, 1);
    prg32_input_mouse_add(&motion, 7, -4, 1);
    prg32_input_mouse_take(&motion, &dx, &dy, &wheel);
    CHECK(dx == 12 && dy == -7 && wheel == 2);
    prg32_input_mouse_take(&motion, &dx, &dy, &wheel);     /* taken once */
    CHECK(dx == 0 && dy == 0 && wheel == 0);
    /* More than one read holds: the rest comes with the next. */
    prg32_input_mouse_add(&motion, 40000, -40000, 200);
    prg32_input_mouse_take(&motion, &dx, &dy, &wheel);
    CHECK(dx == 32767 && dy == -32767 && wheel == 127);
    prg32_input_mouse_take(&motion, &dx, &dy, &wheel);
    CHECK(dx == 40000 - 32767 && dy == -(40000 - 32767) && wheel == 73);
    /* Saturation: the totals never overflow. */
    for (int i = 0; i < 100; ++i) {
        prg32_input_mouse_add(&motion, 0x7FFFFFFF, -0x7FFFFFFF, 0x7FFFFFFF);
    }
    CHECK(motion.dx == PRG32_INPUT_MOUSE_LIMIT && motion.dy == -PRG32_INPUT_MOUSE_LIMIT);
    CHECK(motion.wheel == PRG32_INPUT_MOUSE_LIMIT);
}

/* The latency histogram behind GET /api/input/latency. */
static void test_latency_histogram(void) {
    prg32_input_latency_t h;
    prg32_input_latency_init(&h, 10);
    CHECK(h.bucket_us == 10 && prg32_input_latency_percentile(&h, 95) == 0);
    prg32_input_latency_init(&h, 0);             /* width 0 becomes 1 */
    CHECK(h.bucket_us == 1);

    prg32_input_latency_init(&h, 10);
    for (uint32_t i = 0; i < 100; ++i) {
        prg32_input_latency_add(&h, i);          /* 0..99: buckets 0..9, ten each */
    }
    CHECK(h.count == 100 && h.counts[0] == 10 && h.counts[9] == 10 && h.max_us == 99);
    CHECK(h.total_us == 4950);
    CHECK(prg32_input_latency_percentile(&h, 50) == 49);   /* rank 50: bucket 4 */
    CHECK(prg32_input_latency_percentile(&h, 95) == 99);   /* rank 95: bucket 9 */
    CHECK(prg32_input_latency_percentile(&h, 1) == 9);
    CHECK(prg32_input_latency_percentile(&h, 0) == 9);     /* rank at least 1 */
    CHECK(prg32_input_latency_percentile(&h, 200) == 99);  /* capped at 100 */

    /* The edge never passes the largest time. */
    prg32_input_latency_init(&h, 100);
    prg32_input_latency_add(&h, 3);
    CHECK(prg32_input_latency_percentile(&h, 50) == 3);

    /* Past the last bucket: overflow, and the percentile is max_us. */
    prg32_input_latency_init(&h, 10);
    prg32_input_latency_add(&h, 5);
    prg32_input_latency_add(&h, 10 * PRG32_INPUT_LATENCY_BUCKETS);
    prg32_input_latency_add(&h, 50000);
    CHECK(h.overflow == 2 && h.count == 3 && h.max_us == 50000);
    CHECK(prg32_input_latency_percentile(&h, 33) == 9);    /* bucket 0 edge */
    CHECK(prg32_input_latency_percentile(&h, 95) == 50000);

    /* Counts saturate instead of wrapping. */
    h.counts[0] = UINT32_MAX;
    h.count = UINT32_MAX;
    prg32_input_latency_add(&h, 1);
    CHECK(h.counts[0] == UINT32_MAX && h.count == UINT32_MAX);
}

int main(void) {
    test_key_table();
    test_boot_keyboard();
    test_nkro_keyboard();
    test_boot_mouse();
    test_receiver();
    test_refused();
    test_typed_keys();
    test_typed_bitmap();
    test_key_queue();
    test_type_text();
    test_cancel_opposing();
    test_long_press();
    test_analog_select();
    test_mouse_report();
    test_mouse_motion();
    test_latency_histogram();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("hid keyboard and mouse: all checks passed\n");
    return 0;
}
