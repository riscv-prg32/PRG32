/* USB HID game controllers turned into the PRG32 button mask and axes; see
 * prg32_hid_gamepad.h and docs/hardware/usb_gamepad.md.
 *
 * prg32_hid_descriptor.c walks the report descriptor and calls
 * controller_input() below for every Input item. This file keeps the items of
 * the first top-level Joystick or Gamepad application collection: the X and Y
 * axes, the hat switch, the D-pad usages, and buttons 1..16. */
#include "prg32_hid_gamepad.h"

#include <string.h>

#include "prg32.h"
#include "prg32_input_common.h"

/* Values of one Input item looked at; a bound that keeps parsing finite. */
#define MAX_MAPPED_VALUES 64

/* Parser state while the descriptor is walked. */
typedef struct {
    prg32_hid_gamepad_layout_t *layout;
    uint8_t collection_index;   /* the controller's collection; 0 until found */
} gamepad_parse_t;

/* When a usage appears twice, the last one wins: some cheap pads (USB SNES
 * copies) list X four times and send the real X in the fourth byte, leaving
 * the others at the centre. */
static void set_field(prg32_hid_field_t *field, const prg32_hid_input_item_t *item,
                      uint32_t index) {
    *field = prg32_hid_item_field(item, index);
}

/* Record the values of one Input item that the PRG32 mask uses. */
static void map_input(prg32_hid_gamepad_layout_t *layout, const prg32_hid_input_item_t *item) {
    if (item->report_size == 0 || item->report_size > 32) {
        return;
    }
    uint32_t count = item->report_count;
    if (count > MAX_MAPPED_VALUES) {
        count = MAX_MAPPED_VALUES;
    }
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t usage = prg32_hid_item_usage(item, i);
        uint16_t page = (uint16_t)(usage >> 16);
        uint16_t id = (uint16_t)(usage & 0xFFFFu);
        if (page == PRG32_HID_PAGE_BUTTON && id >= 1 && id <= PRG32_HID_MAX_BUTTONS) {
            set_field(&layout->buttons[id - 1], item, i);
            if (id > layout->button_count) {
                layout->button_count = (uint8_t)id;
            }
        } else if (page == PRG32_HID_PAGE_GENERIC_DESKTOP) {
            switch (id) {
                case PRG32_HID_GD_X: set_field(&layout->x, item, i); break;
                case PRG32_HID_GD_Y: set_field(&layout->y, item, i); break;
                case PRG32_HID_GD_HAT_SWITCH: set_field(&layout->hat, item, i); break;
                case PRG32_HID_GD_DPAD_UP: set_field(&layout->dpad[0], item, i); break;
                case PRG32_HID_GD_DPAD_DOWN: set_field(&layout->dpad[1], item, i); break;
                case PRG32_HID_GD_DPAD_RIGHT: set_field(&layout->dpad[2], item, i); break;
                case PRG32_HID_GD_DPAD_LEFT: set_field(&layout->dpad[3], item, i); break;
                default: break;
            }
        }
    }
}

static int is_controller_collection(uint32_t collection_usage) {
    return collection_usage ==
               ((uint32_t)PRG32_HID_PAGE_GENERIC_DESKTOP << 16 | PRG32_HID_GD_JOYSTICK) ||
           collection_usage ==
               ((uint32_t)PRG32_HID_PAGE_GENERIC_DESKTOP << 16 | PRG32_HID_GD_GAMEPAD);
}

/* Called by the descriptor walker for every Input item. */
static void controller_input(void *context, const prg32_hid_input_item_t *item) {
    gamepad_parse_t *parse = (gamepad_parse_t *)context;
    prg32_hid_gamepad_layout_t *layout = parse->layout;
    if (parse->collection_index == 0) {
        if (!is_controller_collection(item->collection_usage)) {
            return;
        }
        /* The first Input of the controller gives its report ID. */
        parse->collection_index = item->collection_index;
        layout->usage = (uint16_t)(item->collection_usage & 0xFFFFu);
        layout->report_id = item->report_id;
    }
    if (item->collection_index != parse->collection_index ||
        item->report_id != layout->report_id) {
        return;
    }
    /* Constant values are padding; arrays (key lists) are not used by game
     * controllers for buttons or axes. */
    if (!(item->flags & PRG32_HID_INPUT_CONSTANT) && (item->flags & PRG32_HID_INPUT_VARIABLE)) {
        map_input(layout, item);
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
    gamepad_parse_t parse = {layout, 0};
    int uses_report_ids = 0;
    if (!prg32_hid_descriptor_walk(desc, len, controller_input, &parse, &uses_report_ids) ||
        layout->usage == 0 || !layout_has_inputs(layout)) {
        memset(layout, 0, sizeof(*layout));
        return 0;
    }
    layout->uses_report_ids = uses_report_ids;
    for (int b = 0; b < PRG32_HID_MAX_BUTTONS; ++b) {
        layout->button_map[b] = prg32_hid_gamepad_button_bit(b + 1, layout->button_count);
    }
    layout->valid = 1;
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
    report = prg32_hid_report_body(layout->uses_report_ids, layout->report_id, report, &len);
    if (report == NULL) {
        return 0;
    }

    uint32_t mask = 0;
    int32_t value;

    for (int b = 0; b < layout->button_count; ++b) {
        if (prg32_hid_read_field(&layout->buttons[b], report, len, &value) && value != 0) {
            mask |= layout->button_map[b];
        }
    }

    int x = 0;
    int y = 0;
    int has_axes = 0;
    uint32_t axis_directions = 0;
    int32_t raw_x;
    int32_t raw_y;
    if (prg32_hid_read_field(&layout->x, report, len, &raw_x) &&
        prg32_hid_read_field(&layout->y, report, len, &raw_y)) {
        x = scale_axis(&layout->x, raw_x);
        y = scale_axis(&layout->y, raw_y);
        has_axes = 1;
        axis_directions = prg32_input_direction_bits(x, y, state->axis_directions,
                                                     PRG32_HID_DIRECTION_THRESHOLD);
        mask |= axis_directions;
    }

    if (prg32_hid_read_field(&layout->hat, report, len, &value)) {
        mask |= hat_bits(&layout->hat, value);
    }

    for (int d = 0; d < 4; ++d) {
        if (prg32_hid_read_field(&layout->dpad[d], report, len, &value) && value != 0) {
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
