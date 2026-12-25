# Troubleshooting

Here are common issues and solutions when working with the PRG32 framework.

## Toolchain and Environment Issues

- **`idf.py: command not found`**: ESP-IDF is not sourced. Run `. $HOME/esp-idf/export.sh`.
- **`riscv32-esp-elf-gcc` missing**: ESP-IDF toolchain not installed/sourced. Re-run `./install.sh esp32c3,esp32c6` and source the ESP-IDF export script.
- **Error: `qemu-system-riscv32` is missing**: Install the QEMU tool and reactivate ESP-IDF:
  ```bash
  python $IDF_PATH/tools/idf_tools.py install qemu-riscv32
  . $IDF_PATH/export.sh
  ```
- **A cartridge check fails on GitHub Actions with `may be used uninitialized`, but passes on your computer**: The checks build with `-O2 -Werror`, and this warning depends on the compiler. CI uses GCC 13 from `espressif/idf:v5.5.6`, while `cc` on macOS is Clang, which does not report it. If the variable is only read after a flag says it was set, as with `leader` in `cartridges/poingwall/poingwall.c`, initialize it at its declaration. To run a check with CI's compiler:
  ```bash
  docker run --rm -v "$PWD:/project" -w /project espressif/idf:v5.5.6 cartridges/poingwall/tests/run.sh
  ```
- **The host smoke test fails on GitHub Actions in `test_golden_vectors`, but passes on your computer**: the golden harnesses compile firmware sources with `-std=c11 -Werror` on Linux GCC and glibc, which report what macOS Clang does not: a POSIX function such as `strnlen` that `-std=c11` hides (write a bounded loop, as `prg32_cart.c` does), `-Wsign-compare` on a `?:` mixing signed and unsigned operands, and `-Wformat-truncation`. A vector that differs only on Linux points at undefined behaviour, such as a read past an array: run the harnesses under AddressSanitizer. To run the job with CI's compiler and C library:
  ```bash
  docker run --rm -v "$PWD:/w" -w /w python:3.11 bash -c 'git config --global --add safe.directory /w; pip install -q pytest pyserial; python3 -m prg32.esp32c6.ci_smoke_test'
  ```
