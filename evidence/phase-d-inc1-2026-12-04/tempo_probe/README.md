# Tempo Probe

A cartridge and a host script that time the
[logical audio clock](../../../docs/software/audio_engine.md#logical-audio-clock)
on a target. Results: [board_checks.txt](../board_checks.txt).

- `tempo_probe.json`: one track, `SET_TEMPO 120`, then 20 notes on channel 0
  eight ticks apart, then `NOTE_OFF`. That is 160 ticks of 125 ms, 20.000 s of
  tracker time.
- `tempo_probe.c`: plays track 0 at init and shows the expected time on
  screen.
- `measure_tempo.py`: timestamps every byte of the console on the host and
  prints the time from the firmware's `PLAY_TRACK SUCCESS` line to its
  `TRACKER STOPPED: END OF TRACK` line.

Build and run, from the repository root with the ESP-IDF environment sourced:

```bash
python3 tools/prg32audio_pack.py evidence/phase-d-inc1-2026-12-04/tempo_probe/tempo_probe.json --out /tmp/tempo_probe.aud
```

```bash
python3 -m prg32 cartridge build evidence/phase-d-inc1-2026-12-04/tempo_probe/tempo_probe.c --portable --entry-prefix tempo_probe --name tempo-probe --audio-block /tmp/tempo_probe.aud --out /tmp/tempo_probe.prg32
```

```bash
python3 evidence/phase-d-inc1-2026-12-04/tempo_probe/measure_tempo.py <port or socket://127.0.0.1:5555> --upload /tmp/tempo_probe.prg32 --slot cart7
```

`--upload` writes the slot given with `--slot`. Back the slot up first:
it is overwritten on a board.
