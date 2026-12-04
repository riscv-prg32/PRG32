/* Tempo probe for the Phase D logical audio clock (evidence only, not a
 * shipped cartridge). Track 0 (tempo_probe.json) is 160 ticks at 120 BPM,
 * exactly 20.000 s of tracker time; the firmware prints
 * "PLAY_TRACK SUCCESS" when it starts and "TRACKER STOPPED: END OF TRACK"
 * when it runs past the last event. A host timestamps both console lines. */
#include "prg32.h"
#include "prg32_audio.h"


void tempo_probe_init(void) {
  prg32_audio_play_track(0);
}

void tempo_probe_update(void) {}

void tempo_probe_draw(void) {
  prg32_gfx_clear(PRG32_COLOR_BLACK);
  prg32_gfx_text8(8, 8, "TEMPO PROBE 160 TICKS 120 BPM", PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
  prg32_gfx_text8(8, 24, "EXPECTED 20.000 S", PRG32_COLOR_GREEN, PRG32_COLOR_BLACK);
}
