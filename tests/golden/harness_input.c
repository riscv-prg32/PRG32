/* Golden input trace: drives the real QEMU keyboard decoder on a host.
 *
 * Compiled with components/prg32/prg32_qemu_input.c, which the plan names as
 * the authoritative key mapping. The clock prg32_ticks_ms() is controlled
 * here, so the trace is deterministic, and it starts just below the 32-bit
 * wrap to check that key holds survive it.
 *
 * Usage: harness_input <out_dir>
 * Writes <out_dir>/input_qemu_keys.txt: one "t_ms buttons" line (hex button
 * mask, PRG32_BTN_* bits) every 10 ms. */
#include "prg32.h"
#include <stdio.h>
#include <stdlib.h>

uint32_t prg32_qemu_input_read(void);
void prg32_qemu_input_feed(uint8_t byte);

static uint32_t g_now;
uint32_t prg32_ticks_ms(void) { return g_now; }

typedef struct {
    uint32_t at;      /* ms after the start of the trace */
    const char *bytes;
} key_event_t;

/* Each line exercises one mapping rule of qemu_process_key(). */
static const key_event_t k_events[] = {
    {0, "w"},          /* UP */
    {50, "a"},         /* LEFT, overlapping UP */
    {100, "w"},        /* repeated key extends the 120 ms hold */
    {300, "S"},        /* upper case: DOWN */
    {300, "d"},        /* same instant: RIGHT */
    {500, "\r"},       /* START */
    {520, " "},        /* START again */
    {700, "hjkl"},     /* A B C D */
    {900, "zxcv"},     /* A B C D, second layout */
    {1100, "qe"},      /* L R */
    {1300, "\x1b[A"},  /* arrow up */
    {1310, "\x1b[B"},  /* arrow down */
    {1320, "\x1b[C"},  /* arrow right */
    {1330, "\x1b[D"},  /* arrow left */
    {1500, "\x1b"},    /* lone ESC: B after the 40 ms escape timeout */
    {1700, "\x1bOA"},  /* SS3 arrow (ESC O A): UP */
    {1800, "\x1bO"},   /* ESC O with no letter: nothing after the timeout */
    {1900, "\b"},      /* backspace: B */
    {2100, "?7#"},     /* unmapped bytes: nothing */
    {2300, "\x1b[Z"},  /* unknown escape sequence: nothing */
};

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s <out_dir>\n", argv[0]);
        return 1;
    }
    char path[1024];
    snprintf(path, sizeof(path), "%s/input_qemu_keys.txt", argv[1]);
    FILE *out = fopen(path, "w");
    if (!out) {
        perror(path);
        return 2;
    }
    const uint32_t start = 0xffffffffu - 1000u;
    size_t next = 0;
    const size_t count = sizeof(k_events) / sizeof(k_events[0]);
    for (uint32_t t = 0; t <= 2600u; t += 10u) {
        g_now = start + t;
        while (next < count && k_events[next].at == t) {
            for (const char *b = k_events[next].bytes; *b; ++b) {
                prg32_qemu_input_feed((uint8_t)*b);
            }
            ++next;
        }
        fprintf(out, "%u %03x\n", (unsigned)t, (unsigned)prg32_qemu_input_read());
    }
    fclose(out);
    return next == count ? 0 : 4;
}
