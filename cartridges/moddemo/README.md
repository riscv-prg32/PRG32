# MOD Demo

A source-only cartridge that plays **Eight Lanes**, an original 8-channel
ProTracker module, through the firmware's
[MOD player](../../docs/software/audio_engine.md#mod-playback). It shows what
Phase D increment 12 added, each in its own part of the song:

| Part | Patterns | What to listen for |
|---|---|---|
| Intro | 0 | `E00` turns the Amiga filter on (a softer top end), `E72` square tremolo on the pad, `0xy` arpeggio, `E82` panning |
| Main | 1 | `E01` filter off, `8xx` hats sweeping from left to right, `E41` ramp vibrato on the lead, an echo detuned with `E5D` on the right |
| Glide | 2 | `E31` glissando: the lead's `3xx` slides move in semitone steps; `E42` square vibrato |
| Break | 3 | `ECx` short hats, an `E9x` snare roll, an `EEx` pattern delay, then the song loops to Main |

The screen shows the order and row, the music voices the module holds, and
the effects of the part playing. **A** stops or plays the song, **START**
plays it from the beginning. The song loops without the intro.

## Build

From the repository root, with the ESP-IDF environment sourced:

```bash
cartridges/moddemo/scripts/build.sh esp32c6
```

This writes `cartridges/moddemo/build/moddemo-esp32c6.prg32` (the same
portable cartridge serves QEMU: `scripts/build.sh qemu` only names it) and
`build/eight-lanes.mod`, the module alone, to play in another tracker. The
cartridge is built with `--required-feature audio_mod_extended`: firmware
without the 8-channel player (before Phase D increment 12) refuses to load it.
It needs 8 voices, which the ESP32-C6, QEMU and the ESP32-P4 (32) have; on
fewer it shows `MOD PLAY ERROR -5`.

Upload and run it like any cartridge, for example on QEMU with the
[device protocol](../../docs/software/usb_protocol.md) or on a board
from the setup menu (see [getting started](../../docs/usage/getting_started.md)).

## The song

`scripts/make_song.py` writes the whole module: eight samples computed from
formulas (bass pulse, saw lead and its quieter echo copy, a swept-sine kick,
noise snare and hat, an organ pad, a triangle), the four patterns, and the
order list `0 1 2 3 1 2 3` with restart at order 1. Nothing is recorded or
taken from another module. The result is the C header `src/moddemo_song.h`
(13,500 bytes), which the cartridge passes to `prg32_audio_mod_play` with
`PRG32_AUDIO_MOD_LOOP`. After changing the script, run it again:

```bash
python3 cartridges/moddemo/scripts/make_song.py --out cartridges/moddemo/src/moddemo_song.h
```

## Checks

```bash
cartridges/moddemo/scripts/test.sh
```

checks that the header matches the script, that the module is one the player
accepts (tag `8CHN`, sizes, orders, periods, sample numbers), that each part
holds the effects the screen names, and that the source compiles against the
firmware headers. CI runs it. The player's rules themselves are checked by the
golden harness (`tests/golden/harness_audio.c`).

Licence: MIT, as the rest of PRG32 (song and samples included).
