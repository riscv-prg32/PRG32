/* USB HID mice turned into the PRG32 axes and buttons; see prg32_hid_mouse.h
 * and docs/hardware/usb_keyboard_mouse.md. */
#include "prg32_hid_mouse.h"

#include <string.h>

#include "prg32.h"
#include "prg32_input_common.h"

/* Values of one Input item looked at. */
#define MAX_MAPPED_VALUES 64

/* Mouse buttons 1..5: left, right, middle, back, forward. Left accepts and
 * right goes back, as A and B do in the menus. */
static const uint32_t MOUSE_BUTTONS[PRG32_HID_MOUSE_BUTTONS] = {
    PRG32_BTN_A,       /* 1 left */
    PRG32_BTN_B,       /* 2 right */
    PRG32_BTN_SELECT,  /* 3 middle (wheel click) */
    PRG32_BTN_L,       /* 4 back (side button) */
    PRG32_BTN_R,       /* 5 forward (side button) */
};

/* state->mouse_buttons sets bit b for mouse button b + 1. */
_Static_assert(PRG32_MOUSE_LEFT == 1u << 0 && PRG32_MOUSE_RIGHT == 1u << 1 &&
                   PRG32_MOUSE_MIDDLE == 1u << 2 && PRG32_MOUSE_BACK == 1u << 3 &&
                   PRG32_MOUSE_FORWARD == 1u << 4,
               "PRG32_MOUSE_* follow the HID button numbers");

typedef struct {
    prg32_hid_mouse_layout_t *layout;
    uint8_t collection_index;
} mouse_parse_t;

static int is_mouse_collection(uint32_t collection_usage) {
    return collection_usage ==
           ((uint32_t)PRG32_HID_PAGE_GENERIC_DESKTOP << 16 | PRG32_HID_GD_MOUSE);
}

static void mouse_input(void *context, const prg32_hid_input_item_t *item) {
    mouse_parse_t *parse = (mouse_parse_t *)context;
    prg32_hid_mouse_layout_t *layout = parse->layout;
    if (parse->collection_index == 0) {
        if (!is_mouse_collection(item->collection_usage)) {
            return;
        }
        parse->collection_index = item->collection_index;
        layout->report_id = item->report_id;
    }
    if (item->collection_index != parse->collection_index ||
        item->report_id != layout->report_id ||
        (item->flags & PRG32_HID_INPUT_CONSTANT) ||
        !(item->flags & PRG32_HID_INPUT_VARIABLE) ||
        item->report_size == 0 || item->report_size > 32) {
        return;
    }
    uint32_t count = item->report_count > MAX_MAPPED_VALUES ? MAX_MAPPED_VALUES
                                                            : item->report_count;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t usage = prg32_hid_item_usage(item, i);
        uint16_t page = (uint16_t)(usage >> 16);
        uint16_t id = (uint16_t)(usage & 0xFFFFu);
        if (page == PRG32_HID_PAGE_BUTTON && id >= 1 && id <= PRG32_HID_MOUSE_BUTTONS) {
            layout->buttons[id - 1] = prg32_hid_item_field(item, i);
        } else if (page == PRG32_HID_PAGE_GENERIC_DESKTOP &&
                   (item->flags & PRG32_HID_INPUT_RELATIVE)) {
            /* Only movement counts: a tablet's absolute X/Y is not a mouse. */
            if (id == PRG32_HID_GD_X) {
                layout->x = prg32_hid_item_field(item, i);
            } else if (id == PRG32_HID_GD_Y) {
                layout->y = prg32_hid_item_field(item, i);
            } else if (id == PRG32_HID_GD_WHEEL) {
                layout->wheel = prg32_hid_item_field(item, i);
            }
        }
    }
}

