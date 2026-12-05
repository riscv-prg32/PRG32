#ifndef PRG32_HID_DESCRIPTOR_H
#define PRG32_HID_DESCRIPTOR_H

/* HID report descriptors, read without I/O (docs/hardware/usb_gamepad.md).
 *
 * A HID device describes its input reports in a report descriptor. This file
 * walks that descriptor once and calls back for every Input item: where its
 * values sit in the report, how wide they are, their logical range, their
 * usages, and the top-level application collection they belong to (a
 * Gamepad, a Keyboard, a Mouse...). The game controller, keyboard, and mouse
 * decoders (prg32_hid_gamepad.c, prg32_hid_keyboard.c, prg32_hid_mouse.c)
 * each keep the items of their own collection.
 *
 * Like prg32_input_common.c, it does no I/O and takes no lock, so the host
 * tests in tests/ run it on a computer. Every loop is bounded by the
 * descriptor length, so a malformed descriptor can only be refused, never
 * read past its end. */

#include <stddef.h>
#include <stdint.h>

/* Usage pages and the Generic Desktop usages the decoders look for. */
#define PRG32_HID_PAGE_GENERIC_DESKTOP 0x01
#define PRG32_HID_PAGE_KEYBOARD 0x07
#define PRG32_HID_PAGE_BUTTON 0x09

#define PRG32_HID_GD_POINTER 0x01
#define PRG32_HID_GD_MOUSE 0x02
#define PRG32_HID_GD_JOYSTICK 0x04
#define PRG32_HID_GD_GAMEPAD 0x05
#define PRG32_HID_GD_KEYBOARD 0x06
#define PRG32_HID_GD_X 0x30
#define PRG32_HID_GD_Y 0x31
#define PRG32_HID_GD_WHEEL 0x38
#define PRG32_HID_GD_HAT_SWITCH 0x39
#define PRG32_HID_GD_DPAD_UP 0x90
#define PRG32_HID_GD_DPAD_DOWN 0x91
#define PRG32_HID_GD_DPAD_RIGHT 0x92
#define PRG32_HID_GD_DPAD_LEFT 0x93

/* Input item flags (HID 1.11, 6.2.2.5). */
#define PRG32_HID_INPUT_CONSTANT 0x01   /* padding, not data */
#define PRG32_HID_INPUT_VARIABLE 0x02   /* one value per usage; else an array */
#define PRG32_HID_INPUT_RELATIVE 0x04   /* change since the last report */

/* Usages kept per Input item; a longer usage list repeats its last usage. */
#define PRG32_HID_MAX_ITEM_USAGES 32

/* Where one value sits in an input report. bit_size 0 means "not present". */
typedef struct {
    uint16_t bit_offset;    /* from the first byte after the report ID */
    uint8_t bit_size;       /* 1..32 */
    int32_t logical_min;
    int32_t logical_max;
} prg32_hid_field_t;

/* One Input item, as the callback sees it. Values number i = 0 ..
 * report_count - 1 sit at bit_offset + i * report_size. */
typedef struct {
    uint32_t collection_usage;  /* page << 16 | usage of the top-level
                                   application collection; 0 outside one */
    uint8_t collection_index;   /* 1 for the descriptor's first application
                                   collection, 2 for the next...; 0 outside */
    uint8_t report_id;          /* 0 when the device uses no report IDs */
    uint32_t bit_offset;
    uint32_t report_size;       /* bits per value */
    uint32_t report_count;      /* number of values */
    int32_t logical_min;
    int32_t logical_max;
    uint32_t flags;             /* PRG32_HID_INPUT_* */
    /* Usages: a list (usage_count > 0) or a range (has_usage_min). */
    uint32_t usages[PRG32_HID_MAX_ITEM_USAGES];   /* page << 16 | usage */
    int usage_count;
    uint32_t usage_min;
    uint32_t usage_max;
    int has_usage_min;
    int has_usage_max;
} prg32_hid_input_item_t;

typedef void (*prg32_hid_input_fn)(void *context, const prg32_hid_input_item_t *item);

/* Walk a report descriptor and call on_input for every Input item. Returns 1
 * when the whole descriptor was read, with *uses_report_ids (if not NULL) set
 * when it declares report IDs; returns 0 for a malformed descriptor (an item
 * past the end, unbalanced collections or Push/Pop, report ID 0, a report
 * larger than any USB report). The callback may already have been called
 * when 0 is returned: callers throw their layout away then. */
int prg32_hid_descriptor_walk(const uint8_t *desc, size_t len,
                              prg32_hid_input_fn on_input, void *context,
                              int *uses_report_ids);

/* The usage of value number index of an Input item (HID 1.11, 6.2.2.8): a
 * usage list gives one usage per value and repeats its last one; a range
 * counts up from its minimum and stops at its maximum. 0 when there is none. */
uint32_t prg32_hid_item_usage(const prg32_hid_input_item_t *item, uint32_t index);

/* A field for value number index of an Input item. */
prg32_hid_field_t prg32_hid_item_field(const prg32_hid_input_item_t *item, uint32_t index);

/* Read one field of a report (report ID byte already removed); returns 0 when
 * the field is absent or past the report end. Signed when logical_min < 0. */
int prg32_hid_read_field(const prg32_hid_field_t *field, const uint8_t *data,
                         size_t len, int32_t *out);

/* Strip the report ID: returns the report body, or NULL when the report is
 * not report_id (or empty). With uses_report_ids 0 the report is the body. */
const uint8_t *prg32_hid_report_body(int uses_report_ids, uint8_t report_id,
                                     const uint8_t *report, size_t *len);

#endif
