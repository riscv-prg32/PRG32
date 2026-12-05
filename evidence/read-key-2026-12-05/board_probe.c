#include "prg32.h"

/* prg32_read_key and prg32_read_mouse (ABI 1.16) on a board, by hand: the
 * screen shows the characters typed and a cursor moved by the mouse, and the
 * probe records what the calls returned in save slot 0 (written once a
 * second when it changed), read back by board_probe.py --finish. */

#define MAX_KEYS 96

typedef struct {
    uint32_t magic;            /* 'RKB1' */
    uint32_t key_count;        /* characters read */
    uint32_t mouse_seen;       /* read_mouse returned 1 at least once */
    uint32_t mouse_motion_reads; /* calls that returned movement */
    int32_t sum_dx;            /* all movement taken */
    int32_t sum_dy;
    int32_t sum_wheel;
    int32_t wheel_up;          /* wheel counts away from the user */
    int32_t wheel_down;
    uint32_t buttons_seen;     /* PRG32_MOUSE_* ever down */
    int32_t max_abs_dx;        /* largest |dx| in one call */
    int32_t max_abs_dy;
    uint16_t keys[MAX_KEYS];
} board_probe_record_t;

static board_probe_record_t rec;
static uint32_t s_saved_at;
static int s_dirty;
static int s_cursor_x = 160;
static int s_cursor_y = 140;
static int s_present;
static uint8_t s_buttons;

void board_probe_init(void) {
    rec.magic = 0x31424b52u;
    s_saved_at = prg32_ticks_ms();
    s_dirty = 1;
}

static int32_t magnitude(int32_t v) {
    return v < 0 ? -v : v;
}

void board_probe_update(void) {
    uint16_t key;
    while ((key = prg32_read_key()) != PRG32_KEY_NONE) {
        if (rec.key_count < MAX_KEYS) {
            rec.keys[rec.key_count] = key;
        }
        rec.key_count++;
        s_dirty = 1;
    }
    prg32_mouse_t mouse;
    s_present = prg32_read_mouse(&mouse);
    if (s_present) {
        if (!rec.mouse_seen) {
            rec.mouse_seen = 1;
            s_dirty = 1;
        }
        if (mouse.dx || mouse.dy || mouse.wheel) {
            rec.mouse_motion_reads++;
            rec.sum_dx += mouse.dx;
            rec.sum_dy += mouse.dy;
            rec.sum_wheel += mouse.wheel;
            if (mouse.wheel > 0) {
                rec.wheel_up += mouse.wheel;
            } else {
                rec.wheel_down -= mouse.wheel;
            }
            if (magnitude(mouse.dx) > rec.max_abs_dx) {
                rec.max_abs_dx = magnitude(mouse.dx);
            }
            if (magnitude(mouse.dy) > rec.max_abs_dy) {
                rec.max_abs_dy = magnitude(mouse.dy);
            }
            s_dirty = 1;
        }
        if ((rec.buttons_seen | mouse.buttons) != rec.buttons_seen) {
            rec.buttons_seen |= mouse.buttons;
            s_dirty = 1;
        }
        s_buttons = mouse.buttons;
        s_cursor_x += mouse.dx;
        s_cursor_y += mouse.dy;
        if (s_cursor_x < 0) s_cursor_x = 0;
        if (s_cursor_x > PRG32_LCD_W - 4) s_cursor_x = PRG32_LCD_W - 4;
        if (s_cursor_y < 100) s_cursor_y = 100;
        if (s_cursor_y > 196) s_cursor_y = 196;
    }
    uint32_t now = prg32_ticks_ms();
    if (s_dirty && now - s_saved_at >= 1000u) {
        prg32_save_write(0, 1, &rec, sizeof(rec));
        s_saved_at = now;
        s_dirty = 0;
    }
}

static void put_number(char *out, int32_t v) {
    char tmp[12];
    int n = 0;
    uint32_t u = v < 0 ? (uint32_t)-v : (uint32_t)v;
    do {
        tmp[n++] = (char)('0' + u % 10u);
        u /= 10u;
    } while (u);
    int i = 0;
    if (v < 0) {
        out[i++] = '-';
    }
    while (n) {
        out[i++] = tmp[--n];
    }
    out[i] = 0;
}

void board_probe_draw(void) {
    char line[40];
    char number[12];
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "PRG32 KEY/MOUSE BOARD PROBE (ABI 1.16)", PRG32_COLOR_WHITE,
                    PRG32_COLOR_BLACK);
    uint32_t n = rec.key_count < MAX_KEYS ? rec.key_count : MAX_KEYS;
    uint32_t first = n > 36 ? n - 36 : 0;
    uint32_t i;
    for (i = 0; first + i < n; ++i) {
        uint16_t k = rec.keys[first + i];
        line[i] = (k >= 32 && k < 127) ? (char)k : (k == PRG32_KEY_ENTER ? '|' : '.');
    }
    line[i] = 0;
    prg32_gfx_text8(8, 28, "TYPED:", PRG32_COLOR_CYAN, PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 40, line, PRG32_COLOR_GREEN, PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 60, s_present ? "MOUSE: CONNECTED" : "MOUSE: NONE",
                    s_present ? PRG32_COLOR_GREEN : PRG32_COLOR_RED, PRG32_COLOR_BLACK);
    put_number(number, rec.sum_wheel);
    prg32_gfx_text8(8, 72, "WHEEL", PRG32_COLOR_CYAN, PRG32_COLOR_BLACK);
    prg32_gfx_text8(56, 72, number, PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
    prg32_gfx_text8(104, 72, (s_buttons & PRG32_MOUSE_LEFT) ? "L" : "-", PRG32_COLOR_YELLOW,
                    PRG32_COLOR_BLACK);
    prg32_gfx_text8(112, 72, (s_buttons & PRG32_MOUSE_MIDDLE) ? "M" : "-", PRG32_COLOR_YELLOW,
                    PRG32_COLOR_BLACK);
    prg32_gfx_text8(120, 72, (s_buttons & PRG32_MOUSE_RIGHT) ? "R" : "-", PRG32_COLOR_YELLOW,
                    PRG32_COLOR_BLACK);
    prg32_gfx_text8(136, 72, (s_buttons & PRG32_MOUSE_BACK) ? "B" : "-", PRG32_COLOR_YELLOW,
                    PRG32_COLOR_BLACK);
    prg32_gfx_text8(144, 72, (s_buttons & PRG32_MOUSE_FORWARD) ? "F" : "-", PRG32_COLOR_YELLOW,
                    PRG32_COLOR_BLACK);
    prg32_gfx_rect(s_cursor_x, s_cursor_y, 4, 4,
                   s_buttons ? PRG32_COLOR_YELLOW : PRG32_COLOR_WHITE);
}
