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
| `harness_audio.c` | `audio_mixer.c`, `audio_mod.c`, `audio_synth.c`, `audio_assets.c`, `audio_tracker.c`, `audio_schedule.c`, `audio_selftest.c` | PCM, mono and stereo, rendered through `prg32_audio_render()`: default instrument notes with release, PCM samples with pitch and pan, and track 0 of the Bach demo and Blackjack `AUD0` blocks for 10 s. Since Phase D increment 1 (2026-12-04), the [engine inventory](audio_engine.md): every synth waveform, filter extremes, and ADSR edge (`synth`); voice allocation, stealing, clipping, dropped and timed notes (`voices`); every tracker command, tempo limits, `JUMP` to itself and past the end, `END` (`tracker`); one-shot and looped samples, pitch 0 and 65535, pan clamping, a PCM instrument's defaults (`sample_edges`); `audio_engine.txt` with the results and voice states of those calls and 13 cases of a damaged `AUD0` field per demo block. The [logical audio clock](audio_engine.md#logical-audio-clock): the Bach track for 10 s in the board cadence (128 frames at 22050 Hz, `*_c6_cadence_mono.pcm`) and `audio_clock.txt`. Since increment 4 (sample-accurate events), the trace renders the track one frame at a time and in 441-, 128-, and 97-frame buffers and compares every sample. It also checks every event's frame against a schedule computed from the tracker rules, and compares with a model of the pre-Phase D ESP32-C6 stepping. Since increment 2, the [output stage](audio_engine.md#output-stage): the same track through `prg32_audio_render_output()` at the ESP32-P4's 16 kHz (`*_p4_cadence_mono.pcm`) and, since increment 11, its 48 kHz (`*_p4_48000_mono.pcm`), and checked at 16 kHz stereo, 8 kHz, 12 kHz, 44.1 kHz, and 48 kHz stereo, every output sample against a reference written from the formulas (since increment 3, a direct-convolution anti-aliasing filter below the engine rate, then the resampler); output at 22050 Hz equal to the engine; the restart after a mode change. Since increment 5, [16-bit samples and interpolation](audio_engine.md#16-bit-samples-and-interpolation): `audio_pcm16_*.pcm` with four such voices, and `audio_pcm16.txt` with seven single-voice cases checked frame by frame against a reference, and the loader's two-bytes-per-sample checks. Since increment 6, [buses and lost voices](audio_engine.md#buses-and-lost-voices): `audio_buses_*.pcm` with a track and effects while both bus volumes change, and `audio_buses.txt` with every loss counter, the bus of tracker voices, out-of-range arguments, the reset at a cartridge load, eight bus volumes checked frame by frame against a reference, and a synth voice on the music bus. Since increment 7, [scheduled commands](audio_engine.md#scheduled-commands): `audio_schedule_*.pcm` with a 24-call pattern of scheduled notes, samples and note-offs, and `audio_schedule.txt` with that pattern at 128-, 97- and 1-frame buffers compared with 441, 25 calls on the first frame of their millisecond, the order of calls due together, late calls, a full queue, `stop_all`, the reset, and the clock's wrap. Since increment 8, [voices and reserves](audio_engine.md#voices-and-reserves): `audio_reserve_*.pcm` with a track and reserved effects, `audio_reserve.txt` with the calls, every reserve rule, and 20,000 random starts and stops checked against the guarantee and, with no reserve, against the legacy voice; with 32 voices `audio_voices32.txt` and `audio_voices32_*.pcm` (33 `play_sample` calls, the tracker's channels 0 to 7, 32 voices at once, a demo track equal on 32 and 8 voices). Since increment 9, [MOD playback](audio_engine.md#mod-playback): modules built byte by byte in the harness with procedural samples; `audio_mod.txt` with every effect traced tick by tick against hand-worked periods and volumes, positions after jumps, breaks, loops and delays, every header rule, the voices, pan and reserve, the calls that stop a module, every truncation of the demo song and 3000 damaged modules; `audio_mod_*.pcm`, the demo song, which must render the same at 441-, 128-, 97- and 1-frame buffers. Since increment 10, [long samples](audio_engine.md#long-samples): `audio_long.txt` with ten single-voice cases of 65500 to 131070 samples and two MOD cases with a 131070-byte sample, every frame's position and play state against a closed form and the PCM against the reference. Since increment 13, the [channel mix per bus](audio_engine.md#channel-mix-per-bus): `audio_mix.txt` with findings 4 and 9 rendered in both mix modes (the per-bus mode must leave the effect or the track exactly as alone), the cartridge's mix on the music's channel, entering the per-bus mode mid-sound, the mode calls and their reset, each scheduled mix and tempo call on the first frame of its millisecond, a tempo change against hand-worked tick times, late, ignored, clamped and refused calls; `audio_mix_schedule_*.pcm`, a 28-call pattern of scheduled fades, pans, bus volumes and tempos over a track and two effects, which must render the same at 441-, 128-, 97- and 1-frame buffers. Since increment 15, the `default_notes`, `samples`, `synth`, `voices`, `tracker` and `sample_edges` scenarios live in `components/prg32_audio/audio_selftest.c`, which the firmware also builds to render them on the target ([board PCM self-test](audio_engine.md#board-pcm-self-test)); since increment 16 every audio PCM vector does, the harness keeping its checks around each one (the other buffer sizes, energies, end positions), and `golden.py --write-selftest-data` copies the two AUD0 blocks and two MOD songs the firmware plays into `components/prg32_audio/selftest/`. Increment 14: `audio_handles.txt` with the voice handle calls, a handle whose voice a sample, a track note or a MOD took, timed and synth notes, finding 3, the generation wrap, `release_sample` and a re-registration rendered with and without the old memory scribbled over (0 samples may differ), an overwritten MOD order table, and `stop_all` against `clear_assets`; `audio_handles_*.pcm`, a pattern of handle calls over a track. The harness stops (exit 4) if the clock gains or loses a millisecond, a buffer size changes one sample, an event is off the first frame of its millisecond, one output sample differs from the reference, a 16-bit or interpolated voice differs by one sample from its reference, a lost voice is counted wrongly, a bus gain differs from its reference, a scheduled call acts off its frame, out of order, or is counted wrongly, or a start takes a voice a reserve keeps or a track leaves channels 0 to 7, or a MOD effect, position, header rule or voice differs from its hand-worked value, or a long sample's position, stop frame or PCM differs from its reference, or the per-bus mix lets one bus change the other's mix, changes a sample at the switch, or a scheduled mix call acts off its frame, or a voice handle reaches a sound it did not start, is not refused and counted once its sound ended, or changes the channel's mix, or `release_sample` or a re-registered sample leaves the old memory read, or a MOD reads an order past its patterns, or `clear_assets` leaves a track running |
| `harness_gfx.c` | `prg32_sprite.c`, `prg32_tile.c` | 320x200 RGB565 frames: tile grid, dual playfield with scroll, parallax, and camera, every sprite path with clipping |
| `harness_display.c` | `prg32_framebuffer.c` with each panel driver (`prg32_display_qemu_rgb.c`, `prg32_display_ili9341.c`), `prg32_gfx_common.c`, `prg32_present.c`, `prg32_sprite.c`, `prg32_tile.c` | Whole 320x240 panel read back after `prg32_gfx_present()` for five scenes per backend: RGB565 primitives and text with clipping, indexed drawing with palette edits, status bands, a fullscreen request, sprites and tiles through the backend's own paths; plus the default palette as text in `tests/golden/expected/`. Since the common framebuffer (2026-12-03) both builds give byte-identical frames and palettes. A third build, `qemu_rgb_800x600` (Phase C, 2026-12-04), is the QEMU driver with an 800x600 panel, integer scaling, and a `0x0841` letterbox: `golden.py` fails unless its logical frames and palette equal the other two, and its panel memory is recorded (`*_panel.rgb565`); the 320x240 QEMU build checks that its panel memory equals the logical frame |
| `harness_present.c` | `prg32_present.c`, `prg32_framebuffer.c`, `prg32_gfx_common.c` | The [presentation layer](display_presentation.md): a console scene (palette extremes, all system colours, both bands, edge pixels) laid onto 13 panels (identity, integer 2x with and without letterbox, aspect-fit, stretch, rotations 90, 180, 270, a smaller panel, odd sizes, 10x10), each panel image recorded; an odd 7x5 image on 5 odd panels in every mode and rotation; `present_layouts.txt` in `tests/golden/expected/`. The harness stops (exit 4) if the identity layout differs from the logical image, small dirty rectangles differ from one whole blit or write outside their mapped rectangle, a panel pixel is not the letterbox or the nearest-neighbour logical pixel, or an invalid configuration is accepted |
| `harness_controller.c` | `prg32_controller.c`, `prg32_input.c`, `prg32_input_common.c`, `prg32_usb_hid.c` (its stubs: USB HID is ESP32-P4 only), `prg32_joystick_analog.c`, `prg32_joystick_digital.c`, `prg32_diag.c`, `prg32_settings.c` (the calibration's settings store), and the real `main/prg32_config.h`, once per pin profile (QEMU, `breadboard1`, `breadboard2`, `pcb1`) | Text trace: the GPIO-to-button map, sources combined (since Phase E increment 6, 2026-12-06, with opposing directions cancelled across sources, which changed the LEFT+RIGHT and UP+DOWN lines of every profile on purpose), the restart hotkey, the remote key hold rule (including the clock wrap), the axis and player calls, one input snapshot per frame (since Phase E increment 8: lines added, none changed); for the analog stick also sweeps, dead zone, hysteresis, a failed conversion, the rest position measured at boot or held, and saved, invalid, and partial calibrations |
| `harness_cart.c` | `prg32_cart.c`, `prg32_storage.c`, `prg32_settings.c` | Text trace of the cartridge runtime over RAM-backed flash (eight 128 KiB slots, 4 KiB sectors, NOR rules: erase to `0xff`, writes only clear bits) and in-memory NVS: every result and error text of store, stream, select, default slot, install, erase, slot info, and unload; every flash, NVS, audio, and runtime hook call they make; validation of 17 damaged images; injected faults (a missing `cart7`, failing erase, write, and map, a full NVS); an upload that stops halfway; a damaged metadata trailer; a digest of each slot; and the [application identity](save_abi.md#application-identity) of cartridges with and without metadata (nested, escaped, empty, numeric, and over-long `id` values, `META` after another block, loaded from RAM and from a slot); and, since 2026-12-13, cartridges run from a RAM image the loader takes over, as the [microSD card](../hardware/sd_card.md) does (`prg32_cart_check_image()` and `prg32_cart_run_owned_image()`: run, replaced by another, replaced by a slot, refused for a bad CRC or a NULL image, unloaded), with the card files closed at each load and unload. Kept in `tests/golden/expected/` |
| `harness_save.c` | `prg32_save.c` (included, so the harness can reboot the store), `prg32_storage.c` | Text trace of the [save store](save_abi.md) over a RAM-backed 512 KiB `saves` partition: no cartridge, no partition, first use, every call and error, quota, a full store, the 64-save limit, compaction, a damaged save and an unfinished write, damaged bank headers; and power cuts before every flash operation of a first format, an overwrite, a delete, and a compacting overwrite, each followed by a reboot and checks that every save is old or new and that writes still work. Also `save_container.bin`, one container as stored, which `tests/test_prg32_save.py` rebuilds with the Python writer. A second trace, `save_transfer.txt`, covers the host transfers behind the [save messages](usb_protocol.md#save-messages) (`prg32_save_host.h`): no partition, an import with no cartridge loaded, export in 960-byte pieces, delete, 20 malformed containers refused with flash untouched, quota and room for imports, a copy of every save to a second console, and power cuts before every flash operation of an import; `save_export.bin` is one exported container, which `tests/test_save_protocol.py` rebuilds. A third trace, `save_counters.txt` (since Phase F increment 3, 2026-12-06; the other two unchanged by it), covers the [store counters](save_abi.md#store-counters): a first format, commits and a delete, a compaction that copies the live save only, a reboot, a power cut that leaves the bank dirty and the write that compacts first, and a failing flash write, on a clock of 1 us per flash operation and read. A fourth, `save_skip.txt` (since Phase F increment 11; the other three unchanged by it), covers [writes equal to the stored save](save_abi.md#flash-wear): equal and different writes (a byte, a bit, the schema, the length, the slot, the application, an import's timestamp), empty and 16 KiB saves, a deleted slot, imports, a reboot, 200 equal 16 KiB writes with no compaction, and a failing comparison read, each with whether flash changed and the `appends` and `skipped` counters. A fifth, `save_interval.txt` (since Phase F increment 12; the old traces run with the limit off, so they are unchanged), covers the [minimum time between writes](save_abi.md#minimum-time-between-writes) on a controlled clock: a changed write refused at 16 ms and 999 ms and taken at 1000 ms, an equal write never refused, a refused write not restarting the time, separate slots and applications, a delete, host imports, a compaction, a reboot, and the 32-bit millisecond wrap, each with the `appends`, `skipped` and `busy` counters. A sixth, `save_full.txt` (since Phase F increment 15), fills a store to the byte and deletes from it as a cartridge and as a host, with a reboot, and cuts power before each of the 1,034 flash operations of such a delete ([a full store](save_abi.md#a-full-store)). All six kept in `tests/golden/expected/` |
| `harness_input.c` | `prg32_qemu_input.c` | Button mask every 10 ms for a key trace (WASD, HJKL/ZXCV, Q/E, Enter, Space, ANSI and SS3 arrows, lone ESC, unmapped bytes) starting just below the 32-bit clock wrap; kept as text in `tests/golden/expected/`. Since ABI 1.16 (Phase E) also the characters it hands to `prg32_read_key()` for the same trace and for a text-only trace (CR, LF, CR LF, Delete, Tab, printable ASCII, a control byte, a lone ESC), in `input_qemu_typed.txt` |
| `tools/prg32audio_pack.py` | — | The `AUD0` blocks packed from `cartridges/bachdemo/assets/audio.json` and `cartridges/blackjack/audio.json` |

The reference configuration is the QEMU one (`profiles/sdkconfig.defaults.qemu`,
copied in `tests/golden/stubs/sdkconfig.h`): 22050 Hz, 8 voices (since Phase D
increment 8 `golden.py` also builds the audio harness for 32 voices, the
ESP32-P4 count, runs it with 8, and requires every output to be the same byte
for byte), master
volume 96, and the QEMU audio cadence of one 441-frame buffer per 20 ms step.
That cadence contains no wall clock, so the PCM is the same on every host.
`harness_gfx.c` replaces the backend primitives with a reference RGB565
surface; it keeps the sprite and tile RGB565 row paths covered, although no
firmware build takes them since every target draws into the indexed
framebuffer. `harness_display.c` builds the real framebuffer with each panel
driver, so the two must agree ([one framebuffer](platform_port.md#one-framebuffer)).
`harness_controller.c` uses no fixed configuration: `golden.py` builds each
profile's `sdkconfig.h` input settings as the firmware build does, from the
Kconfig defaults and the profile's defaults files
(`profiles/sdkconfig.defaults`, then `.esp32c6` and `sdkconfig.pins.<profile>`,
or `.qemu`). The untracked `sdkconfig.defaults.local` is left out.
`harness_cart.c` builds `prg32_cart.c` with its execution window's ESP-IDF
linker section turned into a plain alignment (a macOS host rejects the
section name), and leaves the header's `load_addr` out of the slot digests,
because a legacy image stores the host address of the window there. Both
`harness_cart.c` and `harness_controller.c` script NVS themselves;
`stubs/nvs_host_unused.c` gives every other NVS call of `prg32_settings.c` a
weak definition that stops the run, so a call the trace does not record
cannot pass unnoticed. Its flash map stub behaves as ESP-IDF's
`spi_flash_mmap`: mapping a block that is already mapped returns the existing
view with a handle that owns nothing, and unmapping the owner removes the view
for every handle. The harness stops (exit 4) when an unmap removes the loaded
`AUD0` block; the scenario that runs the loaded slot again checks it (a board
panic, fixed on 2026-12-04). The loader's `prg32_port_exec_prepare()` (Phase A
increment 6) is stubbed without a trace line, because the vectors were
recorded before it existed and it does nothing on ESP32-C6 and QEMU.

```bash
python3 tests/golden/golden.py            # compare; exit 1 on a mismatch
python3 tests/golden/golden.py --update   # record new vectors
```

Update the vectors only for an intended, documented behaviour change, in the
same commit as that change, and say why in the commit message. Never update
them to make a refactoring pass: a mismatch after a refactoring is a
regression.

### Not Covered Yet

- The panel drivers themselves: SPI transfers to the ILI9341 and the QEMU
  RGB panel calls are stubbed (`stubs/prg32_qemu_rgb_panel_host.c` for the
  QEMU panel, whose memory the harness reads). The display vectors stop at
  the image each backend would send.
- The drivers under the input path: GPIO levels, ADC conversions, and NVS
  are scripted by the controller harness, and the QEMU keyboard by the key
  trace.
- Running cartridge code: the storage trace loads cartridges but never calls
  their entry points (they are RISC-V code at host addresses), so it covers
  only the calls that refuse to run, and not a cartridge switching slots.
- Settings store users other than the cartridge runtime and the analog stick
  calibration (bands, scores, multiplayer, Store, system, Wi-Fi), and the
  real flash driver (timing, wear, power loss). Those users were moved
  call for call (Phase A increment 6) and checked on a board instead.
- Audio output devices: the I2S writes, the ES8311 codec, and the QEMU audio
  player. Board audio timing is covered only as a cadence (frames per buffer
  and rate) on the [logical audio clock](audio_engine.md#logical-audio-clock),
  which every target shares since Phase D increment 1; before it the
  ESP32-C6 task stepped by wall-clock milliseconds.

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
compiler. The ABI table ends with one pointer per entry, so its expected size
grows by 4 bytes for every entry appended since the snapshot (ABI 1.9 added
7); everything before the pointers must stay put. Never edit the frozen file;
a new ABI major gets its own snapshot.
The append-only rules themselves are in
[ABI compatibility](../agents/cartridge_abi_compatibility.md).
