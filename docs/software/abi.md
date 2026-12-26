# PRG32 ABI

PRG32 portable cartridges call framework functions through a stable, versioned
ABI table supplied by the resident firmware. The table is generated from
`prg32/abi/prg32_abi.json`; generated files contain the function indices, ABI hash,
and firmware table population code.

The builder now produces only portable ABI-table cartridges. It rejects
`--firmware-elf`, `--runtime-url`, and `--legacy-absolute-imports` for cartridge
builds. Existing firmware-specific absolute-import packages remain loadable
when they match the resident firmware, but developers must rebuild them as
portable cartridges to distribute them independently of a firmware image.

The public declarations in `components/prg32/include/prg32.h` include the
cartridge-facing contracts for coordinates, lifetimes, return values, and data
layouts. Documentation-only changes to that header do not change ABI indices,
hashes, structure layouts, constants, or generated call stubs. Run
`python3 -m prg32 abi check` after editing it; previously built portable
cartridges must continue to validate and load without recompilation.

Portable C builds use the medium-any code model and disable compiler-generated
switch tables. This keeps normal code, literal references, and explicit switch
dispatch position-relative when QEMU and hardware expose different executable
buffer addresses. Cartridge sources should not store code or string addresses
in initialized writable-data pointer tables; use explicit dispatch until the
reserved relocation fields in the package format are activated.

## Register Convention

PRG32 follows the standard RISC-V calling convention:

| Register | Purpose |
|---|---|
| `a0`-`a7` | arguments and return values |
| `ra` | return address |
| `sp` | 16-byte aligned stack |
| `t0`-`t6` | caller-saved temporaries |
| `s0`-`s11` | callee-saved values |

Assembly examples save `ra` around C calls and keep stack alignment visible.
For portable cartridges, `a0` contains a pointer to `prg32_abi_table_t` when
the runtime enters `init`, `update`, or `draw`. The cartridge-side stubs emitted
by `python3 -m prg32 --portable` store that pointer in `__prg32_abi` and keep
the familiar `call prg32_gfx_clear` style available to examples.

## Stable ABI Table

The firmware exposes one `prg32_abi_table` with magic `PABI`, ABI major/minor,
the generated ABI hash, feature bits, and an indexed function pointer array.
Cartridges declare the ABI hash and required features in the v2 cartridge
header.

