#include "prg32.h"

/* C6 threshold probe: a 4-voice chord, every 5 s at another master volume.
 * Peaks from the host engine: 48 -> 2.9k, 64 -> 3.8k, 96 -> 5.7k,
 * 128 -> 7.6k, 160 -> 9.5k, 192 -> 11.4k, 224 -> 13.3k, 255 -> 15.2k. */

static uint32_t start_ms;
static int phase = -1;

static uint8_t master_for(int p) {
    switch (p) {
    case 0: return 48;
    case 1: return 64;
    case 2: return 96;
    case 3: return 128;
    case 4: return 160;
    case 5: return 192;
    case 6: return 224;
    default: return 255;
    }
}

void chord_probe_init(void) {
    start_ms = prg32_ticks_ms();
}

void chord_probe_update(void) {
    int now = (int)(((prg32_ticks_ms() - start_ms) / 5000u) % 8u);
    if (now != phase) {
        phase = now;
        prg32_audio_set_master_volume(master_for(phase));
        prg32_audio_note(0, PRG32_DEFAULT_INSTRUMENT_ID, 57, 127, 6000);
        prg32_audio_note(1, PRG32_DEFAULT_INSTRUMENT_ID, 61, 127, 6000);
        prg32_audio_note(2, PRG32_DEFAULT_INSTRUMENT_ID, 64, 127, 6000);
        prg32_audio_note(3, PRG32_DEFAULT_INSTRUMENT_ID, 69, 127, 6000);
    }
}

void chord_probe_draw(void) {
    static int labelled = -1;
    if (labelled != phase) {
        labelled = phase;
        prg32_gfx_clear(0);
        prg32_gfx_text8(8, 8, phase == 0 ? "CHORD 48" : phase == 1 ? "CHORD 64"
                              : phase == 2 ? "CHORD 96" : phase == 3 ? "CHORD 128"
                              : phase == 4 ? "CHORD 160" : phase == 5 ? "CHORD 192"
                              : phase == 6 ? "CHORD 224" : "CHORD 255",
                        PRG32_COLOR_WHITE, 0);
    }
}
