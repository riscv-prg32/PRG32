/* USB HID game controllers turned into the PRG32 button mask and axes; see
 * prg32_hid_gamepad.h and docs/hardware/usb_gamepad.md.
 *
 * The report descriptor is a list of short items (USB HID 1.11, section 6.2.2).
 * Each item starts with a prefix byte:
 *
 *   bits 7..4  tag    (what the item is)
 *   bits 3..2  type   (0 Main, 1 Global, 2 Local)
 *   bits 1..0  size   (0, 1, 2, or 4 data bytes)
 *
 * Global items (usage page, logical range, report size and count, report ID)
 * stay in force until changed. Local items (usages) apply to the next Main
 * item only. An Input main item then places report_count values of
 * report_size bits each, one after the other, in the input report. */
#include "prg32_hid_gamepad.h"

#include <string.h>

#include "prg32.h"
#include "prg32_input_common.h"

/* Item types and tags used here. */
#define ITEM_TYPE_MAIN 0
#define ITEM_TYPE_GLOBAL 1
#define ITEM_TYPE_LOCAL 2

#define MAIN_INPUT 0x8
#define MAIN_COLLECTION 0xA
#define MAIN_END_COLLECTION 0xC

#define GLOBAL_USAGE_PAGE 0x0
#define GLOBAL_LOGICAL_MIN 0x1
#define GLOBAL_LOGICAL_MAX 0x2
#define GLOBAL_REPORT_SIZE 0x7
#define GLOBAL_REPORT_ID 0x8
#define GLOBAL_REPORT_COUNT 0x9
#define GLOBAL_PUSH 0xA
#define GLOBAL_POP 0xB

#define LOCAL_USAGE 0x0
#define LOCAL_USAGE_MIN 0x1
#define LOCAL_USAGE_MAX 0x2

#define LONG_ITEM_PREFIX 0xFE

/* Input item flags (bit 0 Constant, bit 1 Variable). */
#define INPUT_CONSTANT 0x01
#define INPUT_VARIABLE 0x02

#define COLLECTION_APPLICATION 0x01

/* Usage pages and Generic Desktop usages. */
#define PAGE_GENERIC_DESKTOP 0x01
#define PAGE_BUTTON 0x09
#define GD_JOYSTICK 0x04
#define GD_GAMEPAD 0x05
#define GD_X 0x30
#define GD_Y 0x31
#define GD_HAT_SWITCH 0x39
#define GD_DPAD_UP 0x90
#define GD_DPAD_DOWN 0x91
#define GD_DPAD_RIGHT 0x92
#define GD_DPAD_LEFT 0x93

/* Bounds that keep parsing finite on any input. */
#define MAX_USAGES 32          /* usages kept per Main item */
#define MAX_PUSH_DEPTH 4       /* Push/Pop nesting */
#define MAX_REPORT_BITS 8192   /* 1024-byte report, the high-speed maximum */
#define MAX_MAPPED_VALUES 64   /* values of one Input item looked at */

typedef struct {
    uint16_t usage_page;
    int32_t logical_min;
    int32_t logical_max;
    uint32_t report_size;
    uint32_t report_count;
    uint8_t report_id;
} global_state_t;

typedef struct {
    uint32_t usages[MAX_USAGES];   /* page << 16 | usage */
    int usage_count;
    uint32_t usage_min;            /* page << 16 | usage */
    uint32_t usage_max;
    int has_usage_min;
    int has_usage_max;
} local_state_t;

/* Data bytes of an item, read as unsigned and as signed. */
static uint32_t item_unsigned(const uint8_t *data, int size) {
    uint32_t value = 0;
    for (int i = 0; i < size; ++i) {
        value |= (uint32_t)data[i] << (8 * i);
    }
    return value;
}

static int32_t item_signed(const uint8_t *data, int size) {
    uint32_t value = item_unsigned(data, size);
    if (size > 0 && size < 4 && (value & (1u << (8 * size - 1)))) {
        value |= ~0u << (8 * size);   /* sign-extend */
    }
    return (int32_t)value;
}

/* A usage with its page: a 4-byte usage carries its own page, a shorter one
 * takes the current usage page. */
static uint32_t full_usage(uint32_t value, int size, uint16_t page) {
    if (size == 4) {
        return value;
    }
    return ((uint32_t)page << 16) | (value & 0xFFFFu);
}

