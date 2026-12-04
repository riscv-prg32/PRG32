/* Host test of prg32_hid_gamepad.c, run by tests/test_hid_gamepad.py.
 *
 * The descriptors below follow the shapes real controllers send: a USB SNES
 * copy that lists X four times, a DualShock-style gamepad with a report ID
 * and a hat, a two-button joystick with signed axes, a D-pad gamepad, and a
 * keyboard, which must be refused. Exits non-zero on the first failure. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "prg32.h"
#include "prg32_hid_gamepad.h"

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

/* USB SNES copy: five 8-bit axes (X four times, then Y), a constant nibble,
 * ten buttons, vendor bits, and an output collection. The real X is byte 3. */
static const uint8_t SNES_DESC[] = {
    0x05, 0x01, 0x09, 0x04, 0xA1, 0x01, 0xA1, 0x02, 0x75, 0x08, 0x95, 0x05,
    0x15, 0x00, 0x26, 0xFF, 0x00, 0x35, 0x00, 0x46, 0xFF, 0x00, 0x09, 0x30,
    0x09, 0x30, 0x09, 0x30, 0x09, 0x30, 0x09, 0x31, 0x81, 0x02, 0x75, 0x04,
    0x95, 0x01, 0x25, 0x07, 0x46, 0x3B, 0x01, 0x65, 0x14, 0x09, 0x00, 0x81,
    0x42, 0x65, 0x00, 0x75, 0x01, 0x95, 0x0A, 0x25, 0x01, 0x45, 0x01, 0x05,
    0x09, 0x19, 0x01, 0x29, 0x0A, 0x81, 0x02, 0x06, 0x00, 0xFF, 0x75, 0x01,
    0x95, 0x0A, 0x25, 0x01, 0x45, 0x01, 0x09, 0x01, 0x81, 0x02, 0xC0, 0xA1,
    0x02, 0x75, 0x08, 0x95, 0x04, 0x46, 0xFF, 0x00, 0x26, 0xFF, 0x00, 0x09,
    0x02, 0x91, 0x02, 0xC0, 0xC0,
};

/* DualShock-style gamepad: report ID 1; X, Y, Z, Rz bytes; a 4-bit hat
 * (0..7, 8 = released) and 14 buttons; then a vendor report ID 2. */
static const uint8_t PAD_DESC[] = {
    0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x85, 0x01,
    0x09, 0x30, 0x09, 0x31, 0x09, 0x32, 0x09, 0x35,
    0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x04, 0x81, 0x02,
    0x09, 0x39, 0x15, 0x00, 0x25, 0x07, 0x35, 0x00, 0x46, 0x3B, 0x01,
    0x65, 0x14, 0x75, 0x04, 0x95, 0x01, 0x81, 0x42, 0x65, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x0E, 0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x0E, 0x81, 0x02,
    0x75, 0x06, 0x95, 0x01, 0x81, 0x01,                 /* padding */
    0x06, 0x00, 0xFF, 0x85, 0x02, 0x09, 0x20, 0x75, 0x08, 0x95, 0x02,
    0x81, 0x02,
    0xC0,
};

/* Flight-stick style joystick: signed X/Y -127..127, two buttons, padding. */
static const uint8_t STICK_DESC[] = {
    0x05, 0x01, 0x09, 0x04, 0xA1, 0x01, 0xA1, 0x00,
    0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x02,
    0x81, 0x02, 0xC0,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x02, 0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x02, 0x81, 0x02,
    0x75, 0x06, 0x95, 0x01, 0x81, 0x03,
    0xC0,
};

/* D-pad usages (Up, Down, Right, Left) as four bits, then four buttons. */
static const uint8_t DPAD_DESC[] = {
    0x05, 0x01, 0x09, 0x05, 0xA1, 0x01,
    0x09, 0x90, 0x09, 0x91, 0x09, 0x92, 0x09, 0x93,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x04, 0x81, 0x02,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x04, 0x95, 0x04, 0x81, 0x02,
    0xC0,
};

/* Boot keyboard: not a game controller. */
static const uint8_t KEYBOARD_DESC[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01,
    0x75, 0x08, 0x81, 0x01, 0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65,
    0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0,
};

