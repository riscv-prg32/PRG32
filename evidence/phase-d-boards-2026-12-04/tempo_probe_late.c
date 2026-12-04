/* Tempo probe, late start (Phase D board check). The same 20.000 s track as
 * evidence/phase-d-inc1-2026-12-04/tempo_probe, started 180 frames after the
 * cartridge loads instead of at init. Loading a cartridge maps flash, which
 * stalls the audio task while the I2S queue keeps playing, so at init the
 * engine is less far ahead of the speaker than later; console lines are
 * printed when audio is rendered, not when it is heard. Starting late
 * separates that effect from the tempo itself. */
#include "prg32.h"
#include "prg32_audio.h"

static uint32_t frames;

void tempo_probe_late_init(void) {
  frames = 0;
}

void tempo_probe_late_update(void) {
  if (++frames == 180u) {
    prg32_audio_play_track(0);
  }
}

void tempo_probe_late_draw(void) {
  prg32_gfx_clear(PRG32_COLOR_BLACK);
  prg32_gfx_text8(8, 8, "TEMPO PROBE, LATE START", PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
}