/* The usage of value number index of an Input item (HID 1.11, 6.2.2.8): a
 * usage list gives one usage per value and repeats its last one; a range
 * counts up from its minimum and stops at its maximum. */
static uint32_t usage_for(const local_state_t *local, uint32_t index) {
    if (local->usage_count > 0) {
        if (index >= (uint32_t)local->usage_count) {
            index = (uint32_t)local->usage_count - 1;
        }
        return local->usages[index];
    }
    if (local->has_usage_min) {
        uint32_t usage = local->usage_min + index;
        if (local->has_usage_max && usage > local->usage_max) {
            usage = local->usage_max;
        }
        return usage;
    }
    return 0;
}

/* Some descriptors give a logical maximum such as 255 in one byte (0xFF),
 * which reads as -1 when signed. With a non-negative minimum, read the
 * maximum as unsigned. */
static int32_t fix_logical_max(int32_t min, int32_t max, uint32_t max_unsigned) {
    if (min >= 0 && max < min) {
        return (int32_t)max_unsigned;
    }
    return max;
}

/* When a usage appears twice, the last one wins: some cheap pads (USB SNES
 * copies) list X four times and send the real X in the fourth byte, leaving
 * the others at the centre. */
static void set_field(prg32_hid_field_t *field, uint32_t bit_offset,
                      const global_state_t *global) {
    field->bit_offset = (uint16_t)bit_offset;
    field->bit_size = (uint8_t)global->report_size;
    field->logical_min = global->logical_min;
    field->logical_max = global->logical_max;
}

/* Record the values of one Input item that the PRG32 mask uses. */
static void map_input(prg32_hid_gamepad_layout_t *layout, const local_state_t *local,
                      const global_state_t *global, uint32_t bit_offset) {
    if (global->report_size == 0 || global->report_size > 32) {
        return;
    }
    uint32_t count = global->report_count;
    if (count > MAX_MAPPED_VALUES) {
        count = MAX_MAPPED_VALUES;
    }
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t usage = usage_for(local, i);
        uint16_t page = (uint16_t)(usage >> 16);
        uint16_t id = (uint16_t)(usage & 0xFFFFu);
        uint32_t offset = bit_offset + i * global->report_size;
        if (page == PAGE_BUTTON && id >= 1 && id <= PRG32_HID_MAX_BUTTONS) {
            set_field(&layout->buttons[id - 1], offset, global);
            if (id > layout->button_count) {
                layout->button_count = (uint8_t)id;
            }
        } else if (page == PAGE_GENERIC_DESKTOP) {
            switch (id) {
                case GD_X: set_field(&layout->x, offset, global); break;
                case GD_Y: set_field(&layout->y, offset, global); break;
                case GD_HAT_SWITCH: set_field(&layout->hat, offset, global); break;
                case GD_DPAD_UP: set_field(&layout->dpad[0], offset, global); break;
                case GD_DPAD_DOWN: set_field(&layout->dpad[1], offset, global); break;
                case GD_DPAD_RIGHT: set_field(&layout->dpad[2], offset, global); break;
                case GD_DPAD_LEFT: set_field(&layout->dpad[3], offset, global); break;
                default: break;
            }
        }
    }
}

static int layout_has_inputs(const prg32_hid_gamepad_layout_t *layout) {
    if (layout->x.bit_size && layout->y.bit_size) {
        return 1;
    }
    if (layout->hat.bit_size || layout->button_count > 0) {
        return 1;
    }
    for (int i = 0; i < 4; ++i) {
        if (layout->dpad[i].bit_size) {
            return 1;
        }
    }
    return 0;
}

