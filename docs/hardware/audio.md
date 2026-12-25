# PRG32 Audio Hardware & Configuration

PRG32 uses native ESP-IDF I2S digital audio output connected to external MAX98357A Class-D digital-to-analog converter (DAC) and amplifier breakouts to produce sound. An external [UDA1334A stereo DAC](#uda1334a-stereo-dac) with a line output can take their place on the same I2S pins of any ESP32-C6 or ESP32-P4 profile that defines them.

> [!IMPORTANT]
> **Single Source of Truth for Pin Setups**:
> This component guide describes the audio hardware architecture, signal protocols, and circuit wiring. **Physical GPIO pin numbers are never defined here**.
> All physical pinout tables and wiring assignments are maintained exclusively in the [**Hardware Profiles**](profiles/README.md) directory.

---

## Architecture & Overview

PRG32 features an 8-voice procedural synthesizer (SID-style oscillators with ADSR envelopes, noise generator, and multi-mode filters) running at a sample rate of 22,050 Hz with 16-bit PCM resolution. The digital audio stream is piped via the ESP32-C6 hardware I2S peripheral directly to one or two MAX98357A amplifier breakouts driving passive speakers.

- **Audio Protocol**: I2S (Inter-IC Sound) with Philips standard alignment.
- **Sampling Rate**: 22,050 Hz, 16-bit stereo/mono PCM.
- **DAC / Amplifier**: Maxim Integrated MAX98357A mono Class-D amplifier with integrated DAC.
- **Speaker**: Passive 4–8 Ω speaker, 1–3 W (3 W recommended for optimal dynamic range and headroom).

---

## Wiring & Signal Connections

The I2S interface uses three primary digital signals shared across amplifiers:
- **BCLK**: Bit Clock (continuous serial clock for bit timing).
- **LRC / WS**: Left-Right Clock / Word Select (toggles between left and right channels).
- **DIN**: Serial Data Input (transmits the serialized 16-bit PCM audio samples).
- **SD / MODE**: Optional shutdown and channel-selection pin.

For the exact physical GPIO pin assignments on your board, consult the active profile in [Hardware Profiles](profiles/README.md).

### Mono Audio Configuration

In the reference classroom mono build, one MAX98357A breakout drives a single speaker. PRG32 generates audio into duplicated left/right I2S time slots, so a mono breakout will output the full audio signal whether it selects the left slot, right slot, or an average of both.

| Signal Line | MAX98357A Pin | Role / Connection |
|---|---|---|
| **Power** | `VIN` | Connect to 5V rail (or 3.3V; 5V gives maximum 3 W output headroom) |
| **Ground** | `GND` | Common ground rail |
| **Bit Clock** | `BCLK` | Connect to ESP32-C6 I2S BCLK (defined in [Hardware Profiles](profiles/README.md)) |
| **Word Select** | `LRC / WS` | Connect to ESP32-C6 I2S LRC/WS (defined in [Hardware Profiles](profiles/README.md)) |
| **Serial Data** | `DIN` | Connect to ESP32-C6 I2S DIN (defined in [Hardware Profiles](profiles/README.md)) |
| **Mode / Mute** | `SD / MODE` | Leave unconnected for default enabled state (or connect optional shutdown line) |

> [!NOTE]
> On standard Adafruit-style breakouts, leaving `SD / MODE` unconnected defaults to an internal pull-up setting the channel to Left+Right average or Left channel. Do **not** pull `SD` to GND, as any voltage below 0.16 V puts the amplifier into low-power shutdown (mute).

### Stereo Audio Configuration

Stereo audio uses two MAX98357A breakouts sharing the exact same I2S clock and data lines (`BCLK`, `LRC`, and `DIN`). The amplifier channel assignment is configured exclusively by setting the DC bias voltage on the `SD / MODE` pin:

| Signal Line | Left MAX98357A | Right MAX98357A | Notes |
|---|---|---|---|
| **Power** | `VIN` | `VIN` | Shared 5V power bus |
| **Ground** | `GND` | `GND` | Common ground bus |
| **Bit Clock** | `BCLK` | `BCLK` | Shared I2S Bit Clock from MCU |
| **Word Select** | `LRC / WS` | `LRC / WS` | Shared I2S Word Select from MCU |
| **Serial Data** | `DIN` | `DIN` | Shared I2S Serial Data from MCU |
| **Channel Mode** | Tied to `VIN` (> 1.4 V) | 390 kΩ resistor to `VIN` | Left module selects Left channel; right selects Right channel |

#### Channel Mode Voltage Thresholds (`SD / MODE`)

By controlling the voltage applied to `SD / MODE`, the internal state machine determines which stereo audio slot to decode:

| Voltage Range on SD Pin | Mode / Decoded Channel |
|---|---|
| `< 0.16 V` (Tied to GND) | **Shutdown (Mute)** — amplifier is powered down |
| `0.16 V – 0.77 V` | **Left + Right Average** |
| `0.77 V – 1.40 V` | **Right Channel Only** |
| `> 1.40 V` (Tied to VIN) | **Left Channel Only** |

To set the right amplifier module to Right Channel Only when powered from 5V:
- Connect a **390 kΩ (±5%) through-hole axial resistor** between `VIN` (5V) and `SD / MODE` on the right breakout.
- An internal 100 kΩ pull-down resistor inside the MAX98357A forms a voltage divider with the 390 kΩ resistor, producing approximately `5V * (100k / 490k) ≈ 1.02 V`, landing safely within the 0.77 V – 1.4 V window.
- For PCB designs, use a 1206 surface-mount 390 kΩ footprint (see [PCB Reference](pcb/README.md)).

---

## UDA1334A Stereo DAC

The NXP UDA1334A is a two-channel I2S DAC with a line-level output, sold on
breakouts such as the Adafruit I2S Stereo Decoder (product 3678), which adds a
3.3 V regulator and a 3.5 mm stereo jack. One board plays both stereo
channels. It is not an amplifier: drive powered speakers, an amplifier input,
or headphones from it, never a passive speaker.

**Selecting it.** The DAC is an **Audio output device** choice
(`CONFIG_PRG32_AUDIO_UDA1334`, in `PRG32 Audio`), offered on every target.
Each profile with I2S header pins has a `_uda1334a` variant that selects the
DAC and stereo mode on those pins
([profile IDs](../usage/profiles.md#profile-ids)):

```bash
python3 -m prg32 esp32c6 build -p prg32_breadboard1_esp32c6devkit_ili9341_uda1334a
python3 -m prg32 esp32p4 build -p waveshare_none_esp32p4devkit_ili9341_uda1334a
```

The build option `--audio uda1334` still works and picks the same variant
(`-p breadboard1 --audio uda1334` builds the first line). Only a profile of
your own whose name is not an ID gets the fragment
[`profiles/sdkconfig.audio.uda1334`](../../profiles/sdkconfig.audio.uda1334)
instead. Pass the same `--audio`, or the same ID, to `flash` (and `reset` on
the ESP32-C6). Changing the device changes the sdkconfig, so build in full,
without `-s -k`. A profile that leaves an I2S header pin at `-1`
(`olimex_none_esp32p4pc_lt8912b_es8311`) has no variant, and `--audio
uda1334` with it is refused. The GPIOs of each profile are in its
[profile page](profiles/README.md).

**Signals.** The firmware sends the same 16-bit Philips I2S stream as to a
MAX98357A, on the profile's `CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO`,
`CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO`, and `CONFIG_PRG32_AUDIO_I2S_DATA_GPIO`:

| Breakout pin | Connection |
|---|---|
| `VIN`, `GND` | 3.3 V or 5 V and ground; the breakout's regulator makes 3.3 V, and its logic inputs accept 3.3 V |
| `BCLK`, `WSEL`, `DIN` | The profile's I2S bit clock, word select, and data GPIOs |
| `MUTE` | High mutes (UDA1334ATS data sheet, table 6). Tie it to GND, or wire a GPIO and set `CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO` |
| `SCLK` | Unconnected: PRG32 sends no MCLK |
| `PLL`, `SF0`, `SF1`, `DEEM` | Unconnected, at the breakout's defaults: audio mode, I2S format, de-emphasis off |
| Left/right outputs, jack | Line level, for a load of 3 kΩ or more (data sheet, DC characteristics); headphones play but may distort |

The SD/shutdown GPIO (`CONFIG_PRG32_AUDIO_I2S_SD_GPIO`) is the MAX98357A's
active-high enable; driven high it would mute a UDA1334A, so the firmware does
not drive it with this device.

### Wiring the breakout

These steps are for the Adafruit breakout (product 3678). Take the GPIOs from
your profile's [page](profiles/README.md); the last column shows the ESP32-P4
DEV-KIT profiles as an example.

| Breakout pin | Board signal | ESP32-P4 DEV-KIT |
|---|---|---|
| `VIN` | 3.3 V | `3V3` |
| `GND` | Ground | `GND` |
| `WSEL` | `CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO` | GPIO27 |
| `DIN` | `CONFIG_PRG32_AUDIO_I2S_DATA_GPIO` | GPIO32 |
| `BCLK` | `CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO` | GPIO20 |
| `MUTE` | Ground, or `CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO` if set | `GND` (a second wire) |

1. Unplug the board before wiring.
2. Make the six connections by the labels printed on both boards, not by
   counting header positions. Keep the `WSEL`, `DIN`, and `BCLK` wires short.
3. Leave `SCLK`, `PLL`, `SF0`, `SF1`, `DEEM`, and `3VO` unconnected. `3VO` is
   the output of the breakout's regulator: never feed power into it.
4. Plug powered speakers or an amplifier into the 3.5 mm jack, with the volume
   low.
5. Flash a `_uda1334a` profile, then run a cartridge that plays sound, such as
   `bachdemo`, or `audiotest` to check left against right.

If there is no sound:

- Check that the HELLO [`profile`](../software/usb_protocol.md#hello-response)
  ends in `_uda1334a`; another profile sends its audio to another device.
- Check that `MUTE` is at GND.
- Check that `WSEL` and `BCLK` are not swapped, and that the grounds are joined.

The boot line `UDA1334A ready` only says that the firmware's I2S output
started. The DAC has no way to answer, so the line also appears with nothing
wired.

### Clock, mute, and channels

**Clock and sample rate.** In audio mode the DAC's PLL regenerates its system
clock from WS, for sample rates of 16 to 50 kHz (data sheet, table 1), so no
MCLK is needed. That covers the ESP32-C6's 22050 Hz and the ESP32-P4's
48000 Hz; the firmware refuses to start the I2S output at a rate outside that
range and reports `UDA1334A needs 16000-50000 Hz` as the audio error. The bit
clock is 32 x the rate (two 16-bit slots), within the DAC's limit of 64 x.

**Mute line.** With `CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO` set, the firmware
holds MUTE high while it sets the I2S channel up, drives it low once BCLK and
WS run so the PLL can lock, and drives it high again before it stops the
clocks, so the DAC soft-mutes instead of losing its clock in mid-sound
(`components/prg32_audio/audio_uda1334.c`).

**Mono and stereo.** The fragment selects `CONFIG_PRG32_AUDIO_MODE_STEREO`,
so the engine's pan reaches the two outputs. A mono build plays the same
sample on both.

**Status.** Built for both chips on 2026-12-16
([evidence](../../evidence/uda1334-2026-12-16/checks.txt)). On 2026-12-24 the
ESP32-P4 DEV-KIT booted `waveshare_none_esp32p4devkit_lt8912b_uda1334a` and
started the I2S output at 48 kHz
([evidence](../../evidence/uda1334-p4-board-2026-12-24/checks.txt)). On 2026-12-25
the user listened to it on that board and reported good sound
([evidence](../../evidence/frame-gap-2026-12-25/board-p4-hdmi.txt)). It has
not yet been heard on an ESP32-C6.

---

## Passive Buzzer

The firmware contains legacy support for a passive square-wave buzzer. In all modern PRG32 hardware configurations, buzzer support is disabled (`CONFIG_PRG32_PIN_BUZZER = -1`). All synthesized notes, sound effects, and musical tracker events are routed exclusively through the I2S DAC pipeline.

---

## Safety and Power Notes

**A noisy `pcb1` board (2026-12-05).** On one PCB with two MAX98357A
amplifiers, music played with a loud buzz and only one of the two speakers
worked, while the boot chime and a single steady tone sounded clean. The
firmware was not the cause: the same samples, saved to a WAV file, play clean
on a computer; the board counted no underrun; firmware back to 2026-11-15
sounds the same; and scaling the output down to 28 % did not remove the buzz.
When a board sounds like this, check the amplifiers' 5 V supply and ground,
each amplifier's SD/MODE channel selection, and the speaker leads before
changing the firmware. A second `pcb1` board with the same firmware and
cartridge also plays through only one speaker, with a steady hiss or hum
under the music; the user reports an issue in the board's stereo
configuration, so check the two amplifiers' channel selection first
([evidence](../../evidence/listening-2026-12-05/checks.txt)).

1. **Speaker Connections Only**: Never connect MAX98357A outputs to headphones, auxiliary jacks, or line inputs of an external amplifier. The MAX98357A uses bridge-tied load (BTL) Class-D outputs where neither speaker terminal is ground. Connecting speaker `-` to ground or line-in will damage the amplifier and host device.
2. **Wire Lengths**: Keep breadboard jumper wires between the ESP32-C6 and the amplifier under 10 cm (4 inches) to minimize high-speed SPI/I2S EMI and ground bounce.
3. **Power Rails**:
   - Power the MAX98357A from the breadboard's lower red 5V bus (`VBUS`).
   - Solderless breadboards should bridge upper and lower ground rails with a heavy gauge jumper so the MCU and audio circuits share an identical ground potential.
4. **Current Capacity**: When driving two 4 Ω speakers at high volume, peak audio currents can exceed 1 A. Ensure the host computer USB port or dedicated USB-C power supply can deliver at least 1.5 A continuous current.

---

## Software Configuration

Audio pin assignments are decoupled from Kconfig defaults and defined in profile fragment files in `profiles/` (see [Hardware Profiles](profiles/README.md)):

```bash
# Verify audio pin assignments for your active hardware profile
python3 -m prg32 esp32c6 pins
```

### Kconfig Options (Custom Profiles Only)

If and only if you are using `Custom Profile` mode in `menuconfig`:
- `CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO`: GPIO number for Bit Clock.
- `CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO`: GPIO number for Word Select.
- `CONFIG_PRG32_AUDIO_I2S_DIN_GPIO`: GPIO number for Data In.
- `CONFIG_PRG32_AUDIO_I2S_SD_GPIO`: Optional GPIO for hardware shutdown control (`-1` when hardwired).

### ESP32-P4: ES8311 Codec

On the [ESP32-P4](../usage/esp32p4.md) the
**Audio output device** choice (`PRG32 Audio` in menuconfig) selects where
I2S goes:

- `CONFIG_PRG32_AUDIO_ES8311` (default on the ESP32-P4, the only target that
  offers it): the board's ES8311 codec. At boot the firmware sets the codec up
  over I2C (address 0x18, through the `espressif/es8311` component), drives
  MCLK at 256 x the sample rate, sets the volume
  (`CONFIG_PRG32_AUDIO_ES8311_VOLUME_PCT`, default 70 %), and turns on the
  speaker amplifier enable line. The codec drives the board's own speaker
  amplifier, so no MAX98357A is needed.
- `CONFIG_PRG32_AUDIO_MAX98357A` (default everywhere else): plain I2S to a
  MAX98357A, as on the ESP32-C6; on the P4 it skips the codec setup.
- `CONFIG_PRG32_AUDIO_UDA1334`: plain I2S to an external
  [UDA1334A stereo DAC](#uda1334a-stereo-dac) on the header pins of the
  MAX98357A option, chosen with `--audio uda1334`; it also skips the codec
  setup.

The P4's codec runs at 48 kHz (`CONFIG_PRG32_AUDIO_SAMPLE_RATE=48000` in
`profiles/sdkconfig.defaults.esp32p4`, since Phase D increment 11; 16 kHz
before), 16-bit Philips I2S, mono duplicated into both slots, with MCLK at
12.288 MHz (256 x 48 kHz), a rate the `espressif/es8311` component's clock
table lists. Since Phase D increment 2 the mixer runs at 22050 Hz, as on the
other targets, and the [output stage](../software/audio_engine.md#output-stage)
resamples to the codec's rate (up to 48 kHz by interpolation; below the engine
rate, such as the old 16 kHz, after a low-pass filter); before increment 2 the
whole engine ran at 16 kHz. The pins of both paths are in the
[`p4devkit1_ili9341` profile](profiles/p4devkit1_ili9341.md).

With the ES8311, on chips that have an audio PLL (the ESP32-P4), I2S takes its
clock from the APLL instead of the crystal. The codec builds its DAC timing
from MCLK, and 4.096 MHz from the 40 MHz crystal needs a fractional divider
whose uneven periods were heard as noise and distortion; with the APLL the
sound was confirmed clean by ear on 2026-12-03
([evidence](../../evidence/phase-b-completion-2026-12-03/checks.txt)).
At 48 kHz the APLL gives 12.288 MHz; the measured output rate on the board is
in the [increment 11 evidence](../../evidence/phase-d-inc11-2026-12-04/checks.txt).

### QEMU Emulator Emulation

In QEMU emulator builds (`profiles/sdkconfig.defaults.qemu`):
- Physical I2S GPIOs are disabled (`-1`).
- The audio engine serializes the 22,050 Hz PCM stream over a virtual TCP socket (`tcp::4321`) using a credit-based flow control protocol, allowing the host desktop to play sound without hardware emulation (see [QEMU Guide](../usage/qemu.md)).

---

## Related Documentation

- [Hardware Pin Profiles](profiles/README.md): Authoritative pin assignments for `breadboard1`, `breadboard2`, and custom builds.
- [PRG32 Audio Engine Guide](../tools/audio.md): Sound design, SID oscillator mechanics, and tracker JSON conversion.
- [Hardware Documentation Overview](README.md): Central hardware directory and master breadboard layout.
- [Bill of Materials & Where to Buy](where_to_buy.md): Sourcing MAX98357A breakouts, the optional UDA1334A DAC, speakers, and resistors.
