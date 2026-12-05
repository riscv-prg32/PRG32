# PRG32 Audio

PRG32 audio is a small retro-style digital audio runtime for classroom games.
It keeps the first steps as simple as a buzzer command, while giving students a
path toward PCM samples, SID-like procedural synthesis, tracker music, and
stereo panning.

The setup menu includes an audio page that auto-detects the currently usable
output path: none, PWM buzzer, mono I2S, or stereo I2S. Trainers can adjust the
test volume, play a short tune, and enable the onboard RGB LED as a
spectrum-style VU meter when the LED GPIO is available.

## Overview

The audio stack has four pieces:

```text
PRG32 program
|-- sample, note, and track API calls
|-- AUDIO cartridge block descriptors and optional PCM assets
|-- signed 16-bit mono/stereo mixer
`-- ESP-IDF I2S output to MAX98357A amplifier boards
```

The runtime mixes unsigned 8-bit or signed 16-bit mono samples (see
[16-bit samples](#16-bit-samples)) and procedural synth voices as signed
16-bit PCM. Integer and fixed-point arithmetic keep the real-time path
teachable and avoid floating point inside the mixer.

## Audio Modes

Mono audio is the default and mandatory mode. Stereo audio is optional and is
documented as PRG32 Audio Plus.

| Mode | Hardware | Output | Voices |
|---|---|---|---:|
| Mono | one MAX98357A and one 4-8 ohm speaker | duplicated mono I2S frames | 6 |
| Stereo | two MAX98357A boards and two speakers | interleaved left/right I2S | 6-8 |

Mono programs run unchanged on stereo hardware. Stereo programs should call
`prg32_audio_get_mode()` before depending on pan behavior. In mono mode, pan
arguments are accepted and ignored by the output stage.

## Mono Mode

Mono mode is the classroom baseline:

| Feature | Value |
|---|---|
| Sample rate | 22050 Hz (the engine rate on every target; a board with another codec rate resamples at the output) |
| Source samples | unsigned 8-bit PCM mono, or signed 16-bit ([16-bit samples](#16-bit-samples)) |
| Internal mixer | signed 16-bit PCM |
| Default voices | 8 (set by every profile; Kconfig default 6) |
| Amplifier | one MAX98357A |

Initialize the default mono configuration:

```c
#include "prg32_audio.h"

void app_main(void) {
    prg32_audio_init(NULL);
}
```

## Stereo Mode

Stereo mode uses one shared I2S stream and two MAX98357A boards. Each board must
be configured by its jumper or mode pin to reproduce only one channel.

```c
prg32_audio_config_t audio = {
    .sample_rate = 22050,
    .mode = PRG32_AUDIO_MODE_STEREO,
    .max_voices = 8,
    .gpio_bclk = 4,
    .gpio_lrclk = 11,
    .gpio_data = 23,
    .gpio_sd = -1,
};
prg32_audio_init(&audio);
```

Pan range:

```text
-64 = full left
  0 = center
 63 = full right