- **The ESP32-P4 build stops with `Environment variable "CONFIG" is not set`**: `idf-component-manager` is older than 2.4; see [ESP32-P4: Build](esp32p4.md#build).

## Hardware and Flashing Issues

- **Serial port not detected**: If the serial port is not detected, pass it explicitly. Add `-p COMx` on Windows, `-p /dev/ttyACM0` on Linux, or `-p /dev/cu.usbmodemXXXX` on macOS when using raw `idf.py` commands. `python3 -m prg32 esp32c6 ports` names the port of a board connected through its connector labelled USB.
- **`no ESP32-C6 found on a native USB port`**: `upload`, `run`, `key`, and the
  `wifi-*` commands, and `performance`, look for the board by its native USB ID when `--port` is
  left out ([tooling](tooling.md#upload--run-cartridges)). Check, in order:
  1. the cable is in the connector labelled USB, not UART; the UART bridge
     appears in `esp32c6 ports` under "Other serial ports" and cannot receive
     cartridges;
  2. the cable carries data: if `esp32c6 ports` lists nothing new when the
     board is plugged in, try another cable;
  3. no serial monitor or other program holds the port;
  4. the firmware does not use the `pcb1` profile, which takes GPIO13 (USB D+)
     for P1 DOWN;
  5. on Linux, `groups` lists `dialout` (or `uucp` on Arch-based systems); see
     the Linux notes in the [README](../../README.md#install--setup);
  6. on Windows, the board appears in Device Manager under *Ports (COM & LPT)*
     as *USB Serial Device*. Windows 10 and 11 need no driver for it; under
     *Other devices* or with a warning sign, reconnect the cable or try another
     USB socket.
- **`ESP32-C6 boards are connected; choose one with --port`**: the SDK never
  guesses between boards, because an upload overwrites a cartridge slot. Pass
  one of the listed ports with `--port`. Unplug a board to see which name
  disappears from `python3 -m prg32 esp32c6 ports`.
- **Physical board flashes fail, crash, or show a black display**: You likely compiled the firmware for QEMU (`ESP32-C3`) instead of the physical board (`ESP32-C6`). Rebuild and flash the physical board using the Python tooling:
  ```bash
  python3 -m prg32 esp32c6 build && python3 -m prg32 esp32c6 flash
  ```
  *(The monitor should log `prg32_lcd` with the configured ILI9341 pins if successful.)*
- **About 60 ms pass between `draw()` and the next `update()`**: the firmware waited for the LCD transfer there. Flash firmware from 2026-12-25 or later; what is left of the gap, and why a game that changes every row stays slower than 30 frames per second, is under [frame time](../software/display_presentation.md#frame-time).
- **The onboard RGB LED flashes green or white while the display updates (`pcb1`)**: This is expected. The profile puts LCD D/C on GPIO8, which the ESP32-C6-DevKitC-1 also wires to its WS2812 data input, so display traffic can resemble LED data. The firmware flashes cyan during boot and latches an off frame after display updates, but it cannot independently control both devices on one wire (see [RGB LED](../hardware/rgb_led.md#shared-boot-indication)). The soldered board cannot move the pin. On `breadboard1` and `breadboard2` LCD D/C is on GPIO10 and the LED stays dark.
- **The serial log repeats `rmt: rmt_tx_wait_all_done(612): flush timeout`**: Firmware from 2026-10-26 until the fix of 2026-10-31 logged this twice for every display update on `breadboard1` (then named `prototype1`), because the LED code gave the RMT driver a wait that rounded down to zero. The LED and the display still worked. Rebuild and flash current firmware; the cost is recorded under [RGB LED](../hardware/rgb_led.md#cost-of-the-off-frame).

- **The analog joystick (`breadboard2`) stops responding after a cartridge upload, a Store download, or a saved setting, while the buttons keep working**: the firmware predates the switch to ADC one-shot sampling; its continuous DMA sampling stopped at the first flash write (see [sampling backend](../hardware/joystick.md#mechanical--electrical-operation-1)). Rebuild and flash the current firmware. A reset restores the stick until the next flash write.

- **Analog axes drift at rest, do not reach ±127, or change after a reboot (`breadboard2`)**: the stick has no saved calibration, so the rest position is measured at each boot. Run **SETUP → JOYSTICK CALIBRATION** once ([joystick calibration](../hardware/joystick.md#joystick-calibration)); the boot log then reports `(saved calibration)`.

## QEMU Emulator Issues

- **QEMU build fails with `fatal error: <header>.h: No such file or directory` while the ESP32-C6 build succeeds**: The header's ESP-IDF component is missing from `PRG32_PRIV_REQUIRES` in `components/prg32/CMakeLists.txt` and is only reachable transitively on ESP32-C6. See [explicit component requirements](qemu.md#how-it-works).
- **The firmware stops at the first frame and the task watchdog fires in `prg32_qemu_rgb_panel_update`**: QEMU was started without a display (`-display none`). The virtual panel copies a frame only when its display refreshes; start it with `-display sdl`, as `prg32 qemu run` does. See [virtual RGB panel](qemu.md#how-it-works).
- **`--chip esp32c6`: `qemu-system-riscv32: unsupported machine type`, or the protocol answers only every other request**: `PRG32_QEMU` does not point at a QEMU built with `tools/qemu/esp32c6-prg32.patch`. See [ESP32-C6 machine](qemu.md#esp32-c6-machine).
- **The smoke test says the QEMU release is older than `esp-develop-9.2.2-20260417`, or QEMU stops at random (no HELLO, a protocol request left unanswered, a frozen console)**: The QEMU on `PATH` is an older release, such as the one ESP-IDF v5.4 installs, and loses interrupts. Install the QEMU of ESP-IDF v5.5.6 (`python $IDF_PATH/tools/idf_tools.py install qemu-riscv32`), or another release from `esp-develop-9.2.2-20260417` on and set `PRG32_QEMU`; see [QEMU release](qemu.md#2-qemu-release).
- **Virtual screen window does not appear**: Ensure that host SDL2 libraries are properly installed (see the main `README.md`). If you are bypassing the Python tooling and running `idf.py qemu` manually, check that the `--graphics monitor` flag is included in your command.
- **QEMU runs but the game does not move**: Ensure the QEMU monitor terminal window has focus, *not* the graphical QEMU screen. The terminal captures input via the UART console. Use arrow keys or `W`/`A`/`S`/`D` for joystick 1, `Enter`/`Space` for SELECT, `J`/`Z` for A, and `K`/`X` for B.

## PlatformIO Issues

- **PlatformIO Monitor shows only ROM boot text or only its header**: The firmware was probably built with an older generated `sdkconfig.prg32-esp32c6`, or the USB monitor missed secondary-console output during reset. Delete that generated file once, rebuild, upload, open Monitor again, and press RESET/EN on the board. A healthy app boot logs `PRG32 boot: app_main entered` and the configured `prg32_lcd` pins.
- **PlatformIO says it cannot exclusively lock `/dev/cu.usbmodem...`**: Close every other Serial Monitor, ESP-IDF Monitor, Arduino Serial Monitor, and terminal using that port, then start only one PlatformIO Monitor.

## Cartridge and Partition Issues

- **Cartridge upload fails**: The emulator flash image might be missing, or the cartridge is too large. Run QEMU once to generate `build-qemu/qemu_flash.bin`, then rerun your upload command.
- **Partition mismatch errors**: Run `python3 -m prg32 doctor` and verify `profiles/partitions_prg32.csv` plus the selected cartridge slot.
- **A staged cartridge opens setup instead of starting**: Check that
  `PRG32_BOOT_SETUP_MODE` is `0` in `idf.py menuconfig` (under PRG32 Firmware Features), rebuild the firmware,
  and inspect the serial line `prg32_init: cartridge autoload failed`. A
  Store-ready package should load without copying its metadata or artwork into
  temporary RAM; an out-of-memory error here indicates an older firmware build.
- **A cartridge written directly to `cart0` over browser USB opens setup**: ROM
  flashing replaces the slot bytes but cannot update the firmware's saved
  default-slot setting. When more than one valid slot exists and no default is
  saved, choose `cart0` in setup and use the default-cartridge command. With
  only one valid cartridge installed, firmware autoloads it.
- **The console restarts whenever a USB tool connects**: the tool changes DTR
  and RTS one after the other, which the ESP32-C6 USB Serial/JTAG treats as a
  reset request. The PRG32 SDK leaves both lines as the operating system sets
  them; other tools must do the same or change both lines in one call. See
  [modem-control lines](../software/usb_protocol.md#modem-control-lines).
- **The USB upload screen stays visible after the host stopped**: firmware
  cancels an upload that receives no frame for 10 seconds, shows
  `UPLOAD TIMED OUT`, erases the incomplete slot and returns to setup. If the
  screen persists longer, the firmware predates the October 2026 protocol
  revision; flash the current firmware once with the ROM flasher.
- **`PRG32 device did not answer protocol request 1`**: another program holds
  the serial port (close monitors), the cable is charge-only, or the board runs
  firmware without the device protocol. Native USB uploads use the ESP32-C6
  connector labelled USB, not the UART bridge connector.
