# ESP-IDF Firmware Configuration

The PRG32 framework uses the standard ESP-IDF build system. If you are a framework developer or need to tweak the core firmware settings, you can configure framework features (such as audio modes, console output, and Wi-Fi options) using the `menuconfig` tool.

To open the interactive configuration menu, run:
```bash
idf.py menuconfig
```

When you save changes in `menuconfig`, they are stored in the `sdkconfig` file located at the root of the project.

- **`sdkconfig`**: Contains the active build configuration. This file is dynamically generated in the project root and target build directory (`build-esp32c6/sdkconfig` or `build-qemu/sdkconfig`). It is ignored by version control.
- **`profiles/sdkconfig.defaults`**: Contains the permanent default configurations for the repository. These defaults act as a baseline whenever a new `sdkconfig` file is generated (for example, after a fresh Git clone, or if you delete your local `sdkconfig` and run a build).
    - If you want a change (e.g., changing the fallback default audio mode) to be applied universally to all new builds, you must manually copy the relevant setting from your local `sdkconfig` into `profiles/sdkconfig.defaults`.
- **`profiles/sdkconfig.defaults.qemu`**: Contains the default configuration overrides specifically for QEMU emulator builds.
- **`profiles/sdkconfig.defaults.local`**: Contains developer-specific local overrides (e.g., Wi-Fi credentials, debugging flags, or local pin profile selections) that are ignored by version control. Local configurations always prevail over base repository and target defaults.
- **`profiles/sdkconfig.pins.*`**: Hardware pin configuration profiles (e.g. `profiles/sdkconfig.pins.breadboard1`, `profiles/sdkconfig.pins.breadboard2`). GPIO pins are decoupled from hardcoded Kconfig defaults and must be provided via an explicit pin profile (see [PRG32 Profiles](profiles.md#hardware-pin-profiles)).

### Configuration Precedence & Local Overrides

PRG32 supports developer-specific settings via `profiles/sdkconfig.defaults.local`. To ensure local changes always take effect without being overridden by base repository defaults, configuration files are evaluated in the following order of precedence (later files take precedence over earlier ones):

1. Base defaults: `profiles/sdkconfig.defaults`
2. Target defaults: `profiles/sdkconfig.defaults.esp32c6` or `profiles/sdkconfig.defaults.qemu`
3. Hardware pin profile: `profiles/sdkconfig.pins.<profile>` (if selected)
4. Local overrides: `profiles/sdkconfig.defaults.local` (**always prevails**)

To prevent stale cached settings in `sdkconfig` from interfering with local overrides, PRG32 firmware build operations (`python3 -m prg32 esp32c6 build`, `python3 -m prg32 qemu build`, `python3 -m prg32 esp32c6 prepare-firmware`) and reset commands (`python3 -m prg32 esp32c6 reset`) automatically erase `./sdkconfig` and the target-specific sdkconfig (`build-esp32c6/sdkconfig`, `build-qemu/sdkconfig`, or `build-qemu-esp32c6/sdkconfig` with `--chip esp32c6`) prior to building.

If you have manually tweaked settings via `idf.py menuconfig` and wish to preserve your current `sdkconfig` without having it erased on build or reset, pass the `-k` / `--keep-sdkconfig` (or `--no-erase-sdkconfig`) option:
```bash
# Build while preserving existing manual sdkconfig adjustments
python3 -m prg32 esp32c6 build --keep-sdkconfig --skip-target
```

### Hardware Pin Profile Selection in Menuconfig

Under `Component config` -> `PRG32 Framework` -> `PRG32 Board Configuration`:
- **Hardware Pin Profile**: A dropdown choice menu that lets you choose the pin configuration:
  - `None (no default - build halts)`: **(Default)** Leaves pin assignments unconfigured (`-1`). Building physical firmware without selecting a profile will crash/halt the build with a descriptive error.
  - `breadboard1 (First Breadboard)`: Designates the reference breadboard pin profile. The GPIO numbers are defined in `profiles/sdkconfig.pins.breadboard1` and merged during the build (pin fields in menuconfig remain `-1` and are overridden by the profile).
  - `breadboard2 (Second Breadboard with Analog Joystick)`: Designates the second breadboard pin profile with analog thumbstick on GPIO0/1 and updated display wiring in `profiles/sdkconfig.pins.breadboard2`.
  - `pcb1 (Soldered PCB, DOWN on GPIO13)`: Designates the soldered PCB pin profile in `profiles/sdkconfig.pins.pcb1` (see [PCB 1](../hardware/profiles/pcb1.md)).
  - `prg32-pad (Soldered PRG32-pad handheld, breadboard2 ABI)`: Designates the PRG32-pad handheld PCB profile in `profiles/sdkconfig.pins.prg32-pad` (see [PRG32-pad](../hardware/profiles/prg32-pad.md)).
  - `p4devkit1_ili9341 (ESP32-P4 DEV-KIT, ILI9341 and analog joystick)`: Shown only for the ESP32-P4 target; the DEV-KIT profile in `profiles/sdkconfig.pins.p4devkit1_ili9341` (see [P4 DEV-KIT 1, ILI9341](../hardware/profiles/p4devkit1_ili9341.md)).
  - `p4devkit1_lt8912b (ESP32-P4 DEV-KIT, HDMI through an LT8912B, USB keyboard; desktop mode)`: Shown only for the ESP32-P4 target; the profile in `profiles/sdkconfig.pins.p4devkit1_lt8912b` (see [P4 DEV-KIT 1, LT8912B HDMI](../hardware/profiles/p4devkit1_lt8912b.md)).
  - `p4pc_olimex_hdmi (Olimex ESP32-P4-PC, onboard LT8912B HDMI, USB keyboard)`: Shown only for the ESP32-P4 target; the profile in `profiles/sdkconfig.pins.p4pc_olimex_hdmi` (see [Olimex ESP32-P4-PC, HDMI](../hardware/profiles/p4pc_olimex_hdmi.md)).
  - `Custom Profile (configure pins manually in menuconfig)`: If and only if Custom profile is activated, the build uses the GPIO pin numbers configured manually in `menuconfig` and saved in `sdkconfig`. No external profile file is appended.

### L and R Bumper Buttons

`Enable L and R bumper buttons` (`CONFIG_PRG32_ENABLE_LR_BUTTONS`) is off by
default. Only when it is on does menuconfig show the
`L (left bumper) Button GPIO` and `R (right bumper) Button GPIO` fields, and
only then does the firmware read those GPIOs. When it is off,
`PRG32_BTN_L` and `PRG32_BTN_R` never come from local buttons (QEMU keys and
remote KEY messages can still press them). Each pin profile sets it:

| Profile | `CONFIG_PRG32_ENABLE_LR_BUTTONS` |
|---|---|
| `breadboard1` | `n` |
| `breadboard2` | `y` (L on GPIO21, R on GPIO22) |
| `pcb1` | `n` |
| `prg32-pad` | `y` (L on GPIO21, R on GPIO22) |
| `p4devkit1_ili9341` | `n` |
| `p4devkit1_lt8912b` | `n` |
| `p4pc_olimex_hdmi` | `n` |

A custom board with bumpers turns the option on and sets both GPIOs, in
menuconfig or in its profile file.

You can also view available pin profiles from the CLI using:
```bash
python3 -m prg32 esp32c6 pins
```

### Ethernet

The **PRG32 > Ethernet** menu starts wired Ethernet on boards that have it
(the ESP32-P4 `p4devkit1_ili9341` profile). The options and pins are described in
[Network Setup](network.md#ethernet).

## Runtime Configuration (NVS)

The audio output device of a pin profile can be replaced at build time
without menuconfig: `--audio uda1334` on `esp32c6 build|flash|reset` and
`esp32p4 build|flash` adds `profiles/sdkconfig.audio.uda1334` after the pin
profile ([UDA1334A stereo DAC](../hardware/audio.md#uda1334a-stereo-dac)).

While `menuconfig` and `profiles/sdkconfig.defaults` provide the baseline compile-time configuration, the PRG32 framework also allows certain system settings (such as master volume, audio output modes, or the [multiplayer server](network.md#multiplayer-server-address), key `mp_url`) to be configured dynamically by the user via the on-device Setup Menu.

These user preferences are stored in the ESP32-C6's Non-Volatile Storage (NVS) under the `prg32` namespace. At boot time, any valid setting found in NVS will take precedence and dynamically override the compile-time default. If you wipe the NVS flash or if a setting is unconfigured, the system automatically falls back to your `profiles/sdkconfig.defaults` values.
