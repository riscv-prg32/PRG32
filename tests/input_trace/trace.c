/*
 * Input trace cartridge (Phase E): what a cartridge reads, and the game state
 * it computes from it, in a form every target can be compared on.
 *
 * Every frame it reads the button register, both axes, and the typed keys.
 * Each change of (buttons, axis_x, axis_y) and each typed key is one event.
 * A tiny game runs on the events only, never on the frame count, so the same
 * events give the same game state on any target, however fast its frames:
 *
 * - a direction that goes down moves the cursor one cell on a 16 x 8 grid;
 *   a move off the grid is counted as blocked instead;
 * - A going down scores 1, B going down scores 2;
 * - typed printable characters build a line of text (up to 63), Backspace
 *   removes the last one, Enter scores the line's length and clears it;
 * - every event goes into a 32-bit FNV-1a hash, byte by byte.
 *
 * The whole record is kept in save slot 0, written when an event is added.
 * The firmware refuses a changed write of a slot within a second of its last
 * one (PRG32_SAVE_ERR_BUSY, Phase F increment 12), so a refused write is
 * tried again on later frames until the save holds every event.
 * The host (prg32/input_trace.py, `prg32 <target> input-trace`) presses keys
 * and types text over the device protocol, reads the save back, and compares
 * the trace with tests/input_trace/default.expected.txt. See
 * docs/software/input_trace.md.
 */
#include "prg32.h"

#define TRACE_MAGIC 0x31525449u /* 'ITR1' */
#define TRACE_VERSION 1u
#define MAX_EVENTS 128
#define TEXT_MAX 63
#define GRID_W 16
#define GRID_H 8
#define START_X 8
#define START_Y 4

enum { EVENT_INPUT = 1, EVENT_KEY = 2 };

/* One event, 8 bytes. kind EVENT_INPUT uses buttons and the axes; kind
 * EVENT_KEY uses key. The unused fields are 0. */
typedef struct {
    uint8_t kind;
    uint8_t key;
    uint16_t buttons;
    int16_t axis_x;
    int16_t axis_y;
} trace_event_t;

/* The save, little-endian; prg32/input_trace.py reads it field by field. */
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t events;      /* events seen; the first MAX_EVENTS are kept */
    uint32_t hash;        /* FNV-1a over every event seen */
    int32_t cursor_x;
    int32_t cursor_y;
    uint32_t score;
    uint32_t moves;
    uint32_t blocked;
    uint32_t submits;
    uint32_t text_length;
    char text[TEXT_MAX + 1];
    trace_event_t event[MAX_EVENTS];
} trace_record_t;

static trace_record_t rec;
static uint32_t s_saved_events;   /* events in the last accepted save */
static uint32_t s_buttons;   /* last register read */
static int32_t s_axis_x;
static int32_t s_axis_y;

static uint32_t fnv1a_byte(uint32_t hash, uint8_t byte) {
    return (hash ^ byte) * 16777619u;
}

static uint32_t hash_event(uint32_t hash, const trace_event_t *e) {
    hash = fnv1a_byte(hash, e->kind);
    hash = fnv1a_byte(hash, e->key);
    hash = fnv1a_byte(hash, (uint8_t)(e->buttons & 0xff));
    hash = fnv1a_byte(hash, (uint8_t)(e->buttons >> 8));
    hash = fnv1a_byte(hash, (uint8_t)((uint16_t)e->axis_x & 0xff));
    hash = fnv1a_byte(hash, (uint8_t)((uint16_t)e->axis_x >> 8));
    hash = fnv1a_byte(hash, (uint8_t)((uint16_t)e->axis_y & 0xff));
    hash = fnv1a_byte(hash, (uint8_t)((uint16_t)e->axis_y >> 8));
    return hash;
}

/* One cursor step; a step off the grid is blocked. */
static void step(int dx, int dy) {
    int x = rec.cursor_x + dx;
    int y = rec.cursor_y + dy;
    if (x < 0 || x >= GRID_W || y < 0 || y >= GRID_H) {
        rec.blocked++;
        return;
    }
    rec.cursor_x = x;
    rec.cursor_y = y;
    rec.moves++;
}

/* The game: buttons that went down since the previous input event. */
static void play_input(uint32_t buttons, uint32_t previous) {
    uint32_t pressed = buttons & ~previous;
    if (pressed & PRG32_BTN_LEFT) {
        step(-1, 0);
    }
    if (pressed & PRG32_BTN_RIGHT) {
        step(1, 0);
    }
    if (pressed & PRG32_BTN_UP) {
        step(0, -1);
    }
    if (pressed & PRG32_BTN_DOWN) {
        step(0, 1);
    }
    if (pressed & PRG32_BTN_A) {
        rec.score += 1;
    }
    if (pressed & PRG32_BTN_B) {
        rec.score += 2;
    }
}