int prg32_hid_gamepad_parse(const uint8_t *desc, size_t len,
                            prg32_hid_gamepad_layout_t *layout) {
    memset(layout, 0, sizeof(*layout));
    if (desc == NULL) {
        return 0;
    }

    global_state_t global;
    global_state_t pushed[MAX_PUSH_DEPTH];
    int push_depth = 0;
    local_state_t local;
    memset(&global, 0, sizeof(global));
    memset(&local, 0, sizeof(local));

    /* Input bit position of each report ID, counted over the whole
     * descriptor: other collections can share the controller's report. */
    uint16_t input_bits[256];
    memset(input_bits, 0, sizeof(input_bits));

    int depth = 0;               /* collection nesting */
    int controller_depth = -1;   /* depth of the controller collection */
    int controller_done = 0;     /* its End Collection was seen */
    int controller_has_id = 0;   /* its report ID was taken */

    size_t i = 0;
    while (i < len) {
        uint8_t prefix = desc[i];
        if (prefix == LONG_ITEM_PREFIX) {
            /* Long item: prefix, data size, tag, data. Not used by HID 1.11. */
            if (i + 1 >= len) {
                return 0;
            }
            i += 3u + desc[i + 1];
            continue;
        }
        int size = prefix & 0x3;
        if (size == 3) {
            size = 4;
        }
        int type = (prefix >> 2) & 0x3;
        int tag = (prefix >> 4) & 0xF;
        if (i + 1 + (size_t)size > len) {
            return 0;   /* an item runs past the end */
        }
        const uint8_t *data = &desc[i + 1];
        uint32_t value = item_unsigned(data, size);
        int32_t svalue = item_signed(data, size);
        i += 1u + (size_t)size;

        if (type == ITEM_TYPE_GLOBAL) {
            switch (tag) {
                case GLOBAL_USAGE_PAGE: global.usage_page = (uint16_t)value; break;
                case GLOBAL_LOGICAL_MIN: global.logical_min = svalue; break;
                case GLOBAL_LOGICAL_MAX:
                    global.logical_max = fix_logical_max(global.logical_min, svalue, value);
                    break;
                case GLOBAL_REPORT_SIZE: global.report_size = value; break;
                case GLOBAL_REPORT_COUNT: global.report_count = value; break;
                case GLOBAL_REPORT_ID:
                    if (value == 0 || value > 255) {
                        return 0;   /* report ID 0 is reserved */
                    }
                    global.report_id = (uint8_t)value;
                    layout->uses_report_ids = 1;
                    break;
                case GLOBAL_PUSH:
                    if (push_depth >= MAX_PUSH_DEPTH) {
                        return 0;
                    }
                    pushed[push_depth++] = global;
                    break;
                case GLOBAL_POP:
                    if (push_depth == 0) {
                        return 0;
                    }
                    global = pushed[--push_depth];
                    break;
                default:
                    break;
            }
        } else if (type == ITEM_TYPE_LOCAL) {
            switch (tag) {
                case LOCAL_USAGE:
                    if (local.usage_count < MAX_USAGES) {
                        local.usages[local.usage_count++] =
                            full_usage(value, size, global.usage_page);
                    }
                    break;
                case LOCAL_USAGE_MIN:
                    local.usage_min = full_usage(value, size, global.usage_page);
                    local.has_usage_min = 1;
                    break;
                case LOCAL_USAGE_MAX:
                    local.usage_max = full_usage(value, size, global.usage_page);
                    local.has_usage_max = 1;
                    break;
                default:
                    break;
            }
        } else if (type == ITEM_TYPE_MAIN) {
            if (tag == MAIN_COLLECTION) {
                uint32_t usage = usage_for(&local, 0);
                uint16_t id = (uint16_t)(usage & 0xFFFFu);
                if (value == COLLECTION_APPLICATION && controller_depth < 0 &&
                    !controller_done && (usage >> 16) == PAGE_GENERIC_DESKTOP &&
                    (id == GD_JOYSTICK || id == GD_GAMEPAD)) {
                    controller_depth = depth;
                    layout->usage = id;
                }
                if (++depth > 32) {
                    return 0;
                }
            } else if (tag == MAIN_END_COLLECTION) {
                if (depth == 0) {
                    return 0;
                }
                --depth;
                if (controller_depth == depth) {
                    controller_depth = -1;
                    controller_done = 1;
                }
            } else if (tag == MAIN_INPUT) {
                uint64_t bits = (uint64_t)global.report_size * global.report_count;
                uint32_t start = input_bits[global.report_id];
                if (start + bits > MAX_REPORT_BITS) {
                    return 0;   /* larger than any USB report */
                }
                if (controller_depth >= 0) {
                    if (!controller_has_id) {
                        layout->report_id = global.report_id;
                        controller_has_id = 1;
                    }
                    /* Constant values are padding; arrays (key lists) are not
                     * used by game controllers for buttons or axes. */
                    if (global.report_id == layout->report_id &&
                        !(value & INPUT_CONSTANT) && (value & INPUT_VARIABLE)) {
                        map_input(layout, &local, &global, start);
                    }
                }
                input_bits[global.report_id] = (uint16_t)(start + (uint32_t)bits);
            }
            /* Output and Feature items have their own reports: nothing to do. */
            memset(&local, 0, sizeof(local));
        }
    }

    if (layout->usage == 0 || !layout_has_inputs(layout)) {
        memset(layout, 0, sizeof(*layout));
        return 0;
    }
    for (int b = 0; b < PRG32_HID_MAX_BUTTONS; ++b) {
        layout->button_map[b] = prg32_hid_gamepad_button_bit(b + 1, layout->button_count);
    }
    layout->valid = 1;
    return 1;
}

