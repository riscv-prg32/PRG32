/*
 * Mouse check cartridge (Phase E): what prg32_read_mouse() and the stick
 * axes give a cartridge while a person uses a USB mouse.
 *
 * Every frame it calls prg32_read_mouse(), prg32_input_read() and both
 * axes, and keeps in save slot 0:
 *
 * - the movement and wheel counts added up since the cartridge started;
 * - the mouse buttons and the input register now;
 * - when the last real movement was read (2 counts or more on an axis in
 *   one read: a single count is sensor jitter) and when the stick axes
 *   last came back to 0, so the host can see how soon the axes rest once
 *   the mouse stops;
 * - the longest frame, which bounds how exact those times are;
 * - events, in a ring of MAX_EVENTS: a change of the mouse buttons, a read
 *   with wheel counts, a change of the axes' direction (each axis
 *   negative, 0 or positive), and a change of the input register, each
 *   with its time.
 *
 * Moving the mouse changes the totals every frame, so the save is written
 * at most every SAVE_EVERY_MS while something changed: saves go to flash.
 * The host (prg32/esp32p4/input_mouse.py, `prg32 esp32p4 input-mouse`)
 * prompts the person, reads the save over HTTP and checks each step. See
 * docs/hardware/usb_keyboard_mouse.md#checking-the-mouse.
 */
#include "prg32.h"

#define MOUSE_MAGIC 0x31534d49u /* 'IMS1' */
#define MOUSE_VERSION 1u
#define MAX_EVENTS 64
#define SAVE_EVERY_MS 250u
#define MOVE_MIN 2

enum { EVENT_BUTTONS = 1, EVENT_WHEEL = 2, EVENT_AXES = 3, EVENT_INPUT = 4 };

/* One event, 16 bytes. */
typedef struct {
    uint8_t kind;
    uint8_t mouse_buttons; /* PRG32_MOUSE_* down after the event */
    int8_t wheel;          /* EVENT_WHEEL: the counts of that read */
    uint8_t reserved;
    uint16_t input;        /* prg32_input_read() in that frame */
    int16_t axis_x;
    int16_t axis_y;
    uint16_t reserved2;
    uint32_t ms;           /* prg32_ticks_ms() */
} mouse_event_t;

/* The save, little-endian; prg32/esp32p4/input_mouse.py reads it field by
 * field. Event n of events_seen is at event[n % MAX_EVENTS]. */
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t events_seen;
    uint32_t frames;
    uint32_t present;      /* prg32_read_mouse() in the last frame */
    uint32_t mouse_buttons;
    uint32_t input;
    int32_t total_dx;
    int32_t total_dy;
    int32_t total_wheel;
    int32_t axis_x;
    int32_t axis_y;
    uint32_t last_move_ms; /* last read with MOVE_MIN counts or more */
    uint32_t rest_ms;      /* when both axes last came back to 0 */
    uint32_t now_ms;       /* the frame that wrote the save */
    uint32_t max_frame_ms; /* longest time between two frames */
    mouse_event_t event[MAX_EVENTS];
} mouse_record_t;

static mouse_record_t rec;
static uint32_t s_saved_ms;
static uint32_t s_last_frame_ms;
static int s_changed;

static int sign(int32_t v) {
    return v > 0 ? 1 : (v < 0 ? -1 : 0);
}

static int magnitude(int32_t v) {
    return v < 0 ? -v : v;
}

static void add_event(uint8_t kind, int8_t wheel, uint32_t now) {
    mouse_event_t *e = &rec.event[rec.events_seen % MAX_EVENTS];
    e->kind = kind;
    e->mouse_buttons = (uint8_t)rec.mouse_buttons;
    e->wheel = wheel;
    e->reserved = 0;
    e->input = (uint16_t)rec.input;
    e->axis_x = (int16_t)rec.axis_x;
    e->axis_y = (int16_t)rec.axis_y;
    e->reserved2 = 0;
    e->ms = now;
    rec.events_seen++;
    s_changed = 1;
}