int prg32_hid_mouse_parse(const uint8_t *desc, size_t len, prg32_hid_mouse_layout_t *layout) {
    memset(layout, 0, sizeof(*layout));
    mouse_parse_t parse = {layout, 0};
    int uses_report_ids = 0;
    if (!prg32_hid_descriptor_walk(desc, len, mouse_input, &parse, &uses_report_ids) ||
        layout->x.bit_size == 0 || layout->y.bit_size == 0) {
        memset(layout, 0, sizeof(*layout));
        return 0;
    }
    layout->uses_report_ids = uses_report_ids;
    layout->valid = 1;
    return 1;
}

/* Movement of the current and the last window at now_ms: windows that ended
 * since the last report are counted as still. */
static void windows_at(const prg32_hid_mouse_state_t *state, uint32_t now_ms,
                       int32_t *current_x, int32_t *current_y,
                       int32_t *last_x, int32_t *last_y) {
    uint32_t elapsed = now_ms - state->window_ms;   /* wraps with the clock */
    if (!state->started || elapsed >= 2u * PRG32_HID_MOUSE_WINDOW_MS) {
        *current_x = *current_y = *last_x = *last_y = 0;
    } else if (elapsed >= PRG32_HID_MOUSE_WINDOW_MS) {
        *last_x = state->x_counts;
        *last_y = state->y_counts;
        *current_x = *current_y = 0;
    } else {
        *current_x = state->x_counts;
        *current_y = state->y_counts;
        *last_x = state->last_x_counts;
        *last_y = state->last_y_counts;
    }
}

/* Keep counts in range when a fast mouse sends many reports in one window. */
static int32_t add_counts(int32_t counts, int32_t delta) {
    int64_t sum = (int64_t)counts + delta;
    if (sum > 32767) {
        return 32767;
    }
    if (sum < -32767) {
        return -32767;
    }
    return (int32_t)sum;
}

int prg32_hid_mouse_decode(const prg32_hid_mouse_layout_t *layout,
                           const uint8_t *report, size_t len, uint32_t now_ms,
                           prg32_hid_mouse_state_t *state) {
    if (!layout->valid) {
        return 0;
    }
    report = prg32_hid_report_body(layout->uses_report_ids, layout->report_id, report, &len);
    if (report == NULL) {
        return 0;
    }

    /* Move the windows on to now_ms first. */
    if (!state->started) {
        state->started = 1;
        state->window_ms = now_ms;
    } else {
        uint32_t elapsed = now_ms - state->window_ms;
        if (elapsed >= 2u * PRG32_HID_MOUSE_WINDOW_MS) {
            state->last_x_counts = state->last_y_counts = 0;
            state->x_counts = state->y_counts = 0;
            state->window_ms = now_ms;
        } else if (elapsed >= PRG32_HID_MOUSE_WINDOW_MS) {
            state->last_x_counts = state->x_counts;
            state->last_y_counts = state->y_counts;
            state->x_counts = state->y_counts = 0;
            state->window_ms += PRG32_HID_MOUSE_WINDOW_MS;
        }
    }

    int32_t value;
    state->report_dx = state->report_dy = state->report_wheel = 0;
    if (prg32_hid_read_field(&layout->x, report, len, &value)) {
        state->x_counts = add_counts(state->x_counts, value);
        state->report_dx = value;
    }
    if (prg32_hid_read_field(&layout->y, report, len, &value)) {
        state->y_counts = add_counts(state->y_counts, value);
        state->report_dy = value;
    }
    if (prg32_hid_read_field(&layout->wheel, report, len, &value)) {
        state->report_wheel = value;
    }
    uint32_t buttons = 0;
    uint8_t mouse_buttons = 0;
    for (int b = 0; b < PRG32_HID_MOUSE_BUTTONS; ++b) {
        if (prg32_hid_read_field(&layout->buttons[b], report, len, &value) && value != 0) {
            buttons |= MOUSE_BUTTONS[b];
            mouse_buttons |= (uint8_t)(1u << b);   /* PRG32_MOUSE_LEFT .. FORWARD */
        }
    }
    state->buttons = buttons;
    state->mouse_buttons = mouse_buttons;
    return 1;
}