```

## Supported Hardware

The reference audio amplifier is a MAX98357A I2S DAC/amplifier breakout.

Required for mono:

- one MAX98357A board
- one 4-8 ohm speaker, 1-3 W

Optional for stereo:

- two MAX98357A boards
- two 4-8 ohm speakers, 1-3 W

Do not connect the MAX98357A speaker outputs directly to headphones or line-in
inputs. They are bridged speaker outputs.

## MAX98357A Wiring

See the [Audio Hardware Guide](/docs/hardware/audio.md) for the PRG32 audio pin configurations.

The required I2S pins avoid the reference LCD, joystick, and passive buzzer
wiring. If a MAX98357A breakout needs explicit shutdown control, assign
`CONFIG_PRG32_AUDIO_I2S_SD_GPIO` to another unused GPIO in menuconfig; otherwise
leave SD at `-1` and wire the board for its default enabled state.

On the Adafruit MAX98357A breakout, `SD` is also the channel-mode pin. The
breakout's default resistor network enables stereo-average mono output, and
PRG32 duplicates mono samples into both I2S slots, so a single board will play
even if `SD` selects only left or only right. Do not tie `SD` directly to GND;
that shuts the amplifier down. Powering the board from 3.3 V is valid, though
5 V gives more speaker power.

The firmware cannot electrically detect whether a MAX98357A is plugged in. The
setup menu reports mono I2S when the firmware is built for physical ESP32-C6,
audio is enabled, and the I2S driver starts on the configured pins. QEMU display
builds disable physical I2S output, but seamlessly redirect the audio PCM stream
over the UART port to the host machine for playback.

Stereo wiring shares the same I2S signals across two boards (Left and Right). See the [Audio Hardware Guide](/docs/hardware/audio.md) and [Hardware Guide](/docs/hardware/README.md) for the full diagram.

Configure the left board for the left I2S channel and the right board for the
right channel. Breakout labels vary: common names include `L/R`, `GAIN`,
`SD_MODE`, `SD`, and `MODE`. Check the exact board pinout before soldering.

## Bill Of Materials

See the [central bill of materials and purchasing guide](../hardware/where_to_buy.md)
for mono and stereo quantities, optional connectors and country-specific suppliers.

## Assembly Instructions

Mono:

1. Disconnect power from the ESP32-C6 board.
2. Connect ESP32-C6 GND to MAX98357A GND.
3. Connect ESP32-C6 3V3 or 5V to MAX98357A VIN.
4. Connect GPIO4 to BCLK, GPIO11 to LRC/WS, and GPIO23 to DIN.
5. Leave SD in the breakout's default enabled state, or connect it to a
   menuconfig-selected unused GPIO.
6. Connect the speaker to the MAX98357A speaker `+` and `-` outputs.
7. Power the board and run `examples/features/audio_mono_beep`.

Stereo:

1. Disconnect power.
2. Label the two MAX98357A boards `LEFT` and `RIGHT`.
3. Share power, ground, BCLK, LRCLK, DATA, and optional SD across both boards.
4. Configure the left board for left-channel output.
5. Configure the right board for right-channel output.
6. Connect one speaker to each board.
7. Run `examples/features/audio_stereo_pan_test`.

## Audio API

> [!WARNING]
> **Cartridge Best Practices:** Please don't use the legacy PWM buzzer functions since the buzzer is not used. Just use `prg32_audio_note` whenever necessary, the `_on` and `_off` functions if you need to leave a note sustaining, the sample functions if you actually need to play a PCM sample, and the track functions if there is a tracker sequence.

Core calls:

- `prg32_audio_init(config)`: initialize the I2S mixer runtime.
- `prg32_audio_shutdown()`: stop the audio task and I2S driver.
- `prg32_audio_get_mode()`: return mono or stereo.
- `prg32_audio_register_sample(...)`: register a C sample array.
- `prg32_audio_play_sample(sample_id, volume, pitch)`: play centered sample.
- `prg32_audio_play_sample_pan(sample_id, volume, pitch, pan)`: play with pan.
- `prg32_audio_note_on(channel, instrument, note, volume)`: start an instrument.
- `prg32_audio_note_off(channel)`: stop a voice.
- `prg32_audio_play_track(track_id)`: start a tracker event stream.
- `prg32_audio_set_master_volume(volume)`: set global volume.
- `prg32_audio_led_vu_enable(enabled)`: let audio tests and PWM helpers drive
  the RGB LED VU meter.

Pitch uses `1024` as the natural sample speed. Volumes use `0..255`.

**I2S vs PWM Audio API Differences:**
- **I2S Engine (`prg32_audio_note`)**: Uses standard MIDI **notes** (e.g. 60 for Middle C) and true audio synthesis. It automatically reads your configured wave samples and pitches them perfectly to the musical note.
- **PWM Buzzer (`prg32_buzzer_tone`)**: Buzzers cannot play complex samples, they only pulse a pin ON/OFF. Thus, they require raw **frequencies** (e.g. 262 Hz for Middle C) and a **duty cycle** parameter. The duty cycle acts as the buzzer's volume control by reducing the ON/OFF percentage, thereby limiting electrical power.

## Volume Scaling

The internal audio engine uses a 0-255 scale for sample volumes, master volumes, and I2S amplitude. However, human hearing perceives sound intensity logarithmically, and cheap hardware amplifier breakouts often brown out or heavily clip signals near their absolute mathematical maximum limits.

To present a safe, human-friendly 0-100% volume slider to the user, PRG32 maps the 0-100% UI value to a custom, capped absolute scale using a **mixed linear/quadratic curve**:

- **Linear Component (30%)**: Ensures that low percentages (like 5%) are immediately audible and mathematically round up to non-zero values.
- **Quadratic Component (70%)**: Smoothly ramps up the volume to match the logarithmic sensitivity of the human ear, keeping the standard "sweet spot" comfortable around 50%.
- **Clipping (Max 70)**: Caps the absolute maximum internal output volume at 70/255 to prevent severe electrical clipping and power supply strain on basic 3-watt speakers.

## Global Audio Settings (NVS)

PRG32 automatically handles global audio state for all cartridges via the on-device Audio Menu.

The system loads the user's preferences from the `prg32` NVS namespace on boot:
- **Master Volume** (`volume_pct`): Defaults to the internal C macro `PRG32_AUDIO_DEFAULT_VOLUME_PCT` (70%).
- **Audio Output Mode** (`audio_mode`): Determines whether the audio engine mixes in Mono or true Stereo. Defaults to your compile-time `menuconfig` setting.

Because these settings are managed by the firmware setup menu and persisted to NVS, they take precedence over the compile-time defaults defined in `menuconfig`. When the user toggles the mode in the menu, the global output state is immediately updated to ensure features like the test tune reflect the active setting. Cartridges do **not** need to manually manage master volume, read from NVS, or configure the mode.

## Cartridge Audio Usage

Cartridges should be completely agnostic to the system's global volume or whether audio is disabled entirely. If the user disabled audio in `menuconfig`, the API functions simply act as harmless stubs.

To play a simple tone or note from a cartridge you can use the ABI macro:
```c
// Play Middle C (MIDI 60) for 135ms
prg32_audio_note(0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 255, 135);
```

## MOD Modules

Since Phase D increment 9 (ABI 1.13) a cartridge can play a 4-channel
ProTracker module (`.mod`, tag `M.K.`, `M!K!`, `4CHN` or `FLT4`), and since
increment 12 one of 1 to 32 channels (`6CHN`, `8CHN`, `16CH`, ...), instead of,
or next to, its AUD0 tracks. The module is not part of the AUDIO block: embed
the file in the cartridge as a `static const uint8_t` array (for example the
output of `xxd -i assets/song.mod`), which stays in memory while it plays,
and call `prg32_audio_mod_play(song, sizeof(song), PRG32_AUDIO_MOD_LOOP)`.
Since increment 10 samples of any length play (up to the format's 131070
bytes); firmware before it refuses samples over 65535 bytes, so a cartridge
with such a module adds `--required-feature audio_long_samples`
([long samples](#long-samples)). Modules of other than 4 channels (`6CHN`,
`8CHN`, `16CH`, ...) and the `E` commands and `8xx` panning that the player
ignored before increment 12 need `--required-feature audio_mod_extended`;
[`cartridges/moddemo`](../../cartridges/moddemo/README.md) is an example that
writes its module from a script. Use only modules you may
redistribute with the cartridge. The rules the player follows, its effects
and its errors are in the
[audio engine reference](../software/audio_engine.md#mod-playback).

## Advanced Audio Concepts

For a deeper understanding of the async audio APIs, polyphony, and how the internal mixer engine works, see the following dedicated guides:
- [Audio API Reference & Polyphony Guide](../software/audio_polyphony.md)
- [How `prg32_audio_note_on` and Instruments Work](../software/audio_note_internals.md)
- [How `prg32_audio_play_track` Works Under the Hood](../software/audio_track_internals.md)

## Cartridge AUDIO Block

`.prg32` cartridges may include a trailing AUDIO block after the code payload.
The block is optional; cartridges without it remain valid.

An AUDIO block contains:

- sample descriptors
- instrument descriptors
- track descriptors
- event data
- raw sample bytes: unsigned 8-bit, or signed 16-bit little-endian for a
  sample flagged 16-bit

Pack assets:

```bash
python3 tools/prg32audio_pack.py audio.json --out build/audio.block
python3 -m prg32 cartridge build examples/games/asteroids/graphics/game.S \
  --portable \
  --entry-prefix asteroids_graphics \
  --audio-block build/audio.block \
  --out build-esp32c6/asteroids-audio.prg32