void input_mouse_init(void) {
    rec.magic = MOUSE_MAGIC;
    rec.version = MOUSE_VERSION;
    prg32_mouse_t mouse;
    /* Take whatever moved before the start, so it is not counted. */
    rec.present = (uint32_t)prg32_read_mouse(&mouse);
    rec.mouse_buttons = mouse.buttons;
    rec.input = prg32_input_read();
    rec.axis_x = prg32_input_axis_x();
    rec.axis_y = prg32_input_axis_y();
    rec.now_ms = prg32_ticks_ms();
    s_last_frame_ms = rec.now_ms;
    s_saved_ms = rec.now_ms;
    prg32_save_write(0, 1, &rec, sizeof(rec));
}

void input_mouse_update(void) {
    uint32_t now = prg32_ticks_ms();
    uint32_t frame = now - s_last_frame_ms;
    s_last_frame_ms = now;
    if (frame > rec.max_frame_ms) {
        rec.max_frame_ms = frame;
    }
    rec.frames++;

    prg32_mouse_t mouse;
    uint32_t present = (uint32_t)prg32_read_mouse(&mouse);
    uint32_t input = prg32_input_read();
    int32_t axis_x = prg32_input_axis_x();
    int32_t axis_y = prg32_input_axis_y();

    if (present != rec.present) {
        rec.present = present;
        s_changed = 1;
    }
    if (mouse.dx != 0 || mouse.dy != 0) {
        rec.total_dx += mouse.dx;
        rec.total_dy += mouse.dy;
        s_changed = 1;
        if (magnitude(mouse.dx) >= MOVE_MIN || magnitude(mouse.dy) >= MOVE_MIN) {
            rec.last_move_ms = now;
        }
    }
    int axes_moved = sign(axis_x) != sign(rec.axis_x) || sign(axis_y) != sign(rec.axis_y);
    int was_moving = rec.axis_x != 0 || rec.axis_y != 0;
    int input_changed = input != rec.input;
    rec.input = input;
    rec.axis_x = axis_x;
    rec.axis_y = axis_y;
    if (input_changed) {
        add_event(EVENT_INPUT, 0, now);
    }
    if (mouse.buttons != rec.mouse_buttons) {
        rec.mouse_buttons = mouse.buttons;
        add_event(EVENT_BUTTONS, 0, now);
    }
    if (mouse.wheel != 0) {
        rec.total_wheel += mouse.wheel;
        add_event(EVENT_WHEEL, mouse.wheel, now);
    }
    if (axes_moved) {
        if (was_moving && axis_x == 0 && axis_y == 0) {
            rec.rest_ms = now;
        }
        add_event(EVENT_AXES, 0, now);
    }

    if (s_changed && now - s_saved_ms >= SAVE_EVERY_MS) {
        s_changed = 0;
        s_saved_ms = now;
        rec.now_ms = now;
        prg32_save_write(0, 1, &rec, sizeof(rec));
    }
}

/* Decimal text for a number, with its sign. */
static void put_number(char *out, int32_t value) {
    char digits[11];
    int n = 0;
    uint32_t v = value < 0 ? (uint32_t)(-value) : (uint32_t)value;
    if (value < 0) {
        *out++ = '-';
    }
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v > 0);
    while (n > 0) {
        *out++ = digits[--n];
    }
    *out = '\0';
}

static void row(int y, const char *label, int32_t value) {
    char number[13];
    put_number(number, value);
    prg32_gfx_text8(8, y, label, PRG32_COLOR_CYAN, PRG32_COLOR_BLACK);
    prg32_gfx_text8(96, y, number, PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
}

void input_mouse_draw(void) {
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "PRG32 MOUSE CHECK", PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 24, rec.present ? "MOUSE CONNECTED" : "NO MOUSE",
                    rec.present ? PRG32_COLOR_GREEN : PRG32_COLOR_RED, PRG32_COLOR_BLACK);
    row(40, "X", rec.total_dx);
    row(52, "Y", rec.total_dy);
    row(64, "WHEEL", rec.total_wheel);
    row(76, "BUTTONS", (int32_t)rec.mouse_buttons);
    row(88, "AXIS X", rec.axis_x);
    row(100, "AXIS Y", rec.axis_y);
    row(112, "EVENTS", (int32_t)rec.events_seen);
}
