/* HID report descriptors, read without I/O; see prg32_hid_descriptor.h.
 *
 * Moved from prg32_hid_gamepad.c (Phase E, keyboards and mice) so that the
 * game controller, keyboard, and mouse decoders share one parser.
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
#include "prg32_hid_descriptor.h"

#include <string.h>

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

#define COLLECTION_APPLICATION 0x01

/* Bounds that keep parsing finite on any input. */
#define MAX_PUSH_DEPTH 4       /* Push/Pop nesting */
#define MAX_COLLECTION_DEPTH 32
#define MAX_REPORT_BITS 8192   /* 1024-byte report, the high-speed maximum */

typedef struct {
    uint16_t usage_page;
    int32_t logical_min;
    int32_t logical_max;
    uint32_t report_size;
    uint32_t report_count;
    uint8_t report_id;
} global_state_t;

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

/* Some descriptors give a logical maximum such as 255 in one byte (0xFF),
 * which reads as -1 when signed. With a non-negative minimum, read the
 * maximum as unsigned. */
static int32_t fix_logical_max(int32_t min, int32_t max, uint32_t max_unsigned) {
    if (min >= 0 && max < min) {
        return (int32_t)max_unsigned;
    }
    return max;
}

uint32_t prg32_hid_item_usage(const prg32_hid_input_item_t *item, uint32_t index) {
    if (item->usage_count > 0) {
        if (index >= (uint32_t)item->usage_count) {
            index = (uint32_t)item->usage_count - 1;
        }
        return item->usages[index];
    }
    if (item->has_usage_min) {
        uint32_t usage = item->usage_min + index;
        if (item->has_usage_max && usage > item->usage_max) {
            usage = item->usage_max;
        }
        return usage;
    }
    return 0;
}

prg32_hid_field_t prg32_hid_item_field(const prg32_hid_input_item_t *item, uint32_t index) {
    prg32_hid_field_t field;
    field.bit_offset = (uint16_t)(item->bit_offset + index * item->report_size);
    field.bit_size = (uint8_t)item->report_size;
    field.logical_min = item->logical_min;
    field.logical_max = item->logical_max;
    return field;
}

/* Clear the usages: they apply to one Main item only. */
static void clear_local(prg32_hid_input_item_t *item) {
    item->usage_count = 0;
    item->usage_min = 0;
    item->usage_max = 0;
    item->has_usage_min = 0;
    item->has_usage_max = 0;
}

int prg32_hid_descriptor_walk(const uint8_t *desc, size_t len,
                              prg32_hid_input_fn on_input, void *context,
                              int *uses_report_ids) {
    if (uses_report_ids) {
        *uses_report_ids = 0;
    }
    if (desc == NULL) {
        return 0;
    }

    global_state_t global;
    global_state_t pushed[MAX_PUSH_DEPTH];
    int push_depth = 0;
    memset(&global, 0, sizeof(global));

    /* The item being built: its usages (Local items) come before it. */
    prg32_hid_input_item_t item;
    memset(&item, 0, sizeof(item));

    /* Input bit position of each report ID, counted over the whole
     * descriptor: several collections can share one report. */
    uint16_t input_bits[256];
    memset(input_bits, 0, sizeof(input_bits));

    int depth = 0;                    /* collection nesting */
    uint32_t collection_usage = 0;    /* current top-level application */
    uint8_t collection_index = 0;
    uint8_t collections_seen = 0;
    int ids = 0;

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
                    ids = 1;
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
                    if (item.usage_count < PRG32_HID_MAX_ITEM_USAGES) {
                        item.usages[item.usage_count++] =
                            full_usage(value, size, global.usage_page);
                    }
                    break;
                case LOCAL_USAGE_MIN:
                    item.usage_min = full_usage(value, size, global.usage_page);
                    item.has_usage_min = 1;
                    break;
                case LOCAL_USAGE_MAX:
                    item.usage_max = full_usage(value, size, global.usage_page);
                    item.has_usage_max = 1;
                    break;
                default:
                    break;
            }
        } else if (type == ITEM_TYPE_MAIN) {
            if (tag == MAIN_COLLECTION) {
                if (depth == 0 && value == COLLECTION_APPLICATION) {
                    /* A top-level application collection: what the device
                     * is (HID 1.11, 6.2.2.6). */
                    collection_usage = prg32_hid_item_usage(&item, 0);
                    if (collections_seen < 255) {
                        collections_seen++;
                    }
                    collection_index = collections_seen;
                }
                if (++depth > MAX_COLLECTION_DEPTH) {
                    return 0;
                }
            } else if (tag == MAIN_END_COLLECTION) {
                if (depth == 0) {
                    return 0;
                }
                if (--depth == 0) {
                    collection_usage = 0;
                    collection_index = 0;
                }
            } else if (tag == MAIN_INPUT) {
                uint64_t bits = (uint64_t)global.report_size * global.report_count;
                uint32_t start = input_bits[global.report_id];
                if (start + bits > MAX_REPORT_BITS) {
                    return 0;   /* larger than any USB report */
                }
                if (on_input != NULL) {
                    item.collection_usage = collection_usage;
                    item.collection_index = collection_index;
                    item.report_id = global.report_id;
                    item.bit_offset = start;
                    item.report_size = global.report_size;
                    item.report_count = global.report_count;
                    item.logical_min = global.logical_min;
                    item.logical_max = global.logical_max;
                    item.flags = value;
                    on_input(context, &item);
                }
                input_bits[global.report_id] = (uint16_t)(start + (uint32_t)bits);
            }
            /* Output and Feature items have their own reports: nothing to do. */
            clear_local(&item);
        }
    }
    if (uses_report_ids) {
        *uses_report_ids = ids;
    }
    return 1;
}

int prg32_hid_read_field(const prg32_hid_field_t *field, const uint8_t *data, size_t len,
                         int32_t *out) {
    if (field->bit_size == 0 || field->bit_size > 32) {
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

const uint8_t *prg32_hid_report_body(int uses_report_ids, uint8_t report_id,
                                     const uint8_t *report, size_t *len) {
    if (report == NULL) {
        return NULL;
    }
    if (!uses_report_ids) {
        return report;
    }
    if (*len < 1 || report[0] != report_id) {
        return NULL;
    }
    *len -= 1;
    return report + 1;
}
