/* Shared by long_aud_probe.c and long_mod_probe.c (Phase D increment 10). The
 * record goes to save slot 0 (read over the device protocol) and is drawn as
 * blocks, one row of 32 per word, white for a 1 bit, most significant bit
 * first, read back from /api/screenshot.bmp on a board without the protocol
 * (the ESP32-C6 pcb1). */
#include "prg32.h"

#define LONG_WORDS 7
#define LONG_NOT_SEEN 0xffffffffu
#define LONG_TIMEOUT_MS 6000u

typedef struct {
    uint32_t magic;       /* 'LNGA' or 'LNGM' */
    uint32_t start;       /* play_sample's channel, or mod_play's result */
    uint32_t voices;      /* voices on the bus right after the start */
    uint32_t played_ms;   /* engine ms from the start to the frame that saw the voice stop */
    uint32_t position;    /* MOD position then (LNGM), else 0 */
    uint32_t max_gap_ms;  /* the longest engine-ms gap between two updates */
    uint32_t check;       /* XOR of the six words above */
} long_record_t;

static long_record_t rec;
static uint32_t start_ms;
static uint32_t last_ms;
static bool done;

/* Called first in every update: the probe sees a stop at its next update, so
 * played_ms may exceed the engine's time by up to the longest gap. */
static uint32_t long_tick(void) {
    uint32_t now = prg32_audio_clock_ms();
    if (now - last_ms > rec.max_gap_ms) {
        rec.max_gap_ms = now - last_ms;
    }
    last_ms = now;
    return now - start_ms;
}

static void long_finish(void) {
    rec.check = rec.magic ^ rec.start ^ rec.voices ^ rec.played_ms ^ rec.position ^
                rec.max_gap_ms;
    prg32_save_write(0, 1, &rec, sizeof(rec));
    done = true;
}

static void long_draw(void) {
    prg32_gfx_clear(0);
    if (!done) {
        return;
    }
    const uint32_t *w = (const uint32_t *)&rec;
    for (int row = 0; row < LONG_WORDS; ++row) {
        for (int bit = 0; bit < 32; ++bit) {
            uint16_t color = (w[row] >> (31 - bit)) & 1u ? 0xffff : 0x0000;
            prg32_gfx_rect(8 + bit * 9, 40 + row * 12, 8, 8, color);
        }
    }
}