static void test_snes_copy(void) {
    prg32_hid_gamepad_layout_t layout;
    CHECK(prg32_hid_gamepad_parse(SNES_DESC, sizeof(SNES_DESC), &layout) == 1);
    CHECK(layout.valid && !layout.uses_report_ids && layout.usage == 0x04);
    CHECK(layout.x.bit_offset == 24 && layout.x.bit_size == 8);   /* 4th X */
    CHECK(layout.y.bit_offset == 32 && layout.y.logical_max == 255);
    CHECK(layout.hat.bit_size == 0);
    CHECK(layout.button_count == 10 && layout.buttons[0].bit_offset == 44);

    prg32_hid_gamepad_state_t state;
    memset(&state, 0, sizeof(state));
    /* At rest: 0x7F everywhere, nothing pressed. */
    uint8_t rest[8] = {0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x0F, 0x00, 0x00};
    CHECK(prg32_hid_gamepad_decode(&layout, rest, sizeof(rest), &state) == 1);
    CHECK(state.buttons == 0 && state.x == 0 && state.y == 0 && state.has_axes);

    /* D-pad left and up (X = 0, Y = 0), button 2 (A) and 10 (START). */
    uint8_t press[8] = {0x7F, 0x7F, 0x7F, 0x00, 0x00, 0x2F, 0x20, 0x00};
    CHECK(prg32_hid_gamepad_decode(&layout, press, sizeof(press), &state) == 1);
    CHECK(state.x == -127 && state.y == -127);
    CHECK((state.buttons & DIRS) == (PRG32_BTN_LEFT | PRG32_BTN_UP));
    CHECK(state.buttons & PRG32_BTN_A);
    CHECK(state.buttons & PRG32_BTN_START);
    CHECK(!(state.buttons & PRG32_BTN_B));

    /* Right and down. */
    uint8_t right[8] = {0x7F, 0x7F, 0x7F, 0xFF, 0xFF, 0x0F, 0x00, 0x00};
    CHECK(prg32_hid_gamepad_decode(&layout, right, sizeof(right), &state) == 1);
    CHECK(state.x == 127 && state.y == 127);
    CHECK((state.buttons & DIRS) == (PRG32_BTN_RIGHT | PRG32_BTN_DOWN));

    /* A report cut short: the buttons past the end read as released. */
    CHECK(prg32_hid_gamepad_decode(&layout, press, 5, &state) == 1);
    CHECK(!(state.buttons & PRG32_BTN_A));
}

static void test_gamepad_with_report_id(void) {
    prg32_hid_gamepad_layout_t layout;
    CHECK(prg32_hid_gamepad_parse(PAD_DESC, sizeof(PAD_DESC), &layout) == 1);
    CHECK(layout.uses_report_ids && layout.report_id == 1 && layout.usage == 0x05);
    CHECK(layout.x.bit_offset == 0 && layout.y.bit_offset == 8);
    CHECK(layout.hat.bit_offset == 32 && layout.hat.bit_size == 4);
    CHECK(layout.button_count == 14 && layout.buttons[0].bit_offset == 36);

    prg32_hid_gamepad_state_t state;
    memset(&state, 0, sizeof(state));
    /* ID 1, sticks centred, hat released (8), no buttons. */
    uint8_t rest[8] = {0x01, 0x80, 0x80, 0x80, 0x80, 0x08, 0x00, 0x00};
    CHECK(prg32_hid_gamepad_decode(&layout, rest, sizeof(rest), &state) == 1);
    CHECK(state.buttons == 0 && state.x == 0 && state.y == 0);

    /* Hat south-west (5), button 3 (B) and 5 (L). Byte 5: hat low nibble,
     * buttons 1..4 high nibble; byte 6: buttons 5..12. */
    uint8_t press[8] = {0x01, 0x80, 0x80, 0x80, 0x80, 0x45, 0x01, 0x00};
    CHECK(prg32_hid_gamepad_decode(&layout, press, sizeof(press), &state) == 1);
    CHECK((state.buttons & DIRS) == (PRG32_BTN_DOWN | PRG32_BTN_LEFT));
    CHECK(state.buttons & PRG32_BTN_B);
    CHECK(state.buttons & PRG32_BTN_L);
    CHECK(!(state.buttons & PRG32_BTN_A));

    /* Another report ID leaves the state as it was. */
    prg32_hid_gamepad_state_t before = state;
    uint8_t vendor[3] = {0x02, 0xAA, 0x55};
    CHECK(prg32_hid_gamepad_decode(&layout, vendor, sizeof(vendor), &state) == 0);
    CHECK(memcmp(&before, &state, sizeof(state)) == 0);

    /* Stick hysteresis: on at 64, off only below 3/5 of it (38). Raw 230
     * reads +96 after the dead zone, raw 193 reads +50. */
    memset(&state, 0, sizeof(state));
    uint8_t half[8] = {0x01, 230, 0x80, 0x80, 0x80, 0x08, 0x00, 0x00};
    CHECK(prg32_hid_gamepad_decode(&layout, half, sizeof(half), &state) == 1);
    CHECK(state.buttons & PRG32_BTN_RIGHT);
    uint8_t less[8] = {0x01, 193, 0x80, 0x80, 0x80, 0x08, 0x00, 0x00};
    CHECK(prg32_hid_gamepad_decode(&layout, less, sizeof(less), &state) == 1);
    CHECK(state.x > 38 && state.x < 64);
    CHECK(state.buttons & PRG32_BTN_RIGHT);          /* still held */
    memset(&state, 0, sizeof(state));
    CHECK(prg32_hid_gamepad_decode(&layout, less, sizeof(less), &state) == 1);
    CHECK(!(state.buttons & PRG32_BTN_RIGHT));       /* not on from rest */
}