/* The game: one typed key. */
static void play_key(uint16_t key) {
    if (key == PRG32_KEY_BACKSPACE) {
        if (rec.text_length > 0) {
            rec.text_length--;
            rec.text[rec.text_length] = '\0';
        }
    } else if (key == PRG32_KEY_ENTER) {
        rec.score += rec.text_length;
        rec.submits++;
        rec.text_length = 0;
        rec.text[0] = '\0';
    } else if (key >= 32 && key <= 126 && rec.text_length < TEXT_MAX) {
        rec.text[rec.text_length] = (char)key;
        rec.text_length++;
        rec.text[rec.text_length] = '\0';
    }
}

static void add_event(const trace_event_t *e) {
    /* Field by field: a cartridge links no C library, so no memcpy. */
    if (rec.events < MAX_EVENTS) {
        trace_event_t *slot = &rec.event[rec.events];
        slot->kind = e->kind;
        slot->key = e->key;
        slot->buttons = e->buttons;
        slot->axis_x = e->axis_x;
        slot->axis_y = e->axis_y;
    }
    rec.events++;
    rec.hash = hash_event(rec.hash, e);
}

void input_trace_init(void) {
    rec.magic = TRACE_MAGIC;
    rec.version = TRACE_VERSION;
    rec.hash = 2166136261u; /* FNV-1a offset basis */
    rec.cursor_x = START_X;
    rec.cursor_y = START_Y;
    /* Read once, so whatever is held at start is not an event. */
    s_buttons = prg32_input_read();
    s_axis_x = prg32_input_axis_x();
    s_axis_y = prg32_input_axis_y();
    while (prg32_read_key() != PRG32_KEY_NONE) {
    }
    /* A refused first write (none saved: no event count matches) is tried
     * again by input_trace_update. */
    s_saved_events = prg32_save_write(0, 1, &rec, sizeof(rec)) == 0 ? 0u : 0xffffffffu;
}

void input_trace_update(void) {
    uint32_t buttons = prg32_input_read();
    int32_t axis_x = prg32_input_axis_x();
    int32_t axis_y = prg32_input_axis_y();
    if (buttons != s_buttons || axis_x != s_axis_x || axis_y != s_axis_y) {
        trace_event_t e;
        e.kind = EVENT_INPUT;
        e.key = 0;
        e.buttons = (uint16_t)buttons;
        e.axis_x = (int16_t)axis_x;
        e.axis_y = (int16_t)axis_y;
        add_event(&e);
        play_input(buttons, s_buttons);
        s_buttons = buttons;
        s_axis_x = axis_x;
        s_axis_y = axis_y;
    }

    uint16_t key;
    while ((key = prg32_read_key()) != PRG32_KEY_NONE) {
        trace_event_t e;
        e.kind = EVENT_KEY;
        e.key = (uint8_t)key;
        e.buttons = 0;
        e.axis_x = 0;
        e.axis_y = 0;
        add_event(&e);
        play_key(key);
    }

    /* Counted as saved only once the firmware accepted the write: a write
     * refused as busy (another event within a second) is tried again on the
     * next frames, so the last events reach the save. */
    if (rec.events != s_saved_events && prg32_save_write(0, 1, &rec, sizeof(rec)) == 0) {
        s_saved_events = rec.events;
    }
}

/* Decimal text for a small unsigned number. */
static void put_number(char *out, uint32_t value) {
    char digits[11];
    int n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value > 0);
    while (n > 0) {
        *out++ = digits[--n];
    }
    *out = '\0';
}

void input_trace_draw(void) {
    char number[12];
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "PRG32 INPUT TRACE", PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);

    /* The grid and the cursor. */
    const int cell = 12;
    const int left = 8;
    const int top = 24;
    prg32_gfx_rect(left - 1, top - 1, GRID_W * cell + 2, GRID_H * cell + 2, PRG32_COLOR_BLUE);
    prg32_gfx_rect(left, top, GRID_W * cell, GRID_H * cell, PRG32_COLOR_BLACK);
    prg32_gfx_rect(left + rec.cursor_x * cell + 2, top + rec.cursor_y * cell + 2,
                   cell - 4, cell - 4, PRG32_COLOR_YELLOW);

    int y = top + GRID_H * cell + 8;
    prg32_gfx_text8(8, y, "SCORE", PRG32_COLOR_CYAN, PRG32_COLOR_BLACK);
    put_number(number, rec.score);
    prg32_gfx_text8(56, y, number, PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
    prg32_gfx_text8(112, y, "EVENTS", PRG32_COLOR_CYAN, PRG32_COLOR_BLACK);
    put_number(number, rec.events);
    prg32_gfx_text8(168, y, number, PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, y + 12, ">", PRG32_COLOR_GREEN, PRG32_COLOR_BLACK);
    /* The end of the line, so it fits a 240-pixel-wide screen. */
    uint32_t shown = rec.text_length > 26 ? rec.text_length - 26 : 0;
    prg32_gfx_text8(20, y + 12, rec.text + shown, PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
}
