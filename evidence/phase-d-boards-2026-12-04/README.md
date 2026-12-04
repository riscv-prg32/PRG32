# Phase D Increments 1 to 6 on the Boards

Board check of the [Phase D](../../docs/roadmap/README.md#phase-d-progress)
audio work on an ESP32-C6 `pcb1` and the ESP32-P4 in bring-up. Results:
[checks.txt](checks.txt).

- `board_check.py`: tempo probe three times with `/api/runtime` read during the
  first, then `pcm16_probe` and `busprobe`. `--protocol` uploads and exports
  saves over the device protocol (P4); without it, uploads go over HTTP (C6).
- `clock_rate.py`: engine frames per second of host time over 60 s.
- `tempo_probe_late.c`: the increment 1 tempo probe, started 180 frames after
  the cartridge loads (see checks.txt for why).
- `pcm16_probe/`: an AUDIO block with an 8-bit and a 16-bit looped,
  interpolated sample; the cartridge requires `audio_pcm16`.

Build the probes as in
[the tempo probe README](../phase-d-inc1-2026-12-04/tempo_probe/README.md),
with `--audio-block` from `tools/prg32audio_pack.py`. Every upload overwrites a
cartridge slot and writes a save: back the board up first.