static void test_signed_joystick(void) {
    prg32_hid_gamepad_layout_t layout;
    CHECK(prg32_hid_gamepad_parse(STICK_DESC, sizeof(STICK_DESC), &layout) == 1);
    CHECK(layout.x.logical_min == -127 && layout.x.logical_max == 127);
    CHECK(layout.button_count == 2);
    CHECK(prg32_hid_gamepad_button_bit(1, 2) == PRG32_BTN_A);
    CHECK(prg32_hid_gamepad_button_bit(2, 2) == PRG32_BTN_B);

    prg32_hid_gamepad_state_t state;
    memset(&state, 0, sizeof(state));
    uint8_t report[3] = {0x81, 0x00, 0x01};   /* X = -127, Y = 0, trigger */
    CHECK(prg32_hid_gamepad_decode(&layout, report, sizeof(report), &state) == 1);
    CHECK(state.x == -127 && state.y == 0);
    CHECK(state.buttons == (PRG32_BTN_LEFT | PRG32_BTN_A));
}

static void test_dpad_usages(void) {
    prg32_hid_gamepad_layout_t layout;
    CHECK(prg32_hid_gamepad_parse(DPAD_DESC, sizeof(DPAD_DESC), &layout) == 1);
    prg32_hid_gamepad_state_t state;
    memset(&state, 0, sizeof(state));
    uint8_t report[1] = {0x16};   /* down, right; button 1 */
    CHECK(prg32_hid_gamepad_decode(&layout, report, sizeof(report), &state) == 1);
    CHECK(state.buttons == (PRG32_BTN_DOWN | PRG32_BTN_RIGHT | PRG32_BTN_A));
    CHECK(!state.has_axes);
}

static void test_refused_descriptors(void) {
    prg32_hid_gamepad_layout_t layout;
    CHECK(prg32_hid_gamepad_parse(KEYBOARD_DESC, sizeof(KEYBOARD_DESC), &layout) == 0);
    CHECK(!layout.valid);
    /* Every truncation of a valid descriptor is either refused or parsed,
     * and never read past its end (run under a sanitizer in the test). */
    for (size_t n = 0; n < sizeof(PAD_DESC); ++n) {
        uint8_t *copy = malloc(n ? n : 1);
        memcpy(copy, PAD_DESC, n);
        (void)prg32_hid_gamepad_parse(copy, n, &layout);
        free(copy);
    }
    CHECK(prg32_hid_gamepad_parse(NULL, 0, &layout) == 0);
    /* Unbalanced End Collection, Pop without Push, report ID 0. */
    static const uint8_t end_first[] = {0xC0};
    static const uint8_t pop_first[] = {0xB4};
    static const uint8_t id_zero[] = {0x85, 0x00};
    CHECK(prg32_hid_gamepad_parse(end_first, sizeof(end_first), &layout) == 0);
    CHECK(prg32_hid_gamepad_parse(pop_first, sizeof(pop_first), &layout) == 0);
    CHECK(prg32_hid_gamepad_parse(id_zero, sizeof(id_zero), &layout) == 0);
    /* A report larger than any USB report. */
    static const uint8_t huge[] = {
        0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x75, 0x20, 0x97, 0xFF, 0xFF, 0x00,
        0x00, 0x81, 0x02, 0xC0,
    };
    CHECK(prg32_hid_gamepad_parse(huge, sizeof(huge), &layout) == 0);
    /* Random bytes: refused or parsed, never a crash. */
    srand(32);
    for (int round = 0; round < 2000; ++round) {
        uint8_t noise[96];
        for (size_t i = 0; i < sizeof(noise); ++i) {
            noise[i] = (uint8_t)rand();
        }
        if (prg32_hid_gamepad_parse(noise, sizeof(noise), &layout)) {
            prg32_hid_gamepad_state_t state;
            memset(&state, 0, sizeof(state));
            (void)prg32_hid_gamepad_decode(&layout, noise, sizeof(noise), &state);
        }
    }
}