/* Counts in a window to -127..127. */
static int scale_counts(int32_t counts) {
    int32_t magnitude = counts < 0 ? -counts : counts;
    if (magnitude <= PRG32_HID_MOUSE_DEADZONE_COUNTS) {
        return 0;
    }
    int32_t value = magnitude * PRG32_INPUT_AXIS_FULL / PRG32_HID_MOUSE_FULL_COUNTS;
    if (value > PRG32_INPUT_AXIS_FULL) {
        value = PRG32_INPUT_AXIS_FULL;
    }
    return counts < 0 ? -(int)value : (int)value;
}

/* The larger movement of the two windows: a report shows at once, and the
 * axis falls back to 0 one to two windows after the mouse stops. */
static int32_t larger(int32_t a, int32_t b) {
    int32_t abs_a = a < 0 ? -a : a;
    int32_t abs_b = b < 0 ? -b : b;
    return abs_a >= abs_b ? a : b;
}

void prg32_hid_mouse_axes(const prg32_hid_mouse_state_t *state, uint32_t now_ms,
                          int *out_x, int *out_y) {
    int32_t current_x;
    int32_t current_y;
    int32_t last_x;
    int32_t last_y;
    windows_at(state, now_ms, &current_x, &current_y, &last_x, &last_y);
    if (out_x) {
        *out_x = scale_counts(larger(current_x, last_x));
    }
    if (out_y) {
        *out_y = scale_counts(larger(current_y, last_y));
    }
}

uint32_t prg32_hid_mouse_buttons(const prg32_hid_mouse_state_t *state, uint32_t now_ms) {
    int x;
    int y;
    prg32_hid_mouse_axes(state, now_ms, &x, &y);
    /* No hysteresis: the movement of a window is a pulse, not a held tilt. */
    return state->buttons |
           prg32_input_direction_bits(x, y, 0, PRG32_HID_MOUSE_DIRECTION_THRESHOLD);
}

/* HID 1.11, appendix B.2: three buttons and padding, then X and Y as signed
 * bytes, all relative. */
const uint8_t PRG32_HID_BOOT_MOUSE_DESCRIPTOR[] = {
    0x05, 0x01,        /* Usage Page (Generic Desktop) */
    0x09, 0x02,        /* Usage (Mouse) */
    0xA1, 0x01,        /* Collection (Application) */
    0x09, 0x01,        /*   Usage (Pointer) */
    0xA1, 0x00,        /*   Collection (Physical) */
    0x05, 0x09,        /*     Usage Page (Button) */
    0x19, 0x01,        /*     Usage Minimum (1) */
    0x29, 0x03,        /*     Usage Maximum (3) */
    0x15, 0x00,        /*     Logical Minimum (0) */
    0x25, 0x01,        /*     Logical Maximum (1) */
    0x95, 0x03,        /*     Report Count (3) */
    0x75, 0x01,        /*     Report Size (1) */
    0x81, 0x02,        /*     Input (Data, Variable): buttons */
    0x95, 0x01,        /*     Report Count (1) */
    0x75, 0x05,        /*     Report Size (5) */
    0x81, 0x01,        /*     Input (Constant): padding */
    0x05, 0x01,        /*     Usage Page (Generic Desktop) */
    0x09, 0x30,        /*     Usage (X) */
    0x09, 0x31,        /*     Usage (Y) */
    0x15, 0x81,        /*     Logical Minimum (-127) */
    0x25, 0x7F,        /*     Logical Maximum (127) */
    0x75, 0x08,        /*     Report Size (8) */
    0x95, 0x02,        /*     Report Count (2) */
    0x81, 0x06,        /*     Input (Data, Variable, Relative): X, Y */
    0xC0,              /*   End Collection */
    0xC0,              /* End Collection */
};
const size_t PRG32_HID_BOOT_MOUSE_DESCRIPTOR_SIZE = sizeof(PRG32_HID_BOOT_MOUSE_DESCRIPTOR);
