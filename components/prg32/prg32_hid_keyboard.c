/* USB HID keyboards turned into the PRG32 button mask; see
 * prg32_hid_keyboard.h and docs/hardware/usb_keyboard_mouse.md. */
#include "prg32_hid_keyboard.h"

#include <stdint.h>
#include <string.h>

#include "prg32.h"

/* Keyboard page usages (HID usage tables 1.12, chapter 10). The key codes
 * 1..3 are not keys but errors: 1 (ErrorRollOver) fills the array when more
 * keys are down than the report can list. */
#define KEY_ERROR_UNDEFINED 0x03
#define KEY_LEFT_CONTROL 0xE0

/* Values of one key bitmap looked at: the Keyboard page has 0xE8 usages. */
#define MAX_BITMAP_VALUES 256

/* The same keys as the QEMU keyboard mapper (prg32_qemu_input.c,
 * docs/usage/qemu.md#input-and-controls), so a USB keyboard on the board
 * plays like the computer's keyboard in QEMU. */
static const struct {
    uint16_t usage;
    uint32_t bit;
} KEYBOARD_KEYS[PRG32_HID_KEYBOARD_KEYS] = {
    {0x52, PRG32_BTN_UP},      /* Up arrow */
    {0x51, PRG32_BTN_DOWN},    /* Down arrow */
    {0x50, PRG32_BTN_LEFT},    /* Left arrow */
    {0x4F, PRG32_BTN_RIGHT},   /* Right arrow */
    {0x1A, PRG32_BTN_UP},      /* W */
    {0x16, PRG32_BTN_DOWN},    /* S */
    {0x04, PRG32_BTN_LEFT},    /* A */
    {0x07, PRG32_BTN_RIGHT},   /* D */
    {0x28, PRG32_BTN_SELECT},  /* Enter */
    {0x2C, PRG32_BTN_SELECT},  /* Space */
    {0x0B, PRG32_BTN_A},       /* H */
    {0x1D, PRG32_BTN_A},       /* Z */
    {0x0D, PRG32_BTN_B},       /* J */
    {0x1B, PRG32_BTN_B},       /* X */
    {0x2A, PRG32_BTN_B},       /* Backspace */
    {0x29, PRG32_BTN_B},       /* Esc */
    {0x0E, PRG32_BTN_C},       /* K */
    {0x06, PRG32_BTN_C},       /* C */
    {0x0F, PRG32_BTN_D},       /* L */
    {0x19, PRG32_BTN_D},       /* V */
    {0x14, PRG32_BTN_L},       /* Q */
    {0x08, PRG32_BTN_R},       /* E */
};

uint32_t prg32_hid_keyboard_key_bit(uint16_t usage) {
    for (int i = 0; i < PRG32_HID_KEYBOARD_KEYS; ++i) {
        if (KEYBOARD_KEYS[i].usage == usage) {
            return KEYBOARD_KEYS[i].bit;
        }
    }
    return 0;
}

/* Parser state while the descriptor is walked. */
typedef struct {
    prg32_hid_keyboard_layout_t *layout;
    uint8_t collection_index;   /* the keyboard's collection; 0 until found */
    int has_keys;
} keyboard_parse_t;

static int is_keyboard_collection(uint32_t collection_usage) {
    return collection_usage ==
           ((uint32_t)PRG32_HID_PAGE_GENERIC_DESKTOP << 16 | PRG32_HID_GD_KEYBOARD);
}

/* An Input item of the keyboard: a key array or key bits. Modifier keys
 * (Shift, Control...) are key bits 0xE0..0xE7: they press no button but
 * give typed characters their Shift. */