/* The A500 Mini Joypad (1c59:0026), mapped by label. Its buttons sit where
 * the SNES-copy descriptor above puts them (HID 1-4 in the high nibble of
 * byte 5, HID 5-8 in byte 6), so the button bytes below are the ones logged
 * on the board; its X axis is byte 0, not byte 3, so axes are not checked
 * here. */
static void test_known_device(void) {
    prg32_hid_gamepad_layout_t layout;
    CHECK(prg32_hid_gamepad_parse(SNES_DESC, sizeof(SNES_DESC), &layout) == 1);
    CHECK(prg32_hid_gamepad_use_device(&layout, 0x1c59, 0x0027) == NULL);
    CHECK(layout.button_map[2] == PRG32_BTN_B);   /* generic: HID 3 is B */
    const char *name = prg32_hid_gamepad_use_device(&layout, 0x1c59, 0x0026);
    CHECK(name != NULL && strcmp(name, "The A500 Mini Joypad") == 0);

    prg32_hid_gamepad_state_t state;
    memset(&state, 0, sizeof(state));
    static const struct {
        uint8_t byte5;
        uint8_t byte6;
        uint32_t expected;
    } PRESSES[] = {
        {0x4f, 0x00, PRG32_BTN_A},      /* label A, HID 3 */
        {0x2f, 0x00, PRG32_BTN_B},      /* label B, HID 2 */
        {0x8f, 0x00, PRG32_BTN_C},      /* label X, HID 4 */
        {0x1f, 0x00, PRG32_BTN_D},      /* label Y, HID 1 */
        {0x0f, 0x01, PRG32_BTN_L},      /* left shoulder, HID 5 */
        {0x0f, 0x02, PRG32_BTN_R},      /* right shoulder, HID 6 */
        {0x0f, 0x04, PRG32_BTN_START},  /* Menu, HID 7 */
    };
    for (size_t i = 0; i < sizeof(PRESSES) / sizeof(PRESSES[0]); ++i) {
        uint8_t report[8] = {0x7f, 0x7f, 0x7f, 0x7f, 0x7f, PRESSES[i].byte5,
                             PRESSES[i].byte6, 0x40};
        CHECK(prg32_hid_gamepad_decode(&layout, report, sizeof(report), &state) == 1);
        CHECK(state.buttons == PRESSES[i].expected);
    }
}

static void test_button_table(void) {
    CHECK(prg32_hid_gamepad_button_bit(1, 12) == PRG32_BTN_C);
    CHECK(prg32_hid_gamepad_button_bit(2, 12) == PRG32_BTN_A);
    CHECK(prg32_hid_gamepad_button_bit(3, 12) == PRG32_BTN_B);
    CHECK(prg32_hid_gamepad_button_bit(4, 12) == PRG32_BTN_D);
    CHECK(prg32_hid_gamepad_button_bit(9, 12) == PRG32_BTN_START);
    CHECK(prg32_hid_gamepad_button_bit(11, 12) == 0);
    CHECK(prg32_hid_gamepad_button_bit(0, 12) == 0);
    CHECK(prg32_hid_gamepad_button_bit(17, 20) == 0);
}

int main(void) {
    test_snes_copy();
    test_gamepad_with_report_id();
    test_signed_joystick();
    test_dpad_usages();
    test_refused_descriptors();
    test_button_table();
    test_known_device();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("hid gamepad: all checks passed\n");
    return 0;
}