```

## Samples

Recommended sample format:

| Property | Value |
|---|---|
| Encoding | unsigned 8-bit PCM |
| Channels | mono |
| Compression | none |
| Base note | required for pitched playback |

Convert WAV files with the [WAV import](#wav-import):

```bash
python3 tools/wav2prg32sample.py jump.wav --rate 22050 --normalize --out build/jump.raw
```

## 16-Bit Samples

Since Phase D increment 5 (2026-12-04), a sample can keep 16 bits and be
played with linear interpolation. The rules are in the
[engine reference](../software/audio_engine.md#16-bit-samples-and-interpolation).
In `audio.json`:

```json
{"samples": [
  {"wav": "strings.wav", "bits": 16, "interpolate": true, "base_note": 57},
  {"file": "hit16.raw", "bits": 16},
  {"file": "bass.raw", "interpolate": true}
]}
```

- `"bits": 16` sets `PRG32_AUDIO_SAMPLE_PCM16`. A `"wav"` entry is converted
  to signed 16-bit. A `"file"` entry must hold signed 16-bit little-endian
  data, so an even number of bytes. The packer writes the sample count as the
  length and starts 16-bit data on an even offset. A block without 16-bit
  samples is packed byte for byte as before.
- `"interpolate": true` sets `PRG32_AUDIO_SAMPLE_INTERPOLATE`, for 8-bit or
  16-bit samples.
- A cartridge built with a block that holds a 16-bit sample requires the
  `audio_pcm16` feature. `python3 -m prg32 cartridge build` adds it, so
  firmware before increment 5 refuses the cartridge instead of playing noise.
  Interpolation alone requires nothing: such firmware plays the nearest
  sample.
- A 16-bit sample takes twice the bytes of an 8-bit one in the cartridge.

From the command line: `python3 tools/wav2prg32sample.py strings.wav --bits 16
--out build/strings16.raw`. `tools/prg32_audio_convert.py` (C and assembly
arrays for `prg32_audio_register_sample`) still writes 8-bit samples. A C
program can register a 16-bit array itself, with `PRG32_AUDIO_SAMPLE_PCM16`
in `flags` and the sample count as `length`.

## Long Samples

Since Phase D increment 10 a sample may hold more than 65535 samples: it ends
and loops where it should on every target. Firmware before increment 10 wraps
such a sample to its start after sample 65535 and never ends it
([finding 10](../software/audio_engine.md#long-samples)).

- A cartridge whose AUDIO block holds a sample of more than 65535 samples
  requires the `audio_long_samples` feature. `python3 -m prg32 cartridge
  build` adds it (lengths count samples, so a 16-bit sample of 40000 samples
  needs nothing), and older firmware refuses the cartridge.
- A MOD module with a sample over 65535 bytes needs the same feature; the
  build cannot see inside a C array, so add `--required-feature
  audio_long_samples` (and `--required-feature audio_mod`).
- The 128 KiB cartridge slot still bounds the data: one 8-bit sample of about
  120,000 samples (5.4 s at 22050 Hz) at most, with the code.

## WAV Import

`tools/wav2prg32sample.py` is the SDK's WAV import (Phase D increment 3,
2026-12-04). `tools/prg32audio_pack.py` uses it for a sample given as a WAV,
and `tools/prg32_audio_convert.py` for C and assembly arrays.

| Step | Rule |
|---|---|
| Formats | Integer PCM of 8, 16, 24, or 32 bits; IEEE float of 32 or 64 bits; plain or `WAVE_FORMAT_EXTENSIBLE` headers; any number of channels. Other formats (ADPCM, A-law, 12-bit) are refused with the file name |
| Chunks | `fmt `, `data`, and `smpl` are read; every other chunk is skipped, odd sizes included |
| Channels | Mixed down to their mean |
| Rate | Changed with a band-limited Kaiser-windowed sinc interpolator (16 zero crossings, Kaiser shape 8.6, cut off at 0.45 of the lower rate), so high frequencies that the new rate cannot hold are removed instead of folding back. Measured from 44.1 to 22.05 kHz: flat to 8 kHz, -2.6 dB at 9.5 kHz, -50 dB at 11.5 kHz, and -91 dB or less from 12.5 kHz. The length becomes `round(frames x new / old)` |
| Trim, normalize | `--trim-silence` drops leading and trailing samples quieter than 256 (16-bit scale); `--normalize` scales the peak to 32767 |
| 8-bit output | `u = floor(v / 256 + 1/2) + 128`, clamped to 0..255; 8-bit input at the same rate passes unchanged |
| 16-bit output (`--bits 16`, `"bits": 16`) | `s = floor(v + 1/2)`, clamped to -32768..32767, little-endian; 16-bit input at the same rate passes unchanged |
| `smpl` chunk | The MIDI unity note becomes the base note; the first forward loop becomes the sample's loop (its inclusive end made exclusive), scaled to the new rate and moved by the trim. Ping-pong and backward loops are ignored with a warning: PRG32 plays forward loops only |

The default rate is 22050 Hz, the engine rate: a sample at that rate plays at
its own pitch for its base note. Before increment 3 the tools took the nearest
source sample when they changed the rate (high frequencies folded back),
truncated to 8 bits instead of rounding, refused 24-bit, 32-bit, and float
files, and `prg32_audio_convert.py` kept only the first channel; converting
the same WAV again can therefore give slightly different bytes. Committed raw
samples are not converted again.

In `audio.json`, a sample can name the WAV itself:

```json
{"samples": [
  {"wav": "kick.wav", "normalize": true, "trim_silence": true},
  {"wav": "strings.wav", "rate": 22050, "base_note": 57}
]}
```

`rate`, `normalize`, and `trim_silence` are passed to the import. The `smpl`
chunk gives `base_note`, `loop_start`, and `loop_end` (and turns the loop on)
unless the entry sets them; `"loop": false` turns its loop off. A `"file"`
entry (raw unsigned 8-bit bytes) works as before, byte for byte.

## SID-Like Procedural Instruments

Instruments map tracker notes either to PCM sample slots `0..63` or to a
procedural oscillator. A synth ID uses bit 15 as its marker, which cannot
collide with the 64 PCM slots:

```text
bit 15       synth marker (1)
bits 14:12   reserved (currently ignored)
bits 11:10   resonance, 0..3
bits 9:6     low-pass cutoff, 0..15
bits 5:2     pulse width, 0..15
bits 1:0     triangle=0, saw=1, pulse=2, noise=3
```

Use `PRG32_AUDIO_SYNTH_TRI`, `PRG32_AUDIO_SYNTH_SAW`,
`PRG32_AUDIO_SYNTH_PULSE`, or `PRG32_AUDIO_SYNTH_NOISE` rather than assembling
the bits by hand. Pulse-width positions map to duty cycles 1/17 through 16/17,
so neither endpoint can become permanently silent or permanently high.

```c
static const prg32_instrument_desc_t bass = {
    .sample_id = PRG32_AUDIO_SYNTH_PULSE(6, 8, 2),
    .default_volume = 220,
    .default_pan = PRG32_AUDIO_PAN_CENTER,
    .attack = 2,
    .decay = 28,
    .sustain = 180,
    .release = 36,
};
```

The oscillators use a 32-bit phase accumulator. MIDI note 69 is 440 Hz, and
the phase increment is calculated once when a note starts. Noise uses a
deterministic 23-bit LFSR seeded with `0x7ffff8`, taps 22 and 17, zero-state
protection, and one update per oscillator phase wrap. The synth is inspired by
the SID signal path; it is not a cycle-accurate 6581 or 8580 emulator.

Every synth voice applies the existing instrument ADSR bytes. A zero attack or
decay is immediate. Other timing values follow a quadratic mapping from about
1 ms to about 2 seconds. Sustain maps directly from `0..255` to the envelope
level. `prg32_audio_note_off()` begins release for synth voices and retains the
legacy immediate-stop behavior for PCM voices.

The output passes through a bounded fixed-point state-variable low-pass filter.
The 16 cutoff and four resonance settings are musical control positions rather
than calibrated SID frequencies. Extreme state is clamped to keep malformed or
high-resonance combinations stable.

Synth and PCM voices share the same allocator, master/channel volume, pan law,
mono collapse, stereo output, and tracker event format. A tracker `NOTE_ON`
therefore starts a synth whenever its instrument descriptor contains a synth
ID; `NOTE_OFF` releases it. No public function, descriptor, event, or AUDIO
block layout changed.

Procedural oscillators require no waveform bytes in the cartridge. A sustained
one-second PCM tone at 22050 Hz needs 22050 asset bytes, while its synth
instrument needs only the existing eight-byte descriptor. Runtime voice state
and the normal audio buffers still consume RAM, so this is an asset-storage
saving rather than zero-cost audio.

Pulse width, cutoff, and pan are fixed for the life of a note. Automatic LFOs,
ring modulation, and oscillator sync are not currently implemented.

### Synth ID Decoder Fix

Earlier firmware decoded the synth ID with a layout that did not match the
table above: resonance from bits 6:4, cutoff from bits 9:7, and pulse width
from bits 13:10. Cutoff could never exceed index 7 (about 300 Hz at 22050 Hz),
so every synth voice sounded muffled, and a resonance of 4..7 read past the
four-entry damping table. `PRG32_AUDIO_SYNTH_PULSE(8, 15, 0)`, for example,
decoded as resonance 6.

The firmware now decodes exactly the documented layout, and the filter masks
its table indices defensively. Instruments built with the
`PRG32_AUDIO_SYNTH_*` macros, `tools/prg32_audio_model.py`, or an equivalent
encoder (such as `cartridges/bachdemo`) now sound as designed. Cartridges
whose `sample_id` values were hand-tuned for the old decoder (for example the
SpaceBeltMadness `audio/sbm_audio.json` generated by its
`tools/compose_soundtrack.py`) will sound different and should re-encode their
instruments with the documented layout.

This is a behaviour fix, not an ABI change: no function index, prototype,
descriptor, event, or AUDIO block layout changed, so the ABI hash, version,
and feature bits stay the same (see
[ABI compatibility rules](../agents/cartridge_abi_compatibility.md)).

## Tracker Events

Event records are four bytes:

```text
delta_ticks, command, arg0, arg1
```

`delta_ticks` is the wait *after* an event, in tracker ticks (one tick is a
16th note: `60000 / (bpm * 4)` ms). Events separated by `delta_ticks = 0`
run in the same tick, so consecutive delta-0 `NOTE_ON` events form a chord.
Only waiting consumes time; see
[How `prg32_audio_play_track` Works](../software/audio_track_internals.md)
for the step algorithm. Ticks are counted on the
[logical audio clock](../software/audio_engine.md#logical-audio-clock), the
audio rendered, so a track plays at the same tempo on every target. Firmware
before Phase D played tracks about 14% slow on the ESP32-C6.

Earlier firmware charged one tick for every event, even with
`delta_ticks = 0`, which turned chords into arpeggios and stretched every
track by one tick per event. Tracks that compensated for that (for example by
using delta 0 for "next 16th note") now play faster and should be re-timed.

Initial commands:

| Command | Meaning |
|---|---|
| `NOTE_ON` | `arg0` channel/instrument, `arg1` MIDI note |
| `NOTE_OFF` | `arg0` channel |
| `SET_VOLUME` | `arg0` channel, `arg1` volume |
| `SET_PAN` | `arg0` channel, `arg1` signed pan |
| `SET_TEMPO` | `arg0` BPM |
| `PLAY_SAMPLE` | `arg0` sample id, `arg1` volume |
| `JUMP` | jump to event index from `arg0,arg1` |
| `END` | stop playback |

## Examples

- `examples/features/audio_mono_beep`: generated tone smoke test.
- `examples/features/audio_mono_sample`: C-registered PCM sample.
- `examples/features/audio_mono_tracker`: looping event sequence.
- `examples/features/audio_stereo_pan_test`: left/right/center wiring test.
- `examples/features/audio_stereo_music`: centered melody with panned effects.

## Troubleshooting

No sound:

- verify common ground
- verify VIN, BCLK, LRC/WS, and DIN
- verify Adafruit `SD/MODE` is not tied to GND
- if the speaker emits a steady digital tone, check that DIN is not floating
  because the firmware failed to start I2S
- confirm speaker wires are on speaker outputs
- confirm audio is enabled in Kconfig
- confirm the build uses `profiles/sdkconfig.defaults`, not `profiles/sdkconfig.defaults.qemu`
- confirm the selected GPIOs do not conflict with display or joystick wiring

Only one stereo speaker works:

- verify both boards receive BCLK, LRCLK, and DATA
- verify both boards have power and ground
- verify each board channel-selection jumper
- run `examples/features/audio_stereo_pan_test`

Left and right reversed:

- swap speaker labels
- swap the channel-selection settings
- update the trainer wiring sheet for that kit

Distorted audio:

- lower master or sample volume
- use a 4-8 ohm speaker
- check for shorted speaker wires
- verify the power supply can drive the speaker current