static void keyboard_input(void *context, const prg32_hid_input_item_t *item) {
    keyboard_parse_t *parse = (keyboard_parse_t *)context;
    prg32_hid_keyboard_layout_t *layout = parse->layout;
    if (parse->collection_index == 0) {
        if (!is_keyboard_collection(item->collection_usage)) {
            return;
        }
        parse->collection_index = item->collection_index;
        layout->report_id = item->report_id;
    }
    if (item->collection_index != parse->collection_index ||
        item->report_id != layout->report_id ||
        (item->flags & PRG32_HID_INPUT_CONSTANT) ||
        item->report_size == 0 || item->report_size > 32) {
        return;
    }
    if (item->flags & PRG32_HID_INPUT_VARIABLE) {
        uint32_t count = item->report_count;
        if (count > MAX_BITMAP_VALUES) {
            count = MAX_BITMAP_VALUES;
        }
        /* A run of one-bit keys below the modifiers is the key bitmap of an
         * n-key-rollover keyboard; the first one is kept for typing. */
        uint32_t first = prg32_hid_item_usage(item, 0);
        if (layout->bitmap.bit_size == 0 && item->report_size == 1 && item->has_usage_min &&
            (first >> 16) == PRG32_HID_PAGE_KEYBOARD && (first & 0xFFFFu) < KEY_LEFT_CONTROL &&
            count > 8) {
            layout->bitmap = prg32_hid_item_field(item, 0);
            layout->bitmap_count = (uint16_t)count;
            layout->bitmap_usage_min = (uint16_t)(first & 0xFFFFu);
            parse->has_keys = 1;
        }
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t usage = prg32_hid_item_usage(item, i);
            if ((usage >> 16) != PRG32_HID_PAGE_KEYBOARD) {
                continue;
            }
            uint16_t id = (uint16_t)(usage & 0xFFFFu);
            if (id >= KEY_LEFT_CONTROL && id <= KEY_LEFT_CONTROL + 7) {
                layout->modifiers[id - KEY_LEFT_CONTROL] = prg32_hid_item_field(item, i);
                continue;
            }
            for (int k = 0; k < PRG32_HID_KEYBOARD_KEYS; ++k) {
                if (KEYBOARD_KEYS[k].usage == (usage & 0xFFFFu)) {
                    layout->keys[k] = prg32_hid_item_field(item, i);
                    parse->has_keys = 1;
                }
            }
        }
        return;
    }
    /* A key array on the Keyboard page; the first one is read. */
    uint32_t first = prg32_hid_item_usage(item, 0);
    if (layout->array.bit_size == 0 && (first >> 16) == PRG32_HID_PAGE_KEYBOARD &&
        item->report_count > 0) {
        layout->array = prg32_hid_item_field(item, 0);
        layout->array_count = (uint8_t)(item->report_count > PRG32_HID_KEYBOARD_ARRAY_MAX
                                            ? PRG32_HID_KEYBOARD_ARRAY_MAX
                                            : item->report_count);
        layout->array_usage_min = (uint16_t)(first & 0xFFFFu);
        parse->has_keys = 1;
    }
}

int prg32_hid_keyboard_parse(const uint8_t *desc, size_t len,
                             prg32_hid_keyboard_layout_t *layout) {
    memset(layout, 0, sizeof(*layout));
    keyboard_parse_t parse = {layout, 0, 0};
    int uses_report_ids = 0;
    if (!prg32_hid_descriptor_walk(desc, len, keyboard_input, &parse, &uses_report_ids) ||
        !parse.has_keys) {
        memset(layout, 0, sizeof(*layout));
        return 0;
    }
    layout->uses_report_ids = uses_report_ids;
    layout->valid = 1;
    return 1;
}

int prg32_hid_keyboard_decode(const prg32_hid_keyboard_layout_t *layout,
                              const uint8_t *report, size_t len, uint32_t *buttons) {
    if (!layout->valid) {
        return 0;
    }
    report = prg32_hid_report_body(layout->uses_report_ids, layout->report_id, report, &len);
    if (report == NULL) {
        return 0;
    }

    uint32_t mask = 0;
    int32_t value;
    for (int i = 0; i < layout->array_count; ++i) {
        prg32_hid_field_t entry = layout->array;
        entry.bit_offset = (uint16_t)(entry.bit_offset + i * entry.bit_size);
        if (!prg32_hid_read_field(&entry, report, len, &value) ||
            value < entry.logical_min || value > entry.logical_max) {
            continue;   /* past the report end, or out of range: no key */
        }
        uint32_t usage = (uint32_t)layout->array_usage_min +
                         (uint32_t)(value - entry.logical_min);
        if (usage == 0) {
            continue;   /* empty entry */
        }
        if (usage <= KEY_ERROR_UNDEFINED) {
            return 0;   /* rollover: keep the keys of the last good report */
        }
        if (usage < KEY_LEFT_CONTROL) {
            mask |= prg32_hid_keyboard_key_bit((uint16_t)usage);
        }
    }
    for (int k = 0; k < PRG32_HID_KEYBOARD_KEYS; ++k) {
        if (prg32_hid_read_field(&layout->keys[k], report, len, &value) && value != 0) {
            mask |= KEYBOARD_KEYS[k].bit;
        }
    }
    *buttons = mask;
    return 1;
}