**Current version: ABI 1.22** (`prg32-cart-abi`, major 1, minor 22), 202
append-only entries (indices 0 to 201, the last one
[`prg32_cart_icon_read`](#icons-of-stored-cartridges)), hash `0x28080967`. The
firmware accepts the 18 historical hashes listed in
`prg32/abi/prg32_abi.json` (`compatible_hashes`, ABI 1.0 to 1.21), so every
older portable cartridge stays loadable. The same table, hash, and feature
bits (`prg32_abi_table.c`) are built into every firmware target (ESP32-C6,
ESP32-P4, and QEMU); a call whose hardware a target lacks answers as if
nothing happened (for example `prg32_read_mouse()` reports no movement where
no USB mouse can be connected). The version history is under
[cartridge package ABI](#cartridge-package-abi).

Compatibility rules:

- same ABI major and current hash, or a listed compatible historical hash:
  accepted when required feature bits are available
- missing required feature bits: rejected
- newer incompatible major: rejected
- legacy absolute imports: existing matching packages remain loadable; new
  builds are rejected

Feature bits currently cover audio, Wi-Fi, multiplayer, metrics, audio-plus,
keyboard, tilemap, platformer, sprites, saves, audio-pcm16, audio-buses,
audio-schedule, audio-voices, audio-mod, audio-long-samples,
audio-mod-extended, audio-mix, audio-handles, read-key, read-mouse,
save-min-interval, audio-mod-invert-loop, sd-files, key-modifiers, sd-carts,
web, and cart-icon.

`PRG32_FEATURE_AUDIO_PCM16` (`1 << 10`, Phase D increment 5) marks firmware
that plays 16-bit samples from AUDIO blocks
([16-bit samples](../tools/audio.md#16-bit-samples)). It adds no table entry,
so the ABI stays 1.9 with the same hash. `python3 -m prg32 cartridge build`
requires it when the cartridge's AUDIO block holds a 16-bit sample, and older
firmware refuses such a cartridge for the missing feature.

`PRG32_FEATURE_AUDIO_LONG_SAMPLES` (`1 << 15`, Phase D increment 10) marks
firmware that plays samples of 65536 samples and more to their end and loop
([long samples](audio_engine.md#long-samples)). It adds no table entry either,
so the ABI stays 1.13 with the hash `0x22f1daae`. `cartridge build` requires
it when an AUDIO block holds such a sample; a cartridge that passes a module
with a sample over 65535 bytes to `prg32_audio_mod_play` requires it with
`--required-feature audio_long_samples`.

`PRG32_FEATURE_AUDIO_MOD_EXTENDED` (`1 << 16`, Phase D increment 12) marks
firmware whose MOD player takes modules of 1 to 32 channels (up to the voice
count; more return `PRG32_AUDIO_MOD_ERR_CHANNELS`, -5) and plays every `E`
command and `8xx` panning ([MOD playback](audio_engine.md#mod-playback)). No
table entry either: the ABI stays 1.13 with the hash `0x22f1daae`. Older
firmware refuses a module of other than 4 channels and ignores those effects,
so a cartridge that relies on them is built with `--required-feature
audio_mod_extended`.

`PRG32_FEATURE_AUDIO_MOD_INVERT_LOOP` (`1 << 22`, Phase D increment 19) marks
firmware whose MOD player plays `EFx`, ProTracker's invert loop, keeping the
inverted bytes in RAM so that the module is still only read
([MOD playback](audio_engine.md#mod-playback)). No table entry: the ABI stays
1.16 with the hash `0x61cd4735`. Older firmware reads `EFx` and ignores it, so a
cartridge whose module needs it is built with `--required-feature
audio_mod_invert_loop`.

## Cartridge Package ABI

The executable cartridge ABI remains `PRG2` major `1`, minor `1`. Header v2
extends the original header via `header_size` with `abi_hash`,
`required_features`, `optional_features`, relocation placeholders, and
`import_model`. `import_model=abi-table` marks a portable cartridge;
`import_model=legacy-absolute` marks the older firmware-specific path.

ABI minor `1` adds `prg32_sprite_draw_24x24` as an append-only sprite helper.
ABI minor `3` appends `prg32_sprite_draw_indexed` and
`prg32_sprite_draw_bitplanes`. The indexed sprite entries remain available,
but cartridges built with older hashes must be rebuilt for this combined table.

ABI minor `4` appends indices 124 through 132 for the pluggable performance
broker: `prg32_perf_now_us`, `prg32_perf_begin`,
`prg32_perf_case_begin`, `prg32_perf_record`,
`prg32_perf_case_end`, `prg32_perf_end`, `prg32_perf_abort`,
`prg32_perf_get_state`, and `prg32_perf_get_summary`. The exact 1.4 hash is
generated from `prg32_abi.json`.

ABI minor `5` appends indices 133 through 137 for the indexed framebuffer:
`prg32_palette_set`, `prg32_palette_get`, `prg32_gfx_pixel_indexed`,
`prg32_gfx_rect_indexed`, and `prg32_gfx_clear_indexed`. The five additions
follow the existing graphics and metrics entries and retain RGB565 signatures.
Palette changes affect existing
indexed pixels at the next presentation; the ILI9341 wire format remains
RGB565. The exact 1.5 hash is generated from `prg32_abi.json`. The merged ABI
1.5 table retains these five indexed entries after the PR #36 audio changes.
The generated hash identifies that combined table. Earlier 1.3 and 1.4 hashes
are rejected because the PR #36 audio changes reused early slots and are not
append-only.

ABI minor `6` appends index 138, `prg32_random_number(uint32_t min,
uint32_t max)`. It returns a uniform unsigned value in the inclusive range;
when `max <= min`, it returns `min`. The full `0` to `UINT32_MAX` range is
supported. Previously built portable cartridges with hashes `0x006427c2`
(133 entries) and `0x6be6e8d0` (138 entries) remain loadable because those
tables are unchanged prefixes of this table. This applies to firmware loading,
Store downloads, and upload/QEMU tooling. The earlier pre-audio-change hashes
still require a rebuild because their table entries differ. Existing legacy
cartridges with firmware-specific absolute imports are usable only when their
addresses match the resident firmware; rebuild their source as portable
cartridges before distributing them for other firmware images.

ABI minor `7` appends index 139, `prg32_multiplayer_local_player_id`.

ABI minor `8` appends indices 140 through 143 for analog axes:
`prg32_input_axis_x`, `prg32_input_axis_y`, `prg32_input_axes_raw`, and
`prg32_input_has_analog` (see [analog axes](framework_manual.md#analog-axes)).
It also corrects `prg32_abi.json`: the first 124 entries had been recorded as
`void` functions without arguments, and 122 entries had the same placeholder
note. The JSON now carries each function's real prototype and a description.
The prototypes are part of the hash, so the hash changes, but no table entry
moved or changed its function; ABI 1.6 and 1.7 cartridges (hashes `0x260f6136`
and `0xb3845925`) remain loadable alongside the earlier compatible hashes.
Restoring the old `void` records reproduces all four compatible hashes exactly
(`tests/test_prg32.py`).

ABI minor `9` appends indices 144 through 150 for cartridge saves:
`prg32_save_write`, `prg32_save_read`, `prg32_save_exists`,
`prg32_save_size`, `prg32_save_delete`, `prg32_save_info`, and
`prg32_save_caps`, with the feature bit `PRG32_FEATURE_SAVES` (`1 << 9`). The
calls, errors, limits, and the `.prg32sav` format are in
[Save ABI](save_abi.md). ABI 1.8 cartridges (hash `0x71b93e23`) remain
loadable. The ABI table grows by one pointer per appended entry; the
[ABI freeze](golden_vectors.md#abi-freeze) allows exactly that.

ABI minor `10` appends indices 151 through 154 for the music and SFX buses
and the lost-voice counters (Phase D increment 6):
`prg32_audio_set_bus_volume`, `prg32_audio_set_channel_bus`,
`prg32_audio_loss_count`, and `prg32_audio_free_voices`, with the feature bit
`PRG32_FEATURE_AUDIO_BUSES` (`1 << 11`)
([buses and lost voices](audio_engine.md#buses-and-lost-voices)). The hash is
`0x0c8e97ea`; ABI 1.9 cartridges (hash `0x37657de4`, the unchanged 151-entry
prefix, checked in `tests/test_prg32_abi_gen.py`) remain loadable.

ABI minor `11` appends indices 155 through 158 for scheduled audio calls
(Phase D increment 7): `prg32_audio_clock_ms`, `prg32_audio_note_at`,
`prg32_audio_note_off_at`, and `prg32_audio_play_sample_at`, with the feature
bit `PRG32_FEATURE_AUDIO_SCHEDULE` (`1 << 12`)
([scheduled commands](audio_engine.md#scheduled-commands)). The hash is
`0xa54883e7`; ABI 1.10 cartridges (hash `0x0c8e97ea`, the unchanged
155-entry prefix) remain loadable.

ABI minor `12` appends indices 159 through 161 for voices and reserves (Phase
D increment 8): `prg32_audio_voice_count`, `prg32_audio_reserve_voices`, and
`prg32_audio_bus_voices`, with the feature bit `PRG32_FEATURE_AUDIO_VOICES`
(`1 << 13`) ([voices and reserves](audio_engine.md#voices-and-reserves)). The
hash is `0x544d8242`; ABI 1.11 cartridges (hash `0xa54883e7`, the unchanged
159-entry prefix) remain loadable.

ABI minor `13` appends indices 162 through 164 for MOD playback (Phase D
increment 9): `prg32_audio_mod_play`, `prg32_audio_mod_stop`, and
`prg32_audio_mod_position`, with the feature bit `PRG32_FEATURE_AUDIO_MOD`
(`1 << 14`) ([MOD playback](audio_engine.md#mod-playback)). The hash is
`0x22f1daae`; ABI 1.12 cartridges (hash `0x544d8242`, the unchanged
162-entry prefix) remain loadable.

ABI minor `14` appends indices 165 through 169 for the channel mix per bus and
the scheduled mix calls (Phase D increment 13): `prg32_audio_set_mix_mode`,
`prg32_audio_set_channel_volume_at`, `prg32_audio_set_channel_pan_at`,
`prg32_audio_set_bus_volume_at`, and `prg32_audio_set_tempo_at`, with the
feature bit `PRG32_FEATURE_AUDIO_MIX` (`1 << 17`)
([channel mix per bus](audio_engine.md#channel-mix-per-bus),
[scheduled commands](audio_engine.md#scheduled-commands)). The hash is
`0xe9738f6c`; ABI 1.13 cartridges (hash `0x22f1daae`, the unchanged 165-entry
prefix, with or without the feature bits of increments 10 and 12) remain
loadable.

ABI minor `15` appends indices 170 through 178 for voice handles and sample
release (Phase D increment 14): `prg32_audio_play_sample_handle`,
`prg32_audio_note_handle`, `prg32_audio_voice_playing`,
`prg32_audio_voice_stop`, `prg32_audio_voice_release`,
`prg32_audio_voice_set_volume`, `prg32_audio_voice_set_pan`,
`prg32_audio_voice_set_pitch`, and `prg32_audio_release_sample`, with the
feature bit `PRG32_FEATURE_AUDIO_HANDLES` (`1 << 18`)
([voice handles](audio_engine.md#voice-handles),
[sample lifetime and unload](audio_engine.md#sample-lifetime-and-unload)).
The hash is `0x202d7587`; ABI 1.14 cartridges (hash `0xe9738f6c`, the
unchanged 170-entry prefix) remain loadable.

ABI minor `16` appends index 179, `prg32_read_key`, with the feature bit
`PRG32_FEATURE_READ_KEY` (`1 << 19`), and index 180, `prg32_read_mouse`, with
`PRG32_FEATURE_READ_MOUSE` (`1 << 20`) (Phase E:
[typed keys](#typed-keys), [mouse](#mouse)). The hash is `0x61cd4735`; ABI
1.15 cartridges (hash `0x202d7587`, the unchanged 179-entry prefix) remain
loadable.

ABI minor `17` appends index 181, `prg32_debug(const char *format, ...)`
([debug output](framework_manual.md#debug-output)), a `core` entry without a
feature bit. Its JSON arguments are `["const char *", "..."]`, the variadic
prototype of `prg32.h`. The hash is `0xfe1f7da3`; ABI 1.16 cartridges (hash
`0x61cd4735`, the unchanged 181-entry prefix, checked in
`tests/test_prg32_abi_gen.py`) remain loadable.

ABI minor `18` retires the buzzer entries, indices 5, 7 and 8
(`prg32_buzzer_tone`, `prg32_buzzer_play_notes`, `prg32_buzzer_sample_u8`). They
keep their slots, so no other entry moves, and point at one silent stub. They have
no import name, so new source calling them does not link. ABI 1.17 cartridges (hash
`0xfe1f7da3`) remain loadable alongside the earlier compatible hashes, and their
buzzer calls do nothing (see [retired buzzer calls](audio_polyphony.md)).
On the boards this changes nothing, since no pin profile wires a buzzer
(`CONFIG_PRG32_PIN_BUZZER=-1`) and the calls already returned at once. On QEMU,
before 1.18, `prg32_buzzer_tone` played the nearest MIDI note on voice 0 and
`prg32_buzzer_tone` and `prg32_buzzer_play_notes` blocked for the notes'
duration; from 1.18 they are silent and return at once, so an older cartridge
that used them to pace a game runs faster there. PRG32-QT and PRG32-iOS follow
the same table.

ABI minor `19` appends indices 182 through 190 for
[files on the microSD card](#files-on-the-microsd-card): `prg32_sd_available`,
`prg32_sd_open`, `prg32_sd_read`, `prg32_sd_write`, `prg32_sd_seek`,
`prg32_sd_close`, `prg32_sd_size`, `prg32_sd_delete`, and `prg32_sd_list`,
with the feature bit `PRG32_FEATURE_SD_FILES` (`1 << 23`). Every target
provides the calls; only a build with a card slot (the ESP32-P4) has a card
behind them. The hash is `0x23d9dda4`; ABI 1.18 cartridges (hash `0x09996dc8`,
the unchanged 182-entry prefix, checked in `tests/test_prg32_abi_gen.py`)
remain loadable. PRG32-QT and PRG32-iOS live in their own repositories and
still have to add the nine entries (they may answer `PRG32_SD_ERR_UNAVAILABLE`).

ABI minor `20` (2026-12-15, pull request 65 by Giuseppe Coviello) appends index
191, `prg32_sd_eof(int handle)` ([files on the microSD
card](#files-on-the-microsd-card)), feature `sd_files`. The pull request put
it after `prg32_sd_read`, which would have moved `prg32_sd_write` through
`prg32_sd_list` and broken every ABI 1.19 cartridge; it is appended instead.
The hash is `0x5aa3dfdd`; ABI 1.19 cartridges (hash `0x23d9dda4`, the
unchanged 191-entry prefix, checked in `tests/test_prg32_abi_gen.py`) remain
loadable. The same change adds the feature bit `PRG32_FEATURE_KEY_MODIFIERS`
(`1 << 24`, no table entry): Ctrl and Alt in the high byte of
[typed keys](#typed-keys). PRG32-QT and PRG32-iOS still have to add index 191
and the bit.

ABI minor `21` (2026-12-25) appends nine entries for cartridges that start or
fetch others: indices 192 and 193, `prg32_cart_card_list` and
`prg32_cart_card_run`
([cartridges on the microSD card](#cartridges-on-the-microsd-card), feature
bit `PRG32_FEATURE_SD_CARTS`, `1 << 25`), and indices 194 through 200,
`prg32_web_get`, `prg32_web_status`, `prg32_web_size`, `prg32_web_read`,
`prg32_web_url`, `prg32_web_close` and `prg32_store_install`
([web requests](#web-requests), feature bit `PRG32_FEATURE_WEB`, `1 << 26`).
Every target provides the calls. The hash is `0xe87fa0c4`; ABI 1.20 cartridges
(hash `0x5aa3dfdd`, the unchanged 192-entry prefix, checked in
`tests/test_prg32_abi_gen.py`) remain loadable. PRG32-QT and PRG32-iOS live in
their own repositories and still need indices 192 to 200.

ABI minor `22` (2026-12-26) appends index 201, `prg32_cart_icon_read`
([icons of stored cartridges](#icons-of-stored-cartridges)), and the feature
bit `PRG32_FEATURE_CART_ICON` (`1 << 27`). Every target provides the call. The
hash is `0x28080967`; ABI 1.21 cartridges (hash `0xe87fa0c4`, the unchanged
201-entry prefix, checked in `tests/test_prg32_abi_gen.py`) remain loadable.
Release `v1.9.5` is the first with it; firmware up to `v1.9.4` refuses
cartridges built with this version. PRG32-QT and PRG32-iOS still need index 201.

`python3 -m prg32 abi gen` and `abi check` reject a function without a note,
and `tests/test_prg32_abi_gen.py` fails when a JSON signature differs from the
declaration in the public headers.

The performance broker lifecycle, descriptor layouts, failure semantics, and
custom-cartridge tutorial are documented in the
[Performance Test Guide](/docs/performance_test.md). The concise contract is
also available in
[Pluggable Performance Cartridge ABI](/docs/measurement/performance_cartridge_abi.md).

## Compact Sprite ABI Calls

| Symbol | Asset layout |
|---|---|
| `prg32_sprite_draw_indexed` | packed palette indices, most-significant pixel first in each byte |
| `prg32_sprite_draw_bitplanes` | plane-major bitmaps, least-significant value plane first |

Both calls receive `x`, `y`, a pointer to `prg32_indexed_sprite_t`, and a frame
index. The descriptor points to pixel bytes and an RGB565 palette and records
width, height, frame count, palette count, bits per pixel, and a signed
transparent index.
Supported depths are 1, 2, 4, and 8 bits per pixel. `-1` makes every palette
entry opaque; 8-bit assets may select any transparent index through 255. Each
frame starts on its own byte boundary.

Four-bit packed assets contain two pixels per byte, high nibble first, and at most 16 shared palette
entries. Eight-bit assets contain one pixel per byte and at most 256 shared
entries. One descriptor palette is shared across every animation frame.

Packed frames are frame-major and each frame begins on a byte boundary.
Bitplanes are also frame-major; within a frame the least-significant index
plane comes first. Each plane contains rows in top-to-bottom order. Every row is
independently byte-aligned, pixel 0 occupies bit 7, and unused low bits in the
last byte are zero. This permits the renderer to load one byte from each plane
and reconstruct up to eight adjacent pixels without arbitrary bit addressing.

Generated assets expose a pointer with bit zero tagged as compact (bit one
selects planar layout). Because RGB565 arrays are naturally aligned, the tag is
unambiguous and the signatures and layouts of `prg32_anim_sprite_t` and all
existing sprite functions remain unchanged. Passing the generated tagged alias
through `prg32_sprite_draw_16x16`, `prg32_sprite_draw_24x24`,
`prg32_sprite_draw_frame`, or `prg32_sprite_anim_init` makes the existing draw
and animation paths dispatch indexed data automatically. Untagged pointers use
the original RGB565 path and its unchanged transparent-color comparison.
For tagged calls through an existing RGB565 function, the reconstructed RGB565
palette value is compared with that function's transparent-color argument;
the descriptor's transparent index is also honored. The additive direct compact
calls use the descriptor index because their prototypes contain no color key.

These calls add asset encodings, not a new physical display ABI. On ESP32-C6
drawing targets the indexed game framebuffer and presentation expands it to
RGB565; legacy RGB565 sprite signatures, screenshots, and the LCD protocol
remain compatible.

The destination-row optimization is internal. ABI 1.5 appends palette APIs but
does not change graphics structure layouts or indices. Cartridges built against
the earlier indexed-only ABI 1.5 hash must be rebuilt for the combined table;
RGB565 and indexed function signatures remain available. Firmware-specific
legacy-absolute cartridges retain their existing limitation: they are
compatible only with the
firmware image whose exported addresses were used when they were linked.

Store-ready cartridges append a backward-compatible `PRG32META` trailer after
the payload. The trailer gives host tools and setup-mode clients standard
blocks for `META`, `ICON`, `SCRN`, `SIGN`, and `COLO`.

Please refer to the [Colophon ABI](colophon_abi.md) for full documentation on cartridge metadata and colophon formats.

## Audio ABI Calls

The audio ABI is the C API exposed to cartridges:

| Symbol | Purpose | Return |
|---|---|---|
| `prg32_audio_init` | initialize mono/stereo runtime | `bool` |
| `prg32_audio_shutdown` | stop audio runtime | none |
| `prg32_audio_get_mode` | return `PRG32_AUDIO_MODE_MONO` or `STEREO` | mode |
| `prg32_audio_play_sample` | play sample centered | channel or negative |
| `prg32_audio_play_sample_pan` | play sample with pan | channel or negative |
| `prg32_audio_stop_channel` | stop one voice | none |
| `prg32_audio_stop_all` | stop all voices | none |
| `prg32_audio_note` | play a note asynchronously on a channel | none |
| `prg32_audio_note_on` | start PCM or synth instrument note | none |
| `prg32_audio_note_on_pan` | start PCM or synth note with pan | none |
| `prg32_audio_note_off` | stop PCM or begin synth release | none |
| `prg32_audio_notes` | play a blocking sequence of notes on the I2S synth. If you need asynchronous audio, consider using tracks. | none |
| `prg32_audio_play_track` | start tracker stream | none |
| `prg32_audio_stop_track` | stop tracker stream | none |
| `prg32_audio_set_tempo` | set tracker BPM | none |
| `prg32_audio_set_master_volume` | set global volume | none |
| `prg32_audio_set_channel_volume` | set one voice volume | none |
| `prg32_audio_set_channel_pan` | set one voice pan | none |
| `prg32_audio_led_vu_enable` | allow audio helpers to drive the RGB LED VU meter | none |
| `prg32_audio_led_vu_enabled` | read the RGB LED VU meter flag | `int` |
| `prg32_audio_led_vu_level` | update the RGB LED VU level if enabled | none |

Pan uses signed values:

```text
-64 full left, 0 center, +63 full right
```

Mono builds accept pan calls but mix to one output. Stereo-only programs should
check `prg32_audio_get_mode()` before making a wiring assumption.

SID-like synthesis is ABI-neutral: bit 15 of the existing instrument
`sample_id` selects a procedural instrument. No function index, prototype,
descriptor layout, tracker event, or AUDIO block version changed. Portable
cartridges built before synthesis therefore remain compatible, and ordinary
sample IDs retain PCM semantics. The encoding is defined in the
[audio guide](../tools/audio.md#sid-like-procedural-instruments). The later
[synth ID decoder fix](../tools/audio.md#synth-id-decoder-fix) and delta-0
tracker timing fix change runtime behaviour only, not the ABI.

## RGB LED ABI Calls

The onboard RGB LED API is optional because many classroom display harnesses use
the same GPIO as the board LED. Check availability before depending on it.

| Symbol | Purpose | Return |
|---|---|---|
| `prg32_rgb_led_init` | initialize an addressable RGB LED on a GPIO | `0` or negative |
| `prg32_rgb_led_available` | report whether the LED is ready | `int` |
| `prg32_rgb_led_set` | set red, green, blue intensity | none |
| `prg32_rgb_led_off` | turn the LED off | none |
| `prg32_rgb_led_vu` | map a 0-255 level to spectrum color | none |

## Error Values

Audio calls that return `int` use a non-negative channel number for success and
a negative value for failure. Common failure causes:

- audio runtime was not initialized
- ordinary PCM sample id is missing
- channel id is outside the configured voice table
- AUDIO block is invalid

## Assembly Example

```asm
    li a0, 0          /* sample id */
    li a1, 255        /* volume */
    li a2, 1024       /* natural pitch */
    call prg32_audio_play_sample
```

For stereo pan:

```asm
    li a0, 0
    li a1, 255
    li a2, 1024
    li a3, -64        /* left */
    call prg32_audio_play_sample_pan
```

## Splash ABI Calls

Splash helpers are exported for cartridges and examples:

| Symbol | Purpose |
|---|---|
| `prg32_splash_draw_game` | draw a 320x200 game title screen without delaying |
| `prg32_splash_show_game` | draw a 320x200 game title screen, present, and wait |
| `prg32_splash_draw` | draw a framework splash/title screen (clipped to the 320x200 viewport) without delaying |
| `prg32_splash_show` | draw a framework splash (clipped to the 320x200 viewport), present, and wait |
| `prg32_splash_show_default` | show the built-in PRG32 startup splash |
| `prg32_gfx_lock` | enter the recursive graphics critical section |
| `prg32_gfx_unlock` | leave the recursive graphics critical section |
| `prg32_gfx_set_fullscreen` | kept for compatibility: ignored, drawing stays in the 320x200 viewport ([one framebuffer](platform_port.md#one-framebuffer)) |
| `prg32_gfx_fullscreen_enabled` | always `0` |
| `prg32_gfx_set_band_color` | set a custom top/bottom band color for games |
| `prg32_gfx_use_background_bands` | make game bands follow `prg32_gfx_clear` again |
| `prg32_gfx_snapshot_row_rgb565` | copy a physical framebuffer row as RGB565 |
| `prg32_band_set_mode` | choose what status data a band renders |
| `prg32_band_mode` | read the current mode for a band |
| `prg32_band_set_text` | set custom band text |
| `prg32_band_set_game_info` | set game status text |
| `prg32_band_log` | set debug/status log text |
| `prg32_band_set_colors` | set foreground/background colors for one band |
| `prg32_band_use_default_colors` | make a band use the game background color again |

`prg32_splash_show_game` and `prg32_splash_show` arguments:

| Register | Value |
|---|---|
| `a0` | title C string |
| `a1` | subtitle C string |
| `a2` | duration in milliseconds |
| `a3` | RGB565 background color |
| `a4` | RGB565 foreground color |
| `a5` | RGB565 accent color |

Example:

```asm
    la a0, game_title
    la a1, game_subtitle
    li a2, 900
    li a3, 0x0000
    li a4, 0xffff
    li a5, 0x07ff
    call prg32_splash_show_game
```

Band identifiers:

| Constant | Value |
|---|---:|
| `PRG32_BAND_TOP` | 0 |
| `PRG32_BAND_BOTTOM` | 1 |

Band modes:

| Constant | Meaning |
|---|---|
| `PRG32_BAND_MODE_NONE` | hide band text |
| `PRG32_BAND_MODE_FPS` | show measured frame rate |
| `PRG32_BAND_MODE_WIFI` | show current SSID and IP |
| `PRG32_BAND_MODE_GAME` | show cartridge/game info |
| `PRG32_BAND_MODE_DEBUG` | show the last debug message |
| `PRG32_BAND_MODE_CUSTOM` | show text set with `prg32_band_set_text` |

## Input And Setup ABI Calls

Setup screens and cartridge programs use the same button bitmasks:

| Symbol | Purpose |
|---|---|
| `prg32_input_read` | read the local player input bitmask, as it was at the start of the frame ([one snapshot per frame](framework_manual.md#one-snapshot-per-frame)) |
| `prg32_input_read_player` | read player 1 normalized to low bits; player 2 returns `0` |
| `prg32_input_read_menu` | read local joystick input for setup/menu navigation |
| `prg32_input_wait_released` | wait until selected menu bits are released |
| `prg32_read_key` | take the next typed character, or `0` (ABI 1.16, [typed keys](#typed-keys)) |
| `prg32_read_mouse` | take the mouse movement since the last call and its buttons (ABI 1.16, [mouse](#mouse)) |
| `prg32_wifi_current_mode` | return the active Wi-Fi mode enum |
| `prg32_wifi_current_ip` | return the current IP display string |
| `prg32_wifi_current_ssid` | return the current AP or infrastructure SSID |
| `prg32_multiplayer_init` | initialize the multiplayer service |
| `prg32_multiplayer_available` | return whether cartridge multiplayer can be used |
| `prg32_multiplayer_join` | join peers with the same cartridge signature |
| `prg32_multiplayer_leave` | leave the current multiplayer room |
| `prg32_multiplayer_tick` | service periodic multiplayer sends and peer expiry |
| `prg32_multiplayer_set_local_state` | publish local player position and sprite status |
| `prg32_multiplayer_set_input` | publish local player input |
| `prg32_multiplayer_get_peer_count` | return visible peer count |
| `prg32_multiplayer_get_peer` | copy one peer snapshot |
| `prg32_multiplayer_local_player_id` | return the player ID the server confirmed, or 0 before admission (ABI 1.7) |
| `prg32_cart_default_slot` | return the saved default cartridge slot, or `-1` |
| `prg32_cart_set_default_slot` | save a default cartridge slot, or clear with `-1` |
| `prg32_cart_select_default` | load the saved default cartridge; called by a cartridge, it happens when the current entry point returns |
| `prg32_score_player_get` | copy the current scoreboard player name |
| `prg32_score_player_set` | set the current scoreboard player name |
| `prg32_score_player_prompt` | show the on-screen player-name entry UI |
| `prg32_score_submit_current_player` | submit a score for the current player |
| `prg32_score_sync_remote` | retry pending local scores against the configured Cartridge Store |
| `prg32_score_count` | count local scoreboard records, optionally by game |
| `prg32_score_get` | copy one local scoreboard record |
| `prg32_scoreboard_show` | show the built-in local scoreboard screen |
| `prg32_perf_now_us` | return the monotonic microsecond timer used for benchmark intervals |
| `prg32_perf_begin` | begin one cartridge-defined performance suite |
| `prg32_perf_case_begin` | begin one named case and reserve its temporary observations |
| `prg32_perf_record` | submit one update/draw/present timing observation |
| `prg32_perf_case_end` | aggregate the active case and release its temporary array |
| `prg32_perf_end` | finalize a suite and publish its compact result |
| `prg32_perf_abort` | terminate a suite and release active temporary storage |
| `prg32_perf_get_state` | copy lifecycle and heap checkpoints into a versioned structure |
| `prg32_perf_get_summary` | copy the completed suite-wide aggregate |
| `prg32_performance_test_run` | run the unattended multi-screen setup benchmark |
| `prg32_performance_has_results` | return nonzero when onboard benchmark results are available |
| `prg32_performance_summary` | copy the latest benchmark summary into a caller-provided struct |

`PRG32_BTN_SELECT` is the classroom-facing name for the select button.
`PRG32_BTN_START` remains an alias for existing code.

## Typed Keys

`uint16_t prg32_read_key(void)` returns the next character typed on a
keyboard, oldest first, or `PRG32_KEY_NONE` (0) when none is waiting. It never
blocks, so a cartridge reads every waiting key once per frame:

```c
uint16_t key;
while ((key = prg32_read_key()) != PRG32_KEY_NONE) {
    if (key == PRG32_KEY_BACKSPACE) {
        /* remove the last character */
    } else if (key == PRG32_KEY_ENTER) {
        /* accept the line */
    } else if (key >= 32 && key < 127) {
        /* append the character */
    }
}
```

| Value | Key |
|---|---|
| 32..126 | printable ASCII, with Shift and Caps Lock applied (US layout) |
| `PRG32_KEY_ENTER` (10) | Enter, Return, keypad Enter |
| `PRG32_KEY_BACKSPACE` (8) | Backspace |
| `PRG32_KEY_TAB` (9) | Tab |
| `PRG32_KEY_ESCAPE` (27) | Escape |
| `PRG32_KEY_DELETE` (127) | Delete (forward delete) |

Since ABI 1.20 (feature `PRG32_FEATURE_KEY_MODIFIERS`), a key typed on a USB
keyboard while Ctrl or Alt (either side) is held carries them in the high
byte: `PRG32_KEY_MOD_CTRL` (`0x0100`) and `PRG32_KEY_MOD_ALT` (`0x0200`), both
for Ctrl+Alt. The low byte, `key & PRG32_KEY_CHAR_MASK`, is the character of
the table above, with Shift already in it: Ctrl+Shift+C is
`PRG32_KEY_MOD_CTRL | 'C'`. Ctrl or Alt alone types nothing. The QEMU keyboard
and the TYPE message add no modifiers. A cartridge that compares the whole
value, as the loop above does, ignores a key typed with Ctrl or Alt;
one that wants it tests the bits:

```c
if (key == (PRG32_KEY_MOD_CTRL | 's')) {
    /* Ctrl+S: save */
}
```

Firmware older than ABI 1.20 returns the character alone. Other values above
127 are reserved. A key types once when pressed, with no repeat.
Keys that type nothing (arrows, function keys, the modifiers alone) are not
returned, but every key still presses its button in `prg32_input_read()`, so
a game can read both. Up to 32 characters wait; when a cartridge does not
read them, later ones are dropped. Keys typed before a cartridge starts (in a
menu or for the last cartridge) are dropped when it loads.

| Target | Source |
|---|---|
| QEMU | the computer's keyboard in the terminal ([QEMU input](../usage/qemu.md#input-and-controls)) |
| ESP32-P4 | a USB keyboard ([USB keyboards and mice](../hardware/usb_keyboard_mouse.md#typed-characters)) |
| ESP32-C6 | no keyboard |
| Every target | text sent by a host with the device protocol's [TYPE message](usb_protocol.md#type-messages) (`prg32 ... type`), since 2026-12-06; it presses no button |

Without a source the call returns `0`.

Build a cartridge that calls it with `--required-feature read_key`: firmware
older than ABI 1.16 then refuses to load it instead of jumping past its table.

## Mouse

`int prg32_read_mouse(prg32_mouse_t *mouse)` fills `*mouse` and returns 1
while a mouse is connected; without one it returns 0 and zeroes `*mouse`.

```c
typedef struct {
    int16_t dx;      /* counts moved right since the last call (- left) */
    int16_t dy;      /* counts moved toward you, down the screen (- up) */
    int8_t wheel;    /* wheel counts away from you, scrolling up (- down) */
    uint8_t buttons; /* PRG32_MOUSE_LEFT | _RIGHT | _MIDDLE | _BACK | _FORWARD */
} prg32_mouse_t;
```

`dx`, `dy`, and `wheel` are the movement since the last call, added up over
every report the mouse sent in between, so a cartridge that calls it once a
frame loses none. Movement beyond the field's range (±32767, ±127) stays for
the next call. The wheel counts are the mouse's own: most mice send one per
notch, but some send several (a wireless receiver checked on the ESP32-P4
sends 5 to 11 counts in a burst for each turn), so scale them, or act on
the sign. `buttons` is the buttons down now, as the mouse reports them: on
some mice the wheel click is not button 3 (that receiver sends button 2).
With several mice the movement of all of them adds up and their buttons
combine. `prg32_read_mouse(NULL)`
only tells whether a mouse is connected and takes no movement. Movement made
before a cartridge starts is dropped when it loads.

A cursor that follows the mouse:

```c
static int cursor_x = 160, cursor_y = 120;

void game_update(void) {
    prg32_mouse_t mouse;
    if (prg32_read_mouse(&mouse)) {
        cursor_x += mouse.dx;
        cursor_y += mouse.dy;
        /* keep the cursor on the screen */
        if (cursor_x < 0) cursor_x = 0;
        if (cursor_x >= PRG32_LCD_W) cursor_x = PRG32_LCD_W - 1;
        if (cursor_y < 0) cursor_y = 0;
        if (cursor_y >= PRG32_LCD_H) cursor_y = PRG32_LCD_H - 1;
        if (mouse.buttons & PRG32_MOUSE_LEFT) {
            /* click at the cursor */
        }
    }
}
```

The counts are the mouse's own: how far one count is depends on its
resolution (on an 800 dpi mouse, about 0.03 mm). Scale them for the game.
The mouse also keeps moving the stick axes and pressing its
[buttons](../hardware/usb_keyboard_mouse.md#mouse) in `prg32_input_read()`,
so menus and games without mouse code still work with it.

| Target | Source |
|---|---|
| ESP32-P4 | a USB mouse ([USB keyboards and mice](../hardware/usb_keyboard_mouse.md#mouse)) |
| ESP32-C6, QEMU | none: always `0` |

Build a cartridge that calls it with `--required-feature read_mouse`.

## Files on the microSD Card

ABI 1.19, feature `PRG32_FEATURE_SD_FILES`. A cartridge can keep files of its
own on the microSD card: levels it loads, logs, screenshots, anything larger
than a [save](save_abi.md). The card, its folders and its limits are in
[microSD card](../hardware/sd_card.md).

```c
int prg32_sd_available(void);                         /* 1: a card is mounted */
int prg32_sd_open(const char *name, uint32_t mode);   /* handle 0..3, or error */
int prg32_sd_read(int handle, void *buffer, uint32_t size);      /* bytes read */
int prg32_sd_eof(int handle);                         /* 1: a read hit the end (ABI 1.20) */
int prg32_sd_write(int handle, const void *data, uint32_t size); /* bytes written */
int prg32_sd_seek(int handle, uint32_t offset);       /* from the file's start */
int prg32_sd_close(int handle);                       /* flushes to the card */
int prg32_sd_size(const char *name);                  /* bytes, or error */
int prg32_sd_delete(const char *name);
int prg32_sd_list(uint32_t index, char *name, uint32_t capacity); /* file size */
```

- **Names** are file names, not paths: 1 to 32 characters from `A-Z a-z 0-9 .
  _ -`, not starting with `.`, and not a Windows device name (`CON`, `NUL`,
  `COM1`, ...). Every name is in the cartridge's own folder,
  `PRG32/DATA/<application id>/`, so a cartridge cannot reach another's
  files. FAT compares names without case: `Level.txt` and `LEVEL.TXT` are one
  file.
- **Modes**: `PRG32_SD_READ` (0) reads an existing file, `PRG32_SD_WRITE` (1)
  creates or empties it, `PRG32_SD_APPEND` (2) creates it or writes at its
  end. A handle reads or writes, never both.
- **Handles**: up to `PRG32_SD_MAX_OPEN` (4) files open at once. They are
  closed for the cartridge when another cartridge loads or it is unloaded, but
  only `prg32_sd_close()` promises the data reached the card.
- **Read and write** return the bytes moved; `prg32_sd_read` returns 0 at the
  end of the file. A write either writes everything or returns an error
  (`PRG32_SD_ERR_FULL` when the card is full); part of it may be in the file
  then.
- **End of file** (ABI 1.20, `prg32_sd_eof`): 1 once a read of a file opened
  for reading stopped at its end, that is returned fewer bytes than asked (or
  0), as C's `feof()`; 0 before, also when the position is at the end but no
  read has tried past it. `prg32_sd_seek()` clears it. A file opened for
  writing gives `PRG32_SD_ERR_INVALID`.
- **List** copies the name of the folder's file number `index` (0, 1, ... in
  the card's directory order, which changes only when files do) into `name`
  and returns that file's size; `PRG32_SD_ERR_NOT_FOUND` past the last file,
  `PRG32_SD_ERR_INVALID` when `capacity` is too small
  (`PRG32_SD_NAME_MAX + 1` is enough). Files a computer put there with names
  outside the rules are not listed.
- **Size** returns at most `INT_MAX` (2 GiB - 1), for a larger file too;
  FAT32 files are at most 4 GiB.

| Error | Value | Meaning |
|---|---|---|
| `PRG32_SD_ERR_UNAVAILABLE` | -1 | No card mounted, or no card slot on this target |
| `PRG32_SD_ERR_NAME` | -2 | The name breaks the rules above |
| `PRG32_SD_ERR_NOT_FOUND` | -3 | No such file (or past the last file in `list`) |
| `PRG32_SD_ERR_HANDLE` | -4 | Not an open handle |
| `PRG32_SD_ERR_TOO_MANY` | -5 | Four files are open already |
| `PRG32_SD_ERR_IO` | -6 | The card failed |
| `PRG32_SD_ERR_FULL` | -7 | The card is full |
| `PRG32_SD_ERR_INVALID` | -8 | A bad argument: a NULL pointer, an unknown mode, reading a handle opened for writing or the reverse, deleting a file that is open |

A cartridge that writes a high-score table:

```c
static void save_scores(const uint32_t *scores, uint32_t count) {
    if (!prg32_sd_available()) {
        return; /* no card: keep using the save slots */
    }
    int f = prg32_sd_open("scores.bin", PRG32_SD_WRITE);
    if (f < 0) {
        return;
    }
    prg32_sd_write(f, scores, count * sizeof(scores[0]));
    prg32_sd_close(f);
}
```

The files are plain files on a FAT card, so a computer reads them in
`PRG32/DATA/<application id>/`. Cartridges should still treat the card as
optional and check `prg32_sd_available()`.

| Target | Behaviour |
|---|---|
| ESP32-P4 (`p4devkit1_ili9341`) | Files on the card (not yet run with a card: see [microSD card](../hardware/sd_card.md)) |
| ESP32-C6, QEMU | No card slot: `prg32_sd_available()` returns 0, the others `PRG32_SD_ERR_UNAVAILABLE` |
| PRG32-QT, PRG32-iOS | Not added yet (follow-up in their repositories) |

## Cartridges on the microSD Card

ABI 1.21, feature `PRG32_FEATURE_SD_CARTS`. For a cartridge that starts others,
such as a desktop or a menu: the cartridges a player copied to `PRG32/CARTS`
of the [microSD card](../hardware/sd_card.md).

```c
int prg32_cart_card_list(uint32_t index, char *name, uint32_t capacity); /* file size */
int prg32_cart_card_run(const char *name);
```

- **List** copies the file name of cartridge number `index` (0, 1, ... in the
  card's directory order) and returns its size; `PRG32_SD_ERR_NOT_FOUND` past
  the last one. `PRG32_CART_CARD_NAME_MAX` (64) bytes are enough for any name.
  Index 0 first mounts a card that was inserted after the console started, so
  do not call it every frame.
- **Run** reads the file into PSRAM and checks it like setup's RUN FROM CARD,
  then returns 0. The caller is replaced once its `init`, `update` or `draw`
  returns. After an error it keeps running: `PRG32_SD_ERR_INVALID` means that
  this firmware cannot run the file.
- Both return the [`PRG32_SD_ERR_*`](#files-on-the-microsd-card) values and
  may take tens of milliseconds. Targets without a card slot answer
  `PRG32_SD_ERR_UNAVAILABLE`.

Build with `--required-feature sd_carts`.

## Icons of Stored Cartridges

ABI 1.22, feature `PRG32_FEATURE_CART_ICON`. For a cartridge that shows others:
the picture packaged with a stored cartridge, its
[`ICON` block](cartridges.md).

```c
int prg32_cart_icon_read(uint8_t slot, uint32_t offset, void *buffer, uint32_t size);
```

It copies up to `size` bytes of the icon file from `offset` into `buffer` and
returns how many, 0 past the end. The bytes are the file as packaged, a PNG or
a JPEG of any size: the cartridge decodes it. It returns -1 when the slot is
empty, does not exist, or holds a cartridge without an icon, so a `size` of 0
asks whether there is one. Each call finds the icon again in flash: read
pieces of a few hundred bytes or more, and keep the decoded picture.

Build with `--required-feature cart_icon`.

## Web Requests

ABI 1.21, feature `PRG32_FEATURE_WEB`. One HTTP or HTTPS `GET` at a time, done
in the background while the cartridge keeps drawing.

```c
int prg32_web_get(const char *url);                /* 0: started, or an error */
int prg32_web_status(void);                        /* 0: running; HTTP status; error */
int prg32_web_size(void);                          /* bytes of the finished body */
int prg32_web_read(uint32_t offset, void *buffer, uint32_t size); /* bytes copied */
int prg32_web_url(char *url, uint32_t capacity);   /* the address after redirects */
void prg32_web_close(void);                        /* forget it, free the body */
int prg32_store_install(const char *id, const char *version, int slot);
```

- **Address**: `http://`, `https://`, or `store:/path` for a path of the
  console's own [Cartridge Store](../usage/network.md), for example
  `store:/api/games?limit=6&page=1`. At most 255 printable ASCII characters
  without spaces. Up to five redirects are followed.
- **HTTPS** certificates are checked against ESP-IDF's certificate bundle.
- **Body**: at most `PRG32_WEB_BODY_MAX`, 256 KB on targets with PSRAM and
  48 KB elsewhere (16 KB until 2026-12-25, too little for a page of the Store's
  catalog). Without PSRAM the body shares the heap with the game and the
  network: `PRG32_WEB_ERR_MEMORY` means it would have left less than 12 KB
  ([memory](../hardware/memory.md#cartridge-web-requests)). The firmware keeps
  the body until the next request, so a cartridge can read it in pieces; close
  the request when done to give the memory back.
- **One request**: a new one closes the one before. While the network is still
  giving up a closed request, the next `prg32_web_get()` answers
  `PRG32_WEB_ERR_BUSY`: call it again in a later frame. Loading another
  cartridge closes the request.
- **Install** downloads a Store game by its catalog `id` and version into a
  flash slot, or onto the microSD card with `PRG32_STORE_TO_CARD` (-1). Only
  an **empty** slot is taken: replacing a game stays with setup's Store
  screen. Status 200 means installed; otherwise the body is a short reason. An
  installation that has started runs to its end after `prg32_web_close()`.

> [!WARNING]
> A cartridge with this feature can send a `GET` to any address the console
> can reach, devices of the local network included. Requests carry no
> credentials of the console. Install only cartridges you trust.

| Error | Value | Meaning |
|---|---|---|
| `PRG32_WEB_ERR_IDLE` | -1 | No request, or it is not finished |
| `PRG32_WEB_ERR_URL` | -2 | Not an address (or Store id) these calls take |
| `PRG32_WEB_ERR_BUSY` | -3 | The last request is still being given up |
| `PRG32_WEB_ERR_CONNECT` | -4 | No network, no such host, or no answer |
| `PRG32_WEB_ERR_IO` | -5 | The answer broke off |
| `PRG32_WEB_ERR_TOO_LARGE` | -6 | Body or address larger than its limit |
| `PRG32_WEB_ERR_MEMORY` | -7 | The console is out of memory |
| `PRG32_WEB_ERR_SLOT` | -8 | The slot is in use, or no card is mounted |
| `PRG32_WEB_ERR_CARTRIDGE` | -9 | The Store's cartridge was refused |

```c
void game_init(void) { prg32_web_get("https://example.org/news.txt"); }
void game_update(void) {
    static char text[512];
    static int done;
    if (!done && prg32_web_status() != 0) {
        done = 1;
        int n = prg32_web_status() == 200 ? prg32_web_read(0, text, sizeof(text) - 1) : 0;
        text[n > 0 ? n : 0] = '\0';
    }
}
```

Build with `--required-feature web`.