/* Read one field; returns 0 when the field is absent or past the report end. */
static int read_field(const prg32_hid_field_t *field, const uint8_t *data, size_t len,
                      int32_t *out) {
    if (field->bit_size == 0) {
        return 0;
    }
    uint32_t end = (uint32_t)field->bit_offset + field->bit_size;
    if (end > len * 8u) {
        return 0;
    }
    uint32_t value = 0;
    for (uint32_t bit = 0; bit < field->bit_size; ++bit) {
        uint32_t position = field->bit_offset + bit;
        if (data[position / 8] & (1u << (position % 8))) {
            value |= 1u << bit;
        }
    }
    if (field->logical_min < 0 && field->bit_size < 32 &&
        (value & (1u << (field->bit_size - 1)))) {
        value |= ~0u << field->bit_size;   /* sign-extend */
    }
    *out = (int32_t)value;
    return 1;
}

/* One axis to -127..127 around the middle of its logical range. */
static int scale_axis(const prg32_hid_field_t *field, int32_t raw) {
    int32_t min = field->logical_min;
    int32_t max = field->logical_max;
    if (max - min < 2) {
        return 0;
    }
    int32_t center = min + (max - min + 1) / 2;
    return prg32_input_scale_axis(raw, min, center, max, PRG32_HID_AXIS_DEADZONE);
}

/* Hat switch positions, clockwise from north. */
static const uint32_t HAT8[8] = {
    PRG32_BTN_UP,
    PRG32_BTN_UP | PRG32_BTN_RIGHT,
    PRG32_BTN_RIGHT,
    PRG32_BTN_DOWN | PRG32_BTN_RIGHT,
    PRG32_BTN_DOWN,
    PRG32_BTN_DOWN | PRG32_BTN_LEFT,
    PRG32_BTN_LEFT,
    PRG32_BTN_UP | PRG32_BTN_LEFT,
};

static const uint32_t HAT4[4] = {
    PRG32_BTN_UP, PRG32_BTN_RIGHT, PRG32_BTN_DOWN, PRG32_BTN_LEFT,
};

/* A value outside the logical range is the hat's "released" position. */
static uint32_t hat_bits(const prg32_hid_field_t *field, int32_t value) {
    int32_t positions = field->logical_max - field->logical_min + 1;
    int32_t position = value - field->logical_min;
    if (position < 0 || position >= positions) {
        return 0;
    }
    if (positions == 8) {
        return HAT8[position];
    }
    if (positions == 4) {
        return HAT4[position];
    }
    return 0;
}

static const uint32_t DPAD_BITS[4] = {
    PRG32_BTN_UP, PRG32_BTN_DOWN, PRG32_BTN_RIGHT, PRG32_BTN_LEFT,
};

/* Most HID gamepads number their buttons like this (DirectInput order):
 * 1 left face, 2 bottom face, 3 right face, 4 top face, 5/6 shoulders,
 * 7/8 triggers, 9 select/back, 10 start. PRG32 A is the bottom face button
 * (accept) and B the right one (back). START and SELECT are one button. */
static const uint32_t GAMEPAD_BUTTONS[PRG32_HID_MAX_BUTTONS] = {
    PRG32_BTN_C,      /* 1  left face (X, Square) */
    PRG32_BTN_A,      /* 2  bottom face (A, Cross) */
    PRG32_BTN_B,      /* 3  right face (B, Circle) */
    PRG32_BTN_D,      /* 4  top face (Y, Triangle) */
    PRG32_BTN_L,      /* 5  left shoulder */
    PRG32_BTN_R,      /* 6  right shoulder */
    PRG32_BTN_L,      /* 7  left trigger */
    PRG32_BTN_R,      /* 8  right trigger */
    PRG32_BTN_START,  /* 9  select / back / share */
    PRG32_BTN_START,  /* 10 start / options */
    0, 0, 0, 0, 0, 0, /* 11..16 stick clicks, home, others: not mapped */
};