/* ---- Typed characters (prg32_read_key) ------------------------------------ */

#define KEY_CAPS_LOCK 0x39

/* Usages 0x1E..0x38 on a US layout: unshifted and shifted. */
static const char US_KEYS[][2] = {
    {'1', '!'}, {'2', '@'}, {'3', '#'}, {'4', '$'}, {'5', '%'},     /* 1E..22 */
    {'6', '^'}, {'7', '&'}, {'8', '*'}, {'9', '('}, {'0', ')'},     /* 23..27 */
    {'\n', '\n'}, {27, 27}, {8, 8}, {'\t', '\t'}, {' ', ' '},     /* 28..2C */
    {'-', '_'}, {'=', '+'}, {'[', '{'}, {']', '}'}, {'\\', '|'},    /* 2D..31 */
    {'#', '~'}, {';', ':'}, {'\'', '"'}, {'`', '~'}, {',', '<'},    /* 32..36 */
    {'.', '>'}, {'/', '?'},                                         /* 37..38 */
};

/* Keypad 0x54..0x63: / * - + Enter 1..9 0 . (as typed with Num Lock on). */
static const char KEYPAD_KEYS[] = "/*-+\n1234567890.";

uint16_t prg32_hid_keyboard_ascii(uint16_t usage, int shift) {
    if (usage >= 0x04 && usage <= 0x1D) {
        return (uint16_t)((shift ? 'A' : 'a') + (usage - 0x04));
    }
    if (usage >= 0x1E && usage <= 0x38) {
        return (uint16_t)(unsigned char)US_KEYS[usage - 0x1E][shift ? 1 : 0];
    }
    if (usage == 0x4C) {
        return 127;   /* Delete (forward) */
    }
    if (usage >= 0x54 && usage <= 0x63) {
        return (uint16_t)(unsigned char)KEYPAD_KEYS[usage - 0x54];
    }
    return 0;
}

static int is_down(const uint8_t *down, uint32_t usage) {
    return usage < 256 && (down[usage / 8] & (1u << (usage % 8)));
}

static void set_down(uint8_t *down, uint32_t usage) {
    if (usage < 256) {
        down[usage / 8] |= (uint8_t)(1u << (usage % 8));
    }
}

/* Add a key to the list of new presses when it was not down before. */
static void typed_key(prg32_hid_keyboard_text_t *text, uint8_t *now, uint32_t usage,
                      uint16_t *pressed, int *count) {
    if (usage == 0 || usage >= 256 || is_down(now, usage)) {
        return;   /* no key, or listed twice in one report */
    }
    set_down(now, usage);
    if (!is_down(text->down, usage) && *count < PRG32_HID_KEYBOARD_ARRAY_MAX) {
        pressed[(*count)++] = (uint16_t)usage;
    }
}

