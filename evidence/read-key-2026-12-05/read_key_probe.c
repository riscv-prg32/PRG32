#include "prg32.h"

/* prg32_read_key and prg32_read_mouse (ABI 1.16) probe: every frame it reads
 * typed characters until prg32_read_key() returns PRG32_KEY_NONE, keeps up to
 * 64 of them, and writes them to save slot 0 when the count changes. The host
 * (read_key_probe.py) sends raw keyboard bytes to QEMU over the device
 * protocol socket and reads the save back. The screen shows the last keys.
 * At start it also calls prg32_read_mouse() on a struct full of 0x55 and with
 * NULL: QEMU has no mouse, so both return 0 and the struct reads all zero. */

#define MAX_KEYS 64

typedef struct {
    uint32_t magic;            /* 'RKY1' */
    uint32_t count;            /* characters read */
    uint32_t calls_empty;      /* 1: the first call, before any byte, gave 0 */
    int32_t mouse_result;      /* prg32_read_mouse(&m): 0, no mouse */
    int32_t mouse_null_result; /* prg32_read_mouse(NULL): 0 */
    uint32_t mouse_zeroed;     /* 1: every byte of m was cleared */
    uint16_t keys[MAX_KEYS];
} read_key_record_t;

static read_key_record_t rec;
static uint32_t s_saved;

void read_key_probe_init(void) {
    rec.magic = 0x31594b52u;
    rec.calls_empty = prg32_read_key() == PRG32_KEY_NONE;
    prg32_mouse_t m;
    uint8_t *bytes = (uint8_t *)&m;
    for (uint32_t i = 0; i < sizeof(m); ++i) {
        bytes[i] = 0x55;
    }
    rec.mouse_result = prg32_read_mouse(&m);
    rec.mouse_null_result = prg32_read_mouse(NULL);
    rec.mouse_zeroed = 1;
    for (uint32_t i = 0; i < sizeof(m); ++i) {
        if (bytes[i] != 0) {
            rec.mouse_zeroed = 0;
        }
    }
    prg32_save_write(0, 1, &rec, sizeof(rec));
}

void read_key_probe_update(void) {
    uint16_t key;
    while ((key = prg32_read_key()) != PRG32_KEY_NONE) {
        if (rec.count < MAX_KEYS) {
            rec.keys[rec.count] = key;
        }
        rec.count++;
    }
    if (rec.count != s_saved) {
        s_saved = rec.count;
        prg32_save_write(0, 1, &rec, sizeof(rec));
    }
}

void read_key_probe_draw(void) {
    char line[33];
    uint32_t n = rec.count < MAX_KEYS ? rec.count : MAX_KEYS;
    uint32_t first = n > 32 ? n - 32 : 0;
    uint32_t i;
    for (i = 0; first + i < n; ++i) {
        uint16_t k = rec.keys[first + i];
        line[i] = (k >= 32 && k < 127) ? (char)k : '.';
    }
    line[i] = 0;
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "PRG32 READ KEY/MOUSE PROBE (ABI 1.16)", PRG32_COLOR_WHITE,
                    PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 40, line, PRG32_COLOR_GREEN, PRG32_COLOR_BLACK);
}