/* A simple joystick with four buttons or fewer: trigger first. */
static const uint32_t JOYSTICK_BUTTONS[4] = {
    PRG32_BTN_A, PRG32_BTN_B, PRG32_BTN_C, PRG32_BTN_D,
};

uint32_t prg32_hid_gamepad_button_bit(int hid_button, int button_count) {
    if (hid_button < 1 || hid_button > PRG32_HID_MAX_BUTTONS) {
        return 0;
    }
    if (button_count <= 4) {
        return hid_button <= 4 ? JOYSTICK_BUTTONS[hid_button - 1] : 0;
    }
    return GAMEPAD_BUTTONS[hid_button - 1];
}

/* Controllers whose buttons do not follow the generic table, mapped by the
 * labels printed on them. Each entry was checked button by button on a board
 * (docs/hardware/usb_gamepad.md#known-controllers); add one the same way, from
 * the report log of prg32_usb_hid.c (PRG32_USB_HID_LOG_REPORTS). */
static const struct {
    uint16_t vendor_id;
    uint16_t product_id;
    const char *name;
    uint32_t buttons[PRG32_HID_MAX_BUTTONS];   /* [0] = HID button 1 */
} KNOWN_DEVICES[] = {
    {
        /* Nintendo-style numbering: 1 Y, 2 B, 3 A, 4 X, 5 L, 6 R, 7 Menu.
         * Its Home button sends no report (checked 2026-12-04). */
        0x1c59, 0x0026, "The A500 Mini Joypad",
        {
            PRG32_BTN_D,      /* 1 Y */
            PRG32_BTN_B,      /* 2 B */
            PRG32_BTN_A,      /* 3 A */
            PRG32_BTN_C,      /* 4 X */
            PRG32_BTN_L,      /* 5 left shoulder */
            PRG32_BTN_R,      /* 6 right shoulder */
            PRG32_BTN_START,  /* 7 Menu */
            0, 0, 0, 0, 0, 0, 0, 0, 0,
        },
    },
};

const char *prg32_hid_gamepad_use_device(prg32_hid_gamepad_layout_t *layout,
                                         uint16_t vendor_id, uint16_t product_id) {
    for (size_t i = 0; i < sizeof(KNOWN_DEVICES) / sizeof(KNOWN_DEVICES[0]); ++i) {
        if (KNOWN_DEVICES[i].vendor_id == vendor_id &&
            KNOWN_DEVICES[i].product_id == product_id) {
            memcpy(layout->button_map, KNOWN_DEVICES[i].buttons, sizeof(layout->button_map));
            return KNOWN_DEVICES[i].name;
        }
    }
    return NULL;
}

int prg32_hid_gamepad_decode(const prg32_hid_gamepad_layout_t *layout,
                             const uint8_t *report, size_t len,
                             prg32_hid_gamepad_state_t *state) {
    if (!layout->valid || report == NULL) {
        return 0;
    }
    if (layout->uses_report_ids) {
        if (len < 1 || report[0] != layout->report_id) {
            return 0;
        }
        report++;
        len--;
    }

    uint32_t mask = 0;
    int32_t value;

    for (int b = 0; b < layout->button_count; ++b) {
        if (read_field(&layout->buttons[b], report, len, &value) && value != 0) {
            mask |= layout->button_map[b];
        }
    }

    int x = 0;
    int y = 0;
    int has_axes = 0;
    uint32_t axis_directions = 0;
    int32_t raw_x;
    int32_t raw_y;
    if (read_field(&layout->x, report, len, &raw_x) &&
        read_field(&layout->y, report, len, &raw_y)) {
        x = scale_axis(&layout->x, raw_x);
        y = scale_axis(&layout->y, raw_y);
        has_axes = 1;
        axis_directions = prg32_input_direction_bits(x, y, state->axis_directions,
                                                     PRG32_HID_DIRECTION_THRESHOLD);
        mask |= axis_directions;
    }

    if (read_field(&layout->hat, report, len, &value)) {
        mask |= hat_bits(&layout->hat, value);
    }

    for (int d = 0; d < 4; ++d) {
        if (read_field(&layout->dpad[d], report, len, &value) && value != 0) {
            mask |= DPAD_BITS[d];
        }
    }

    state->buttons = mask;
    state->x = x;
    state->y = y;
    state->has_axes = has_axes;
    state->axis_directions = axis_directions;
    return 1;
}