int prg32_hid_keyboard_typed(const prg32_hid_keyboard_layout_t *layout,
                             const uint8_t *report, size_t len,
                             prg32_hid_keyboard_text_t *text,
                             uint16_t *keys, int max_keys) {
    if (!layout->valid) {
        return 0;
    }
    report = prg32_hid_report_body(layout->uses_report_ids, layout->report_id, report, &len);
    if (report == NULL) {
        return 0;
    }

    uint8_t now[32];
    memset(now, 0, sizeof(now));
    uint16_t pressed[PRG32_HID_KEYBOARD_ARRAY_MAX];
    int pressed_count = 0;
    int32_t value;

    /* Key array, in the order the keyboard lists the keys. */
    for (int i = 0; i < layout->array_count; ++i) {
        prg32_hid_field_t entry = layout->array;
        entry.bit_offset = (uint16_t)(entry.bit_offset + i * entry.bit_size);
        if (!prg32_hid_read_field(&entry, report, len, &value) ||
            value < entry.logical_min || value > entry.logical_max) {
            continue;
        }
        uint32_t usage = (uint32_t)layout->array_usage_min +
                         (uint32_t)(value - entry.logical_min);
        if (usage >= 1 && usage <= KEY_ERROR_UNDEFINED) {
            return 0;   /* rollover: nothing is known about the keys */
        }
        typed_key(text, now, usage, pressed, &pressed_count);
    }
    /* Key bitmap, in usage order. */
    for (uint16_t i = 0; i < layout->bitmap_count; ++i) {
        prg32_hid_field_t bit = layout->bitmap;
        bit.bit_offset = (uint16_t)(bit.bit_offset + i);
        if (prg32_hid_read_field(&bit, report, len, &value) && value != 0) {
            typed_key(text, now, (uint32_t)layout->bitmap_usage_min + i, pressed,
                      &pressed_count);
        }
    }

    /* Shift: Left Shift (0xE1) or Right Shift (0xE5). */
    int shift = 0;
    if ((prg32_hid_read_field(&layout->modifiers[1], report, len, &value) && value) ||
        (prg32_hid_read_field(&layout->modifiers[5], report, len, &value) && value)) {
        shift = 1;
    }

    uint16_t modifiers = 0;
    /* Ctrl: Left Ctrl (0), Right Ctrl (4) */
    if ((prg32_hid_read_field(&layout->modifiers[0], report, len, &value) && value) || 
        (prg32_hid_read_field(&layout->modifiers[4], report, len, &value) && value)) {
        modifiers |= PRG32_KEY_MOD_CTRL;
    }

    /* Ctrl: Left Ctrl (0), Right Ctrl (4) */
    if ((prg32_hid_read_field(&layout->modifiers[0], report, len, &value) && value) || 
        (prg32_hid_read_field(&layout->modifiers[4], report, len, &value) && value)) {
        modifiers |= PRG32_KEY_MOD_CTRL;
    }
    
    /* Alt: Left Alt (2), Right Alt (6) */
    if ((prg32_hid_read_field(&layout->modifiers[2], report, len, &value) && value) || 
        (prg32_hid_read_field(&layout->modifiers[6], report, len, &value) && value)) {
        modifiers |= PRG32_KEY_MOD_ALT;
    }
    
    int typed = 0;
    for (int i = 0; i < pressed_count; ++i) {
        uint16_t usage = pressed[i];
        if (usage == KEY_CAPS_LOCK) {
            text->caps_lock = !text->caps_lock;
            continue;
        }
        /* Caps Lock turns letters only, as on a computer. */
        int letter = usage >= 0x04 && usage <= 0x1D;
        uint16_t key = prg32_hid_keyboard_ascii(usage, letter ? (shift ^ text->caps_lock) : shift);
        if (key != 0 && typed < max_keys) {
            keys[typed++] = key | modifiers;
        }
    }
    memcpy(text->down, now, sizeof(now));
    return typed;
}

/* HID 1.11, appendix B.1: modifier bits, a reserved byte, six key codes
 * (input); five LED bits and padding (output). */
const uint8_t PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR[] = {
    0x05, 0x01,        /* Usage Page (Generic Desktop) */
    0x09, 0x06,        /* Usage (Keyboard) */
    0xA1, 0x01,        /* Collection (Application) */
    0x05, 0x07,        /*   Usage Page (Keyboard) */
    0x19, 0xE0,        /*   Usage Minimum (Left Control) */
    0x29, 0xE7,        /*   Usage Maximum (Right GUI) */
    0x15, 0x00,        /*   Logical Minimum (0) */
    0x25, 0x01,        /*   Logical Maximum (1) */
    0x75, 0x01,        /*   Report Size (1) */
    0x95, 0x08,        /*   Report Count (8) */
    0x81, 0x02,        /*   Input (Data, Variable): modifiers */
    0x95, 0x01,        /*   Report Count (1) */
    0x75, 0x08,        /*   Report Size (8) */
    0x81, 0x01,        /*   Input (Constant): reserved byte */
    0x95, 0x05,        /*   Report Count (5) */
    0x75, 0x01,        /*   Report Size (1) */
    0x05, 0x08,        /*   Usage Page (LEDs) */
    0x19, 0x01,        /*   Usage Minimum (Num Lock) */
    0x29, 0x05,        /*   Usage Maximum (Kana) */
    0x91, 0x02,        /*   Output (Data, Variable): LEDs */
    0x95, 0x01,        /*   Report Count (1) */
    0x75, 0x03,        /*   Report Size (3) */
    0x91, 0x01,        /*   Output (Constant): padding */
    0x95, 0x06,        /*   Report Count (6) */
    0x75, 0x08,        /*   Report Size (8) */
    0x15, 0x00,        /*   Logical Minimum (0) */
    0x25, 0x65,        /*   Logical Maximum (101) */
    0x05, 0x07,        /*   Usage Page (Keyboard) */
    0x19, 0x00,        /*   Usage Minimum (0) */
    0x29, 0x65,        /*   Usage Maximum (101) */
    0x81, 0x00,        /*   Input (Data, Array): key codes */
    0xC0,              /* End Collection */
};
const size_t PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR_SIZE = sizeof(PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR);
