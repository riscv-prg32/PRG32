# PRG32 QEMU Screen Emulator

PRG32 can run on a desktop with Espressif QEMU and show the 320x240 PRG32 screen in a virtual RGB framebuffer window. This is intended for students who want to compile and test graphics before flashing real ESP32-C6 hardware.

## Architecture Overview

While the physical PRG32 board uses an ESP32-C6 target with an ILI9341 SPI display, the QEMU emulator targets the **ESP32-C3** using a virtual RGB display backend (`CONFIG_PRG32_DISPLAY_QEMU_RGB`). This is because the QEMU that ESP-IDF installs has a virtual display only on its ESP32-C3 machine.

The same firmware can also run on QEMU's **ESP32-C6** machine, with an Espressif QEMU built from source and patched by PRG32; see [ESP32-C6 machine](#esp32-c6-machine). The ESP32-C3 machine stays the default and the one `prg32 test` checks.

- **Separate Build Environment**: QEMU uses a separate build directory (`build-qemu`) and defaults file (`profiles/sdkconfig.defaults.qemu`) to ensure physical board configurations remain untouched.
- **Unified ABI**: Both physical and QEMU targets share the same 32-bit RISC-V calling convention and PRG32 ABI. Only the display backend changes.
- **Screen Resolution**: Framework screens use the full 320x240 resolution, while game code draws into a centered 320x200 viewport.

## How It Works

- **Display Backends**: `components/prg32/Kconfig` switches between the physical ILI9341 SPI TFT (`CONFIG_PRG32_DISPLAY_ILI9341`) and the Espressif QEMU virtual RGB panel (`CONFIG_PRG32_DISPLAY_QEMU_RGB`).
- **Virtual RGB panel**: `components/prg32/prg32_qemu_rgb_panel.c` drives
  Espressif QEMU's virtual panel (`hw/display/esp_rgb.c` in QEMU) through its
  registers at `0x21000000`: window size, 16 bits per pixel, and one "copy
  this area" request per presented frame. Its pixel memory (VRAM) is at
  `0x20000000` on the ESP32-C3 machine and `0x22000000` on the ESP32-C6
  machine. The ESP32-C3 build checks that it runs on QEMU by reading the
  machine's "QEMU" word just before the SYSCON date register; the ESP32-C6
  machine has no such word. Until 2026-12-03 PRG32 used Espressif's
  `esp_lcd_qemu_rgb` component for the same register writes; it builds only
  for the ESP32-C3, so PRG32 no longer depends on it.
- **The panel refreshes only with a display**: QEMU copies a requested area
  when its display refreshes, and the firmware waits for each copy. Start QEMU
  with `-display sdl`, as the tooling does: with `-display none` the first
  frame never finishes and the task watchdog fires.
