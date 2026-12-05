#include "prg32.h"

/* C6 level probe, screen static apart from the label: every 5 s a louder
 * sound. 1: one tone, master 64. 2: one tone, master 128. 3: one tone,
 * master 255. 4: a 4-voice chord, master 255. */

static uint32_t start_ms;
static int phase = -1;
static const uint8_t masters[4] = {64, 128, 255, 255};

void level_probe_init(void) {
    start_ms = prg32_ticks_ms();
}

void level_probe_update(void) {
    int now = (int)(((prg32_ticks_ms() - start_ms) / 5000u) % 4u);
    if (now != phase) {
        phase = now;
        prg32_audio_set_master_volume(masters[phase]);
        prg32_audio_note(0, PRG32_DEFAULT_INSTRUMENT_ID, 57, 127, 6000);
        if (phase == 3) {
            prg32_audio_note(1, PRG32_DEFAULT_INSTRUMENT_ID, 61, 127, 6000);
            prg32_audio_note(2, PRG32_DEFAULT_INSTRUMENT_ID, 64, 127, 6000);
            prg32_audio_note(3, PRG32_DEFAULT_INSTRUMENT_ID, 69, 127, 6000);
        } else {
            prg32_audio_note_off(1);
            prg32_audio_note_off(2);
            prg32_audio_note_off(3);
        }
    }
}

void level_probe_draw(void) {
    static int labelled = -1;
    if (labelled != phase) {
        labelled = phase;
        prg32_gfx_clear(0);
        /* Literals, not a pointer table: a portable cartridge cannot relocate one. */
        prg32_gfx_text8(8, 8, phase == 0 ? "1 TONE 64" : phase == 1 ? "2 TONE 128"
                              : phase == 2 ? "3 TONE 255" : "4 CHORD 255",
                        PRG32_COLOR_WHITE, 0);
    }
}
