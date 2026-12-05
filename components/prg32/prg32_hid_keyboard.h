#ifndef PRG32_HID_KEYBOARD_H
#define PRG32_HID_KEYBOARD_H

/* USB HID keyboards turned into the PRG32 button mask
 * (docs/hardware/usb_keyboard_mouse.md).
 *
 * The keys are the ones of the QEMU keyboard mapper (docs/usage/qemu.md#input-and-controls):
 * arrows or W/A/S/D for the directions, Enter or Space for SELECT, H/Z for A,
 * J/X/Backspace/Esc for B, K/C for C, L/V for D, Q for L, and E for R. The
 * table is KEYBOARD_KEYS in prg32_hid_keyboard.c.
 *
 * A keyboard reports its pressed keys in one of two ways, and both are read:
 *
 *   key array   up to N key codes (6 on a boot keyboard), 0 for none;
 *   key bitmap  one bit per key ("n-key rollover" keyboards).
 *
 * Like prg32_hid_gamepad.c, it does no I/O and takes no lock; the USB host
 * driver (prg32_usb_hid.c, ESP32-P4 only) feeds it descriptors and reports,
 * and tests/test_hid_keyboard_mouse.py runs it on a computer. */

#include <stddef.h>
#include <stdint.h>

#include "prg32_hid_descriptor.h"

/* Keys read: the entries of KEYBOARD_KEYS in prg32_hid_keyboard.c. */
#define PRG32_HID_KEYBOARD_KEYS 22

/* Entries of one key array read; a longer array is cut. */
#define PRG32_HID_KEYBOARD_ARRAY_MAX 32

/* What the report descriptor says about one keyboard. */
typedef struct {
    int valid;              /* a Keyboard collection with keys */
    int uses_report_ids;
    uint8_t report_id;      /* the ID of the keyboard's input report */
    /* Key array: array_count values of array.bit_size bits from
     * array.bit_offset; a value v means usage array_usage_min + v - min. */
    prg32_hid_field_t array;
    uint8_t array_count;
    uint16_t array_usage_min;
    /* Key bitmap: where each key of KEYBOARD_KEYS sits, when it has a bit. */
    prg32_hid_field_t keys[PRG32_HID_KEYBOARD_KEYS];
    /* The whole key bitmap, for typed characters: bitmap_count one-bit
     * values from bitmap.bit_offset, the first one usage bitmap_usage_min. */
    prg32_hid_field_t bitmap;
    uint16_t bitmap_count;
    uint16_t bitmap_usage_min;
    /* Modifier bits: [0] Left Control .. [7] Right GUI (usages 0xE0..0xE7). */
    prg32_hid_field_t modifiers[8];
} prg32_hid_keyboard_layout_t;

/* Typed characters (prg32_read_key): the keys down in the last report, to
 * find the ones newly pressed, and Caps Lock. Zero before the first report. */
typedef struct {
    uint8_t down[32];       /* one bit per Keyboard page usage 0..255 */
    int caps_lock;
} prg32_hid_keyboard_text_t;

/* Read a report descriptor. Returns 1 and fills layout when it holds a
 * top-level Generic Desktop Keyboard application collection with a key array
 * or key bits; returns 0 (layout->valid = 0) otherwise. */
int prg32_hid_keyboard_parse(const uint8_t *desc, size_t len,
                             prg32_hid_keyboard_layout_t *layout);

/* Decode one input report into *buttons (PRG32_BTN_* mask). Returns 1 when
 * the report was the keyboard's and *buttons was updated; 0 when it was
 * another report, or a "rollover" report (too many keys down: the keyboard
 * sends error codes in place of keys), and *buttons is unchanged. */
int prg32_hid_keyboard_decode(const prg32_hid_keyboard_layout_t *layout,
                              const uint8_t *report, size_t len, uint32_t *buttons);

/* The PRG32 button of a Keyboard page usage (HID usage tables, chapter 10),
 * 0 when the key is not mapped. */
uint32_t prg32_hid_keyboard_key_bit(uint16_t usage);

/* The characters of the keys newly pressed in one report, in the order the
 * report lists them, into keys (up to max_keys); returns how many. Keys held
 * from the last report type nothing (no repeat). A rollover report, another
 * report ID, or a report of another device returns 0 and keeps text. */
int prg32_hid_keyboard_typed(const prg32_hid_keyboard_layout_t *layout,
                             const uint8_t *report, size_t len,
                             prg32_hid_keyboard_text_t *text,
                             uint16_t *keys, int max_keys);

/* The character of a Keyboard page usage on a US layout (prg32_read_key
 * values), with shift for the shifted character; 0 for keys that type none
 * (arrows, function keys, modifiers). Letters follow shift alone: Caps Lock
 * is applied by prg32_hid_keyboard_typed(). */
uint16_t prg32_hid_keyboard_ascii(uint16_t usage, int shift);

/* The report descriptor of the boot keyboard (HID 1.11, appendix B.1): the
 * layout of a keyboard switched to the boot protocol. */
extern const uint8_t PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR[];
extern const size_t PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR_SIZE;

#endif