- **Explicit Component Requirements**: `components/prg32/CMakeLists.txt` lists every ESP-IDF component whose headers the framework includes directly in `PRG32_PRIV_REQUIRES`. This includes `mbedtls`, which provides `esp_crt_bundle.h` for the Cartridge Store TLS client. Do not rely on a header being reachable through another component: the ESP32-C6 target appends `esp_websocket_client` and `mdns`, which expose `mbedtls` transitively, but the ESP32-C3 QEMU target does not, so a missing requirement fails only the QEMU build.
- **Framebuffer memory**: The QEMU backend draws into the virtual panel's own
  framebuffer, outside the emulated SRAM, which leaves 153,600 bytes more for
  the heap; see [memory](../hardware/memory.md#maximizing-free-heap).
- **Screenshots**: The QEMU backend exposes the same framebuffer snapshot API, meaning the `/api/screenshot.bmp` endpoint generates identical 320x240 BMPs as the real hardware.
- **Panel size, scaling, and rotation**: the panel window is 320x240 by
  default. `CONFIG_PRG32_QEMU_PANEL_WIDTH` and `_HEIGHT` (up to 800x600) make
  it another size; the console image is then scaled (integer by default,
  aspect-fit, or stretch), letterboxed, and optionally rotated by the
  [presentation layer](../software/display_presentation.md#using-it-on-qemu).
  Cartridges, screenshots, and the 320x200 game area do not change. Tools
  that read the panel memory or crop the window (preview recording) expect
  the default 320x240.

## Prerequisites and Installation

### Supported Hosts
Espressif provides QEMU RISC-V packages for: macOS (Intel/Apple Silicon), Windows (x64), and Linux (x86_64, arm64).

### 1. Install ESP-IDF and QEMU
Read the Install & Setup section in the main [README](/README.md).

### 2. QEMU Release

PRG32 needs Espressif QEMU `esp-develop-9.2.2-20260417` or newer: every
earlier release loses interrupts, so PRG32 stops at random on it. ESP-IDF
v5.5.6, the version PRG32 builds with, installs exactly that release
(`python $IDF_PATH/tools/idf_tools.py install qemu-riscv32`), so after
`export.sh` the `qemu-system-riscv32` on `PATH` is the right one for the
ESP32-C3 machine. ESP-IDF v5.4 installs `esp_develop_9.0.0_20240606`, one of
the affected releases: with it, install a newer release and point
`PRG32_QEMU` at it, as below.

Why: the ESP32-C3 interrupt matrix of the older releases sends each interrupt
to the CPU as a single pulse (`hw/riscv/esp32c3_intmatrix.c`). An interrupt
raised while the CPU cannot take one (interrupts masked, or another one still
being entered) is only marked pending. The matrix offers it again only when
the threshold register changes value or a CSR write sets `mstatus.MIE`.
ESP-IDF leaves an interrupt handler with `mret`, which turns `MIE` back on
without either, so the pending interrupt is not delivered. When it is the
FreeRTOS cross-core yield, every other task keeps waiting. The stalled
emulator showed exactly that: `MIE` set, threshold 1, the yield interrupt
pending, and the running task spinning in `vPortYield`. Symptoms:

- the smoke test fails with "firmware did not answer HELLO within 60 s" or
  "did not answer protocol request 7" (3 or 4 of 6 runs on 2026-12-04);
- a running console freezes in `vPortYield`
  ([multiplayer test record](../software/multiplayer_protocol.md)).

From `esp-develop-9.2.2-20260417`, the matrix holds a CPU line high for as long
as its source is asserted, its line is enabled, and its priority reaches the
threshold, so no interrupt can be lost. The same firmware passed all 13
smoke runs there
([evidence](../../evidence/qemu-smoke-2026-12-04/checks.txt)).

Install the release from
[Espressif's QEMU releases](https://github.com/espressif/qemu/releases): take
the `qemu-riscv32-softmmu-*` archive for your host, unpack it, and export the
path of its `qemu-system-riscv32`:

```bash
mkdir -p $HOME/.espressif/tools/qemu-riscv32/esp_develop_9.2.2_20261109
tar -xf qemu-riscv32-softmmu-esp_develop_9.2.2_20261109-aarch64-apple-darwin.tar.xz \
  -C $HOME/.espressif/tools/qemu-riscv32/esp_develop_9.2.2_20261109
export PRG32_QEMU=$HOME/.espressif/tools/qemu-riscv32/esp_develop_9.2.2_20261109/qemu/bin/qemu-system-riscv32
```

A QEMU built from `esp-develop` for the [ESP32-C6 machine](#esp32-c6-machine)
works too: it has the same interrupt matrix.

What the tooling does about it (`prg32/qemu/qemu_release.py` reads
`qemu-system-riscv32 --version`):

- the smoke test (`prg32 test`, `python3 -m prg32.qemu.smoke_test`) refuses a
  release older than `esp-develop-9.2.2-20260417` before it builds anything,
  and says what to install;
- `prg32 qemu run` and the QEMU runtime check print the same message and go
  on;
- a QEMU built from source reports no release date, so it is never refused.

Every QEMU command uses `PRG32_QEMU` when it is set, and the
`qemu-system-riscv32` on `PATH` otherwise.

## Running QEMU

There are several ways to run the QEMU emulator, depending on your preferred workflow.

### Option A: Python Tooling (Recommended)

The unified Python tooling is the easiest way to build and launch QEMU on any platform:

```bash
python3 -m prg32 qemu build && python3 -m prg32 qemu run
```

### Option B: VS Code Tasks

If you are using the provided `PRG32.code-workspace`, run these tasks via the command palette:
1. `PRG32: qemu set target esp32c3`
2. `PRG32: qemu build`
3. `PRG32: qemu screen`

For debugger exercises, use two terminals:
1. Run `PRG32: qemu debug server`.
2. Run `PRG32: qemu gdb`.

## Using Cartridges in QEMU

QEMU uses the same `.prg32` game packages as the physical board.

1. **Build the QEMU Emulator** (if not already built):
   ```bash
   python3 -m prg32 qemu build
   ```
2. **Prepare a Cartridge**: Build a `.prg32` cartridge for QEMU. See [../software/cartridges.md](/docs/software/cartridges.md) for details.
3. **Upload the Cartridge**: Stage it into the emulator's flash image.
   ```bash
   python3 -m prg32 qemu upload build-qemu/asteroids.prg32
   ```
4. **Run QEMU**:
   ```bash
   python3 -m prg32 qemu run
   ```
   *(Note: You can also run `python3 -m prg32 qemu build && python3 -m prg32 qemu run` to build and run sequentially).*

While QEMU is running, UART 0 is available at `127.0.0.1:5555`. The SDK can
therefore upload without restarting or rewriting the flash image:

```bash
python3 -m prg32 esp32c6 upload build-qemu/asteroids.prg32 \
  --port socket://127.0.0.1:5555 --command run
```

By changing the boot mode to 0 with the `PRG32_BOOT_SETUP_MODE=0` configuration in KConfig, the first staged cartridge starts after the splash screen. Hold A+B during boot to open setup; if no cartridge is staged, setup opens automatically.

The reference performance cartridge follows this workflow with additional
measurement controls and interpretation rules. See
[Performance Test Guide](../performance_test.md#4-run-the-reference-test-in-qemu).
QEMU does not expose a cartridge-visible Wi-Fi address, so the completion
screen shows an explicit `<board-ip>` placeholder. Retrieve the same JSON
without HTTP through `esp32c6 performance --port socket://127.0.0.1:5555`.

## ESP32-C6 Machine

QEMU's `esp32c6` machine runs the PRG32 firmware built for the ESP32-C6, the
board's chip, with the QEMU settings of the ESP32-C3 build: the virtual RGB
panel, UART keyboard input, UART audio, and OpenCores Ethernet. Espressif's
QEMU release has no `esp32c6` machine; its `esp-develop` branch has one, without
a display. [`tools/qemu/esp32c6-prg32.patch`](../../tools/qemu/esp32c6-prg32.patch)
adds what PRG32 needs:

- **The virtual RGB panel** of the `esp32c3` machine, with its VRAM at
  `0x22000000`: at the ESP32-C3's `0x20000000` it would hide the ESP32-C6's
  interrupt controller (PLIC) and timer (CLINT), and FreeRTOS would never start.
- **UART receive timeout**: the machine decoded its UARTs as ESP32-C3 UARTs,
  but the ESP32-C6 moved the receive timeout to `UART_TOUT_CONF_SYNC_REG`. The
  timeout interrupt then never fired, and the firmware saw received bytes only
  after 120 had arrived, so most device protocol requests went unanswered.

### Building the patched QEMU

The patch applies to commit `093b0c3` of `esp-develop`. On macOS with
Homebrew, as tested on 2026-12-03 (GnuTLS and FUSE did not compile there, so
they are left out):

```bash
git clone --branch esp-develop https://github.com/espressif/qemu.git espressif-qemu
cd espressif-qemu
git checkout 093b0c343e5457f16ead57d89cf2a75361cf3acf
git apply /path/to/PRG32/tools/qemu/esp32c6-prg32.patch
./configure --target-list=riscv32-softmmu --enable-gcrypt --enable-slirp \
  --enable-sdl --disable-gnutls --disable-fuse --disable-fuse-lseek \
  --disable-strip --disable-user --disable-capstone --disable-vnc \
  --disable-gtk --disable-docs
ninja -C build
```

### Building and running PRG32 on it

Point `PRG32_QEMU` at the patched binary, then add `--chip esp32c6` to the
usual commands. The build goes to `build-qemu-esp32c6/`, next to the ESP32-C3
build in `build-qemu/`, and uses `profiles/sdkconfig.defaults`,
`profiles/sdkconfig.defaults.esp32c6`, and `profiles/sdkconfig.defaults.qemu`.

```bash
export PRG32_QEMU=/path/to/espressif-qemu/build/qemu-system-riscv32
python3 -m prg32 qemu build --chip esp32c6
python3 -m prg32 qemu upload build-qemu-esp32c6/asteroids.prg32 --chip esp32c6
python3 -m prg32 qemu run --chip esp32c6
python3 -m prg32.qemu.smoke_test --chip esp32c6
```

`PRG32_QEMU` also works with the default chip; without it the tooling runs
the `qemu-system-riscv32` on `PATH`. The device protocol, keys, audio, and
monitor use the same ports as on the ESP32-C3 machine; instances live in
`build-qemu-esp32c6/instances/`.

What differs from the ESP32-C3 machine:

| | ESP32-C3 machine | ESP32-C6 machine |
|---|---|---|
| Device protocol | UART0, `127.0.0.1:5555` | The same. QEMU's ESP32-C6 USB Serial/JTAG only transmits, so the QEMU build keeps the protocol on UART0 instead of the board's USB port |
| eFuse image | `build-qemu/qemu_efuse.bin` | None |
| Watchdogs | Turned off (`wdt_disable`) | On, as on a board |
| Panel VRAM | `0x20000000` | `0x22000000` |
| Fail-fast on a real chip | "qemu panel is not available on real hardware" | No check is possible: a real ESP32-C6 stops with a load access fault at the first panel access |
| Ethernet MAC | `0x600CD000`, ESP-IDF's ESP32-C3 values | The same address on interrupt source 0; the top-level `CMakeLists.txt` passes both to `esp_eth`, whose openeth driver has no ESP32-C6 values |

Checked on 2026-12-03: boot to the setup menu, HELLO, upload and run, frames
advancing, and the smoke test
([evidence](../../evidence/qemu-c6-2026-12-03/checks.txt)). Not exercised yet on
this machine: multiplayer over its Ethernet, and the audio player.

There is no QEMU build for the ESP32-P4. The tree builds the P4 board firmware
([ESP32-P4](esp32p4.md)), but QEMU's `esp32p4` machine has no display or I2S
model, so the firmware cannot run there yet ([roadmap](../roadmap/README.md)).

## Running Several Emulators

Each emulator with `--instance` behaves like a separate console:

```bash
python3 -m prg32 qemu run --instance 1 --no-audio
```

| Instance `N` has | Where |
|---|---|
| Its own flash, cartridges, and settings | `build-qemu/instances/N/qemu_flash.bin` (`build-qemu-esp32c6/` with `--chip esp32c6`) |
| Its own multiplayer identity | Created on first boot; the copy's NVS is erased when it is made |
| Its own device protocol port | `5555 + 10 * N` |
| Its own monitor | TCP port `5556 + 10 * N`, instead of the terminal |
| Its own audio port | `4321 + 10 * N` |

The copy is made once, from `build-qemu/qemu_flash.bin`. To give an instance new
firmware, delete its directory, which also gives it a new identity. `--no-audio`
keeps an instance from starting an audio player; its cartridges then run
silently (see [No Audio Player](#qemu-audio-uart-redirection)).

## QEMU Audio (UART Redirection)

Because QEMU lacks native I2S emulation for the ESP32-C3 backend, PRG32 uses a custom **Credit-Based Flow Control** protocol to redirect the 22050Hz PCM audio stream over the virtual UART port (`tcp::4321`) to the host machine.

### Architecture Details

- **Background Player**: `launch_qemu.py` automatically spawns `tools/qemu_audio_player.py` in the background to interface with PyAudio on the host. It includes a process polling loop to gracefully terminate QEMU if the audio player fails to start.
- **Real-Time Pacing (Credit-Based Flow Control)**: QEMU instantly fast-forwards virtual time when the CPU is idle. To prevent audio from generating faster than the host can play it, the firmware's `audio_task` blocks on `uart_read_bytes` after sending each 20ms audio chunk. The Python script plays the audio natively (taking exactly 20ms) and sends a 1-byte `ACK` token back. This turns the host's physical audio hardware clock into the pacing mechanism for the entire QEMU virtual machine, guaranteeing flawless 1.0x real-time synchronization.
- **Audio Frame Clock**: While a cartridge runs, its frames drive the audio
  engine, so a QEMU recording is the same on every run. Frame N (counting from
  0, which runs together with `init`) starts at N x `PRG32_FRAME_MS` (33 ms).
  Every audio call made by `init` or by that frame takes effect at the frame's
  start. After the frame, the audio task renders whole 20 ms buffers up to the
  next frame's start while the cartridge waits, and the waits inside
  `prg32_audio_notes` are rendered the same way. A sound started in frame N
  therefore sounds from buffer floor(N x 33 / 20). `main/main.c` calls
  `prg32_audio_cartridge_start()` before `init`,
  `prg32_audio_cartridge_frame(PRG32_FRAME_MS)` after each frame, and
  `prg32_audio_cartridge_stop()` when no cartridge runs; the rule is declared in
  `components/prg32_audio/include/prg32_audio_frame_clock.h`. With no cartridge
  running, the audio task advances the engine by 20 ms per rendered buffer and
  keeps the buffer period on the emulated clock with `vTaskDelayUntil`; when a
  credit arrives later than the period, the period starts again from then
  instead of rendering buffers back to back. That task holds the lock that
  `prg32_audio_cartridge_start()` takes only while it mixes a buffer, never
  while it waits for the player's credit, so a cartridge starts however late
  the credits come. This applies only to `PRG32_QEMU_AUDIO_REDIRECT`: on the
  ESP32-C6 the I2S DMA paces the audio task and the three calls do nothing.
- **No Audio Player**: With `--no-audio`, or a QEMU started with the audio port
  on `wait=off` and nothing connected, no credit ever arrives. The audio task
  waits 500 ms for the first one (`PRG32_QEMU_AUDIO_HOST_WAIT_MS` in
  `components/prg32_audio/audio.c`), logs `no QEMU audio player: audio is not
  paced`, and stops waiting: cartridges run at their frame rate, silently. A
  player that connects later sends its credits first, and the first one turns
  pacing back on (`QEMU audio player connected`). Before 2026-11-04 the task
  waited forever with that lock held, so every cartridge froze at its first
  frame; see the [2026-11-04 Store check](../cartridge_store/cartridge_store.md#whole-store-check-2026-11-04).
  Because of this wait, replacing the audio task takes up to 500 ms; see
  [one task at a time](../software/audio_track_internals.md#keeping-the-i2s-queue-fed-on-esp32-c6).
- **Network Optimizations**: Sending 1-byte ACKs and 882-byte audio chunks frequently triggers Nagle's Algorithm on modern OS network stacks, causing artificial 200ms batching delays. The `nodelay` flag is applied to QEMU's `-serial` arguments and `socket.TCP_NODELAY` is used in the Python listener to ensure instant transmission and zero network-induced stutter.
- **Linux ALSA/PulseAudio Compatibility**: The PyAudio stream uses a 10-credit (200ms) jitter buffer and pipelined credit generation to prevent PulseAudio from starving during OS scheduling spikes, resolving pitch-shifting and distortion on Linux backends. Furthermore, `OSError` underflow exceptions are caught and suppressed to prevent random crashes on Linux, ensuring QEMU is never starved of flow-control credits.

## Input and Controls

QEMU disables physical GPIO buttons and enables a small UART keyboard
mapper for player 1 input. Cartridge sound goes through the audio mixer and
reaches the host as PCM on the UART audio path.

> [!IMPORTANT]
> UART 0 is a TCP endpoint on port 5555 so the framed protocol and keyboard
> input share one self-synchronizing stream. Test automation may send the key
> bytes documented below through that endpoint when no SDK request is active.

| PRG32 Input | QEMU Key(s) |
| --- | --- |
| D-Pad (Up, Down, Left, Right) | Arrow keys or `W`, `S`, `A`, `D` |
| SELECT | `Enter` or `Space` |
| A button | `H` or `Z` |
| B button | `J`, `X`, `Backspace`, or `Esc` |
| C button | `K` or `C` |
| D button | `L` or `V` |
| L bumper | `Q` |
| R bumper | `E` |

A USB keyboard on the ESP32-P4 `p4devkit1_ili9341` board presses the same keys
([USB keyboards and mice](../hardware/usb_keyboard_mouse.md#keyboard)).

**Typed characters**: the same bytes are also characters for
[`prg32_read_key()`](../software/abi.md#typed-keys) (ABI 1.16). Printable
ASCII is passed as it is, Return as `PRG32_KEY_ENTER` (a `\r\n` pair counts
once), Delete (0x7f) and Ctrl-H as `PRG32_KEY_BACKSPACE`, Tab as itself, and
a lone Escape as `PRG32_KEY_ESCAPE` once its 40 ms wait shows it does not start
an arrow key. Arrow keys type nothing. The emulator has no mouse:
`prg32_read_mouse()` returns 0. Both are checked by
[`evidence/read-key-2026-12-05`](../../evidence/read-key-2026-12-05/checks.txt).
`python3 -m prg32 qemu type "text"` types characters through the framed
protocol instead, without pressing buttons
([TYPE](../software/usb_protocol.md#type-messages)).
`python3 -m prg32 qemu input-trace` plays a scripted sequence of key presses
and typed text and compares what a cartridge read with the expected trace
([Input Trace](../software/input_trace.md)).

**Key commands**: `python3 -m prg32 qemu key UP A` presses the same buttons as
the keyboard through the framed protocol, including START; see
[Key messages](../software/usb_protocol.md#key-messages). Prefer it in test
automation: unlike raw key bytes it has a reply, a chosen hold time, chords,
and the same behavior on hardware.

**Diagnostic Input Injection**:
Framework code can call `prg32_diag_set_input_state()` to inject player-1 inputs in QEMU-oriented tests. 

**Multiplayer API**:
QEMU plays real network multiplayer against a real server, over emulated Ethernet instead of Wi-Fi, with the same firmware code as the board. See [Multiplayer protocol](../software/multiplayer_protocol.md). A deterministic test can set `CONFIG_PRG32_MULTIPLAYER_OFFLINE_STUB`: join then succeeds locally with no peers, and `prg32_multiplayer_available()` returns false, because that is not real multiplayer.

## Recording cartridge previews

`tools/capture_cartridge_previews.py` creates the checked-in 30-second MP4s
from actual cartridge execution. On macOS it continuously records the QEMU SDL window,
crops away the window chrome and firmware status bands to retain only the
320×200 game playfield, records the real 22050 Hz UART PCM stream, and injects
documented gameplay controls through the QEMU UART keyboard mapper.

```bash
source "$HOME/esp-idf/export.sh"
python3 -m prg32 qemu build
python3 tools/capture_cartridge_previews.py
```

The script requires macOS `screencapture`, Swift/CoreGraphics, and FFmpeg
(either `imageio-ffmpeg` or an explicit `--ffmpeg PATH`). The native window
recorder avoids per-frame screenshot processes, leaving QEMU enough CPU to
advance animation and its credit-paced audio clock in real time. If screen
recording delays that clock by more than 250 ms, the tool deterministically
replays the same cartridge and input sequence with SDL active but without the
screen recorder, then uses that complete real PCM stream. It never substitutes
or time-stretches generated audio.


## Troubleshooting

Please refer to the [Troubleshooting Guide](troubleshooting.md#qemu-emulator-issues) for solutions to common QEMU issues.

## References

- [ESP-IDF QEMU Emulator for ESP32-C3][esp-idf-qemu]
- [Espressif QEMU source (`esp-develop`)](https://github.com/espressif/qemu/tree/esp-develop), including the virtual RGB panel in `hw/display/esp_rgb.c`
- [IDF Component Manager manifest reference][idf-component-manifest]

[esp-idf-qemu]: https://docs.espressif.com/projects/esp-idf/en/latest/esp32c3/api-guides/tools/qemu.html
[idf-component-manifest]: https://docs.espressif.com/projects/idf-component-manager/en/latest/reference/manifest_file.html
