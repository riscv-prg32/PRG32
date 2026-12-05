/* Input rules shared by every input source; see prg32_input_common.h.
 *
 * Moved unchanged from prg32_controller.c (remote key hold),
 * prg32_joystick_analog.c (axis scaling, direction hysteresis), and
 * prg32_input.c (digital axis). The golden controller traces in tests/golden/
 * were recorded before the move. */
#include "prg32_input_common.h"

/* The hold slots are indexed by button bit. A new controller key raises
 * PRG32_REMOTE_KEY_COUNT and PRG32_INPUT_BUTTONS_MASK together
 * (docs/agents/device_protocol_consistency.md#adding-a-controller-key). */
_Static_assert(PRG32_INPUT_BUTTONS_MASK == (1u << PRG32_INPUT_HOLD_KEYS) - 1u,
               "one hold slot per button bit, buttons on bits 0..count-1");

void prg32_input_hold_press(prg32_input_hold_t *hold, uint32_t mask,
                            uint32_t now_ms, uint32_t hold_ms) {
    uint32_t release_ms = now_ms + hold_ms;
    for (int i = 0; i < PRG32_INPUT_HOLD_KEYS; ++i) {
        if (mask & (1u << i)) {
            hold->release_ms[i] = release_ms;
            hold->reads[i] = 0;
        }
    }
    hold->active |= mask;
}

void prg32_input_hold_release(prg32_input_hold_t *hold, uint32_t mask) {
    hold->active &= ~mask;
}

uint32_t prg32_input_hold_read(prg32_input_hold_t *hold, uint32_t now_ms) {
    for (int i = 0; i < PRG32_INPUT_HOLD_KEYS; ++i) {
        uint32_t bit = 1u << i;
        if ((hold->active & bit) == 0) {
            continue;
        }
        if (hold->reads[i] >= PRG32_INPUT_HOLD_MIN_READS &&
            (int32_t)(now_ms - hold->release_ms[i]) >= 0) {
            hold->active &= ~bit;
        } else if (hold->reads[i] < PRG32_INPUT_HOLD_MIN_READS) {
            hold->reads[i]++;
        }
    }
    return hold->active;
}

int prg32_input_scale_axis(int raw, int min, int center, int max, int deadzone) {
    int offset = raw - center;
    int span = offset < 0 ? center - min : max - center;
    int value = offset * PRG32_INPUT_AXIS_FULL / span;
    int magnitude = value < 0 ? -value : value;
    if (magnitude > PRG32_INPUT_AXIS_FULL) {
        magnitude = PRG32_INPUT_AXIS_FULL; /* past the calibrated edge */
    }
    if (magnitude <= deadzone) {
        return 0;
    }
    magnitude = (magnitude - deadzone) * PRG32_INPUT_AXIS_FULL /
                (PRG32_INPUT_AXIS_FULL - deadzone);
    if (magnitude > PRG32_INPUT_AXIS_FULL) {
        magnitude = PRG32_INPUT_AXIS_FULL;
    }
    return value < 0 ? -magnitude : magnitude;
}

/* Turn one direction on or off from its tilt (0..127 toward that side). */
static uint32_t direction_bit(uint32_t bit, int tilt, uint32_t held, int threshold) {
    int limit = (held & bit) ? threshold * 3 / 5 : threshold;
    return tilt >= limit ? bit : 0;
}

uint32_t prg32_input_direction_bits(int x, int y, uint32_t held, int threshold) {
    uint32_t mask = 0;
    mask |= direction_bit(PRG32_BTN_LEFT, -x, held, threshold);
    mask |= direction_bit(PRG32_BTN_RIGHT, x, held, threshold);
    mask |= direction_bit(PRG32_BTN_UP, -y, held, threshold);
    mask |= direction_bit(PRG32_BTN_DOWN, y, held, threshold);
    return mask;
}

int32_t prg32_input_digital_axis(uint32_t buttons, uint32_t negative, uint32_t positive) {
    if ((buttons & negative) && !(buttons & positive)) {
        return -PRG32_INPUT_AXIS_FULL;
    }
    if ((buttons & positive) && !(buttons & negative)) {
        return PRG32_INPUT_AXIS_FULL;
    }
    return 0;
}

int prg32_input_key_push(prg32_input_key_queue_t *queue, uint16_t key) {
    if (key == 0) {
        return 1;
    }
    if (queue->count >= PRG32_INPUT_KEY_QUEUE) {
        queue->dropped++;
        return 0;
    }
    queue->keys[(queue->head + queue->count) % PRG32_INPUT_KEY_QUEUE] = key;
    queue->count++;
    return 1;
}

uint16_t prg32_input_key_pop(prg32_input_key_queue_t *queue) {
    if (queue->count == 0) {
        return 0;
    }
    uint16_t key = queue->keys[queue->head];
    queue->head = (uint8_t)((queue->head + 1) % PRG32_INPUT_KEY_QUEUE);
    queue->count--;
    return key;
}

void prg32_input_key_clear(prg32_input_key_queue_t *queue) {
    queue->head = 0;
    queue->count = 0;
}

static int32_t mouse_sum(int32_t total, int32_t delta) {
    int64_t sum = (int64_t)total + delta;
    if (sum > PRG32_INPUT_MOUSE_LIMIT) {
        return PRG32_INPUT_MOUSE_LIMIT;
    }
    if (sum < -PRG32_INPUT_MOUSE_LIMIT) {
        return -PRG32_INPUT_MOUSE_LIMIT;
    }
    return (int32_t)sum;
}

void prg32_input_mouse_add(prg32_input_mouse_motion_t *motion,
                           int32_t dx, int32_t dy, int32_t wheel) {
    motion->dx = mouse_sum(motion->dx, dx);
    motion->dy = mouse_sum(motion->dy, dy);
    motion->wheel = mouse_sum(motion->wheel, wheel);
}

/* Up to limit counts of *total, leaving the rest in it. */
static int32_t mouse_part(int32_t *total, int32_t limit) {
    int32_t part = *total;
    if (part > limit) {
        part = limit;
    } else if (part < -limit) {
        part = -limit;
    }
    *total -= part;
    return part;
}

void prg32_input_mouse_take(prg32_input_mouse_motion_t *motion,
                            int16_t *dx, int16_t *dy, int8_t *wheel) {
    *dx = (int16_t)mouse_part(&motion->dx, 32767);
    *dy = (int16_t)mouse_part(&motion->dy, 32767);
    *wheel = (int8_t)mouse_part(&motion->wheel, 127);
}
