# Golden Vectors and the ABI Freeze

Regression fixtures from Phase A of the
[unified platform plan](../roadmap/unified_platform_plan.md). They record what
the firmware does today so that refactoring (the
[platform layer](platform_port.md), and later the ESP32-P4 port) can prove it
changed nothing. Both run in `python3 -m prg32 test --unit-only`.

## Golden Vectors

`tests/golden/golden.py` compiles real firmware sources with the host C
compiler, runs them on fixed inputs, and compares the SHA-256 of every output
with `tests/golden/vectors.json`.

| Harness | Firmware sources | Outputs |
|---|---|---|
| `harness_audio.c` | `audio_mixer.c`, `audio_synth.c`, `audio_assets.c`, `audio_tracker.c` | PCM, mono and stereo: default instrument notes with release, PCM samples with pitch and pan, and track 0 of the Bach demo and Blackjack `AUD0` blocks for 10 s |
| `harness_gfx.c` | `prg32_sprite.c`, `prg32_tile.c` | 320x200 RGB565 frames: tile grid, dual playfield with scroll, parallax, and camera, every sprite path with clipping |
| `harness_input.c` | `prg32_qemu_input.c` | Button mask every 10 ms for a key trace (WASD, HJKL/ZXCV, Q/E, Enter, Space, ANSI and SS3 arrows, lone ESC, unmapped bytes) starting just below the 32-bit clock wrap; kept as text in `tests/golden/expected/` |
| `tools/prg32audio_pack.py` | — | The `AUD0` blocks packed from `cartridges/bachdemo/assets/audio.json` and `cartridges/blackjack/audio.json` |

The reference configuration is the QEMU one (`profiles/sdkconfig.defaults.qemu`,
copied in `tests/golden/stubs/sdkconfig.h`): 22050 Hz, 8 voices, master
volume 96, and the QEMU audio cadence of one 441-frame buffer per 20 ms step.
That cadence contains no wall clock, so the PCM is the same on every host.

```bash
python3 tests/golden/golden.py            # compare; exit 1 on a mismatch
python3 tests/golden/golden.py --update   # record new vectors
```

Update the vectors only for an intended, documented behaviour change, in the
same commit as that change, and say why in the commit message. Never update
them to make a refactoring pass: a mismatch after a refactoring is a
regression.

### Not Covered Yet

- The display backends' own primitives (`prg32_gfx_clear`, `_pixel`, `_rect`,
  text, palette, bands) are implemented separately in
  `prg32_display_ili9341.c` and `prg32_display_qemu_rgb.c`. The harness
  replaces them with a reference surface that follows the QEMU clipping rules.
  Moving them into one common logical framebuffer is the next Phase A step
  ([roadmap](../roadmap/README.md#phase-a-progress)).
- GPIO, analog, and remote (KEY message) input paths.
- ESP32-C6 audio timing: its audio task steps the tracker by elapsed
  wall-clock milliseconds, not by 20 ms buffers (see the roadmap findings).

## ABI Freeze

`tests/golden/abi_1.8.json` is a frozen copy of `prg32-cart-abi` 1.8: all 144
entries with their index and signature, the ABI hash `0x71b93e23` and its
compatible hashes, the public constants (`PABI`/`PRG2` magics, import models,
feature bits, button bits, screen sizes), and the RV32 layouts of
`prg32_cart_header_t`, `prg32_cart_header_v2_t`, and `prg32_abi_table_t`.

`tests/test_abi_freeze.py` checks that the live manifest keeps every frozen
entry at its index with the same signature, that cartridges built for the
frozen hash stay accepted, and that constants and layouts did not move. The
layout check compiles `_Static_assert` lines with `riscv32-esp-elf-gcc`
(skipped when ESP-IDF is not installed) and the packed headers with the host
compiler. Never edit the frozen file; a new ABI major gets its own snapshot.
The append-only rules themselves are in
[ABI compatibility](../agents/cartridge_abi_compatibility.md).
