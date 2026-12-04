# Audio Engine Reference

This page specifies what the PRG32 audio engine computes, number by number,
so that every target and host engine can produce the same sound from the same
cartridge. It is the Phase D inventory of the
[unified platform plan](../roadmap/unified_platform_plan.md) (AUD-01): the
legacy engine as it is, plus the changes Phase D made so far: the
[logical audio clock](#logical-audio-clock) (increment 1), one engine rate
with an [output stage](#output-stage) that resamples and counts underruns
(increment 2), its [anti-aliasing filter](#anti-aliasing-filter)
(increment 3), [sample-accurate events](#logical-audio-clock)
(increment 4),
[16-bit samples and interpolation](#16-bit-samples-and-interpolation)
(increment 5), [buses and lost voices](#buses-and-lost-voices)
(increment 6), [scheduled commands](#scheduled-commands) (increment 7), and
[voices and reserves](#voices-and-reserves) (increment 8).

For how to use the API, read [audio polyphony](audio_polyphony.md),
[notes and instruments](audio_note_internals.md), and the
[audio tools guide](../tools/audio.md). For the tracker's control flow, read
[track internals](audio_track_internals.md). The
[golden vectors](golden_vectors.md) check everything stated here.

## Where It Runs

The engine is plain C in `components/prg32_audio/` with no target
conditionals: `audio_mixer.c` (voices, mixing, clock, render step),
`audio_synth.c` (oscillators, envelope, filter), `audio_tracker.c`, and
`audio_assets.c` (registration, `AUD0` loading, the default instrument). The
host golden harness compiles these four files unchanged. `audio.c` is the
platform part: the audio task, the lock, and the output (I2S, or QEMU's UART);
`audio_i2s.c` also counts the output buffers and underruns.

| Target | Engine rate | Output rate | Voices | Output frames per buffer | Buffer time | Output |
|---|---:|---:|---:|---:|---:|---|
| ESP32-C3 QEMU (reference) | 22050 Hz | 22050 Hz | 8 | 441 | 20 ms | UART to the host player |
| ESP32-C6, every profile | 22050 Hz | 22050 Hz | 8 | 128 | 5.805 ms | I2S to MAX98357A |
| ESP32-P4 (bring-up) | 22050 Hz | 16000 Hz (resampled) | 8 | 128 | 8 ms | I2S to the ES8311 codec |

The engine rate is `PRG32_AUDIO_ENGINE_RATE` (22050 Hz, in
`include/prg32_audio_stats.h`), the same on every target. The output rate is
`CONFIG_PRG32_AUDIO_SAMPLE_RATE` and the voice count
`CONFIG_PRG32_AUDIO_MAX_VOICES`, both from `profiles/sdkconfig.defaults*`; the
Kconfig default of 6 voices applies only to a build without the profiles. The
output buffer size is `PRG32_AUDIO_MIX_FRAMES` in `audio_config.h`. A
`sample_rate` passed to `prg32_audio_init()` selects the output rate too; the
engine still runs at 22050 Hz.

## Logical Audio Clock

Engine time is the number of frames rendered, never a wall clock. Every audio
task runs the same step, `prg32_audio_render(buffer, frames)`. The clock
(`prg32_audio_clock_advance`) adds `frames x 1000` to the remainder kept from
the last call, counts the whole milliseconds at the sample rate, and keeps the
rest. After `N` frames in any mix of buffer sizes the engine has advanced
exactly `floor(N x 1000 / sample_rate)` ms.

**Sample-accurate events (Phase D increment 4, 2026-12-04).** While a track
plays, a timed note (`prg32_audio_note`) waits, or (since increment 7) a
[scheduled call](#scheduled-commands) is queued, the step mixes the buffer in
pieces that end at millisecond boundaries:

1. Mix the frames up to the next boundary: `ceil((sample_rate - remainder) /
   1000)` frames, 1 to 23 at 22050 Hz, or the rest of the buffer if that is
   fewer.
2. Advance the clock over them.
3. Step the tracker and the timed notes by the milliseconds that completed,
   then run the scheduled calls now due.

An event due at engine millisecond `m` therefore acts from frame
`ceil(m x sample_rate / 1000)`, the first frame of that millisecond, whatever
the buffer size. When nothing waits for time, the buffer is mixed in one
piece. Splitting a mix changes no sample, so **every buffer size renders the
same PCM**: QEMU's 441 frames, the boards' 128-frame engine blocks, and any
other.

Before increment 4, time came first: the step advanced the clock by the whole
buffer, stepped, then mixed, so an event ran at the first frame of the buffer
in which its millisecond fell. That was up to one buffer early: 20 ms on QEMU,
5.8 ms on the boards. The PCM therefore depended on the buffer size, up to
19.0 ms of event time between QEMU and the ESP32-C6 cadence. Every vector with
a track or a timed note changed with increment 4 (13 of 71; the
[evidence](../../evidence/phase-d-inc4-2026-12-04/checks.txt) lists them).
Notes and calls a cartridge makes are not stamped. They act from the next
piece the audio task mixes, as before.

The tracker rules themselves did not change. Ticks count from the start of the
track. An event runs at the end of the last tick of its delta. The events
before the first wait run at millisecond 1, because the tracker steps only
when time has passed.

On QEMU a buffer is exactly 20 ms, as before. The I2S DMA queue paces the
boards: a write blocks until the codec has played a buffer. Without I2S, the
task sleeps about one buffer, at least one tick.

**Change in Phase D increment 1 (2026-12-04).** Before it, the ESP32-C6 and
ESP32-P4 task stepped the tracker by elapsed `esp_timer` milliseconds and
dropped the sub-millisecond rest of every step. At 22050 Hz a 5.805 ms buffer
counted as 5 ms, so music ran at about 86% of its tempo (the Bach demo's track
took 1.160 times as long in the host model below) and at another speed than on
QEMU. Now the boards play at the authored tempo, the same as QEMU. The QEMU
output did not change by one sample.

The golden harness plays the Bach demo track for 10 s in five cadences
(`tests/golden/expected/audio_clock.txt`):

- one frame per render;
- QEMU's 441 frames;
- the boards' 128 frames;
- 97 frames, which no millisecond boundary divides;
- the pre-increment 1 ESP32-C6 stepping.

It fails if the clock gains or loses a millisecond, or if any of the 441-,
128- and 97-frame cadences differs by one sample from the one-frame render. It
also fails if a tracker event is not on the frame given by a schedule computed
separately from the tracker rules above. All 339 events of the 10 s match.
Until increment 4 the check allowed 21 ms; the measured differences were
19.0 ms (ESP32-C6 cadence) and 16.0 ms (ESP32-P4 cadence).

**Timed on the targets (2026-12-04).** A 20.000 s probe track
([evidence](../../evidence/phase-d-inc1-2026-12-04/board_checks.txt)) took
19.976 to 19.994 s on QEMU, 19.995 to 19.999 s on an ESP32-C6 `pcb1` board,
and 19.988 to 19.994 s on the ESP32-P4 (bring-up). With the old stepping the
same board took 23.200 s (86% tempo, as the host model predicted) and the P4
20.837 s (96%). The times are host timestamps of console lines; nobody
listened to the output for this check.

**Again after increment 6 (2026-12-04).** Both boards ran firmware 4872343
([evidence](../../evidence/phase-d-boards-2026-12-04/checks.txt)). Over 60 s
the engine rendered 22047 to 22049 frames per second of host time (99.99%,
within the ±0.06% timing error) on both, with no underrun while tracks
played. A console line is printed when its audio is rendered, not when it is
heard. Loading a cartridge maps flash, which stalls the audio task while the
I2S queue keeps playing, so the engine is less far ahead of the speaker at
init than 20 s later. The probe started at init therefore read 19.85 to
19.98 s. Started 180 frames after load, it read 19.999 to 20.006 s on both
boards. The heard tempo is exact; time a board from a late start.

QEMU's [audio frame clock](../usage/qemu.md#qemu-audio-uart-redirection), which
lets a cartridge's frames decide when buffers are rendered, works on top of
this step and is unchanged.

## Output Stage

Phase D increment 2 (2026-12-04). The engine renders at one logical rate,
22050 Hz, on every target. Every audio task writes the buffers of
`prg32_audio_render_output(buffer, frames)`, `frames` frames at the output
rate:

- **Output rate equal to the engine rate** (QEMU, the ESP32-C6): the call is
  `prg32_audio_render()` itself. The PCM is the same as before, sample for
  sample.
- **Other output rates** (the ESP32-P4's ES8311 at 16 kHz): the engine
  renders blocks of `PRG32_AUDIO_ENGINE_BLOCK_FRAMES` (128) frames as the
  resampler needs them, the same blocks as the ESP32-C6's buffers, so tracker
  events and timed notes fall on the same engine frames on both boards. Output
  frame `k` of each channel is a linear interpolation between engine frames:

```text
n = floor(k x 22050 / out)        r = (k x 22050) mod out
w = floor(r x 65536 / out)        Q16 weight, 0 <= w < 65536
y = x[n] + ((x[n+1] - x[n]) x w >> 16)     64-bit product; >> rounds down
```

The position is kept as an exact fraction (`phase = r`), so it never drifts.
`y` lies between two engine samples and needs no clamp. Below the engine rate,
`x` is the engine stream after the [anti-aliasing filter](#anti-aliasing-filter).
A mode change (`prg32_audio_set_mode`) restarts the resampler from a fresh
engine block, with the filter's history cleared.

### Anti-Aliasing Filter

Increment 3 (2026-12-04). Engine content above half the output rate (8 kHz at
the P4's 16 kHz) would fold back into the audible band when the resampler
drops frames. Below the engine rate every engine frame therefore passes a
low-pass filter first:

```text
y[n] = clamp16((sum over i = 0..46 of h[i] x[n - i] + 2^14) >> 15)
```

- `h` is one of three Q15 tables in `components/prg32_audio/audio_output_fir.h`,
  written by `tools/prg32_audio_fir.py`: Kaiser-windowed sinc filters, 47 taps
  (23 frames of delay, about 1 ms), shape 5.65, for the output bands 8000,
  11025, and 16000 Hz, each cut off at half its band. An output rate uses the
  table of the largest band not above it (the 8000 Hz table below 8000 Hz); at
  or above the engine rate there is no filter, so QEMU and the ESP32-C6 are
  unchanged.
- Every table sums to exactly 32768 (unity gain at DC) and is symmetric
  (linear phase). The design is flat within 0.1 dB up to 1 kHz below the
  cut-off and at least 55 dB down from 1 kHz above it, which is where content
  starts to fold back into the band below that point
  (`tests/test_prg32_wav_import.py` checks both, and that the header matches
  the generator).
- The sum is 64-bit: the 16 kHz table's taps add up to 67244 in magnitude,
  so 32 bits could overflow. The shift rounds half up (toward minus infinity
  after adding 2^14); `clamp16` saturates the overshoot of a full-scale step.
- The history starts from silence and is per channel.

The golden harness filters the engine stream with a separate direct
convolution and checks every output sample at 8, 12, and 16 kHz.

Before increment 2 the ESP32-P4 ran the whole engine at 16 kHz, so envelope
times, synth pitch steps, and filter response were computed for another rate
than on the other targets (finding 7 below), and its tracker events fell on
other buffers.

**Counters.** `prg32_audio_get_stats()` (`include/prg32_audio_stats.h`, for the
firmware only, not in the cartridge ABI) reports the engine and output rates,
the engine frames rendered since `prg32_audio_init()`, the buffers written to
I2S, and the underruns. An underrun is counted when the I2S DMA finishes a
buffer while every other DMA buffer is already waiting to be refilled: the
audio task did not write in time and the DMA plays an old buffer again,
heard as a repeated fragment or a buzz. Counting starts with the first buffer
written. QEMU has no DMA, so it reports 0 for both I2S counters. The board's
`/api/runtime` shows them in its `audio` object ([API](api.md)), and the boot
capability line ends with `engine=22050`.

## Numbers

All arithmetic is integer. `>>` on a negative value is an arithmetic shift
(division rounded toward minus infinity) on every supported compiler; `/` in C
rounds toward zero. Both matter for bit-exact host engines.

### PCM Samples

- Source samples are unsigned 8-bit unless flagged 16-bit
  ([below](#16-bit-samples-and-interpolation)). An 8-bit sample becomes
  signed 16-bit as `(s - 128) x 256`.
- Pitch is Q10: 1024 (`PRG32_AUDIO_PITCH_BASE`) plays the sample at its own
  rate; 0 means 1024. The step is `pitch x 65536 / 1024`, the position is Q16,
  and the sample read is `data[position >> 16]`: the nearest sample, unless
  the sample is flagged for interpolation.
- A one-shot sample stops when the position passes its length. A looped
  sample jumps back by `loop_end - loop_start` whenever the position reaches
  `loop_end`.
- A note on a PCM instrument plays at `note_pitch(note, base_note)`: a Q10
  ratio table per semitone (1024, 1085, 1149, 1218, 1290, 1367, 1448, 1534,
  1625, 1722, 1825, 1933), doubled per octave up and halved per octave down
  (never below 1), clamped to 65535.

### 16-Bit Samples and Interpolation

Added in Phase D increment 5 (2026-12-04) as two sample flags in
`prg32_sample_desc_t.flags`, next to `PRG32_AUDIO_SAMPLE_LOOP` (bit 0). A
sample with neither flag plays exactly as before: no golden vector of the
legacy engine changed.

| Flag | Bit | Meaning |
|---|---|---|
| `PRG32_AUDIO_SAMPLE_PCM16` | 1 | The data is signed 16-bit little-endian, two bytes per sample. `length`, `loop_start`, and `loop_end` still count samples. The value is used as it is, with no `- 128` or `x 256` |
| `PRG32_AUDIO_SAMPLE_INTERPOLATE` | 2 | Linear interpolation instead of the nearest sample, for 8-bit and 16-bit data |

The interpolated value, with `a` the sample at `i = position >> 16`, `b` the
next one, and `frac = position & 0xffff`:

```text
w = frac >> 1                       Q15 weight
y = a + ((b - a) x w >> 15)         the shift rounds toward minus infinity
```

Halving the fraction keeps `(b - a) x w` below 2^31 for any two 16-bit values
(at most 65535 x 32767), so the mixer needs no 64-bit multiply. `b` is sample
`i + 1`. When `i + 1` reaches the end of a valid loop it is `loop_start`; at
the end of a one-shot sample it is `a` itself (no extrapolation). `y` then
goes through the [gains](#mixing) like any sample.

The loader checks the data of a 16-bit sample at two bytes per sample, and
refuses a length whose byte count would wrap. Firmware older than increment 5
ignores both flags. It would read 16-bit data as twice as many 8-bit samples,
so a cartridge with a 16-bit sample requires the feature bit
`PRG32_FEATURE_AUDIO_PCM16` (`1 << 10`), and such firmware refuses it.
`python3 -m prg32 cartridge build` adds the bit when the AUDIO block holds a
16-bit sample. Interpolation alone needs no feature: older firmware plays the
nearest sample instead.

The golden harness checks every frame of seven single-voice cases against a
reference written from these formulas (`audio_pcm16.txt`):

- 16-bit nearest, one-shot and looped;
- 16-bit interpolated, looped and one-shot, and at the highest pitch;
- 8-bit interpolated, at two pitches.

It also checks the loader's byte counts. Three mutations stop it: a weight
shifted by 16 instead of 15, no loop wrap, and swapped bytes. Tool side:
[16-bit samples](../tools/audio.md#16-bit-samples).

### Procedural Synth

- Phase is a 32-bit accumulator. The increment for MIDI note `n` is
  `(f0[n mod 12] << (n / 12) << 16) / sample_rate`, where `f0` is the Q16
  frequency of octave 0 (535808 = 8.1758 Hz for C) and the shifted value is
  clamped to 32 bits.
- Triangle, saw, and pulse produce signed 16-bit values from the phase. The
  pulse is high while `phase < (pw + 1) x 2^32 / 17`, `pw` being the 4-bit
  pulse width.
- Noise is a 23-bit LFSR, seed `0x7ffff8`, feedback bit 22 XOR bit 17,
  clocked once per phase wrap; the output is bits 22..7 minus 32768. Every
  note starts from the seed, so noise is the same on every target at the same
  rate.
- The envelope level is 0..65535 and multiplies the oscillator as
  `(osc x level) >> 16` (64-bit intermediate). A stage of byte value `v`
  lasts `1 + v x v x 2000 / 65025` ms (`v = 0`: no stage), converted to
  samples at the sample rate (at least 1); the per-sample step is the distance
  divided by the samples, rounded up. Sustain level is `sustain x 257`.
  `note_off` starts the release; a zero release stops the voice at once.
- The filter is a two-pole state-variable filter with a 16-entry Q15 cutoff
  table and a 4-entry Q15 damping table (resonance); its state saturates at
  plus or minus 2^22 and its output at the 16-bit limits.

### Mixing

Per voice and frame:

```text
pcm = sample or synth output (signed 16-bit)
pcm = (pcm x voice_volume) >> 8
pcm = (pcm x channel_volume) >> 8
pcm = (pcm x bus_gain) >> 8           the voice's bus; 256 at bus volume 255
pcm = (pcm x master_volume) >> 9      one bit of headroom
```

The bus gain (increment 6) is `v + (v >> 7)` for bus volume `v`: 0 for 0, 256
for 255. At the default 255 the step is an exact identity, so a cartridge that
never sets a bus volume sounds as before
([buses and lost voices](#buses-and-lost-voices)).

Mono sums the voices in 32 bits and saturates the sum to 16 bits once. Stereo
adds `pcm x left_gain / 255` and `pcm x right_gain / 255` to each side, then
saturates each side. The pan law is linear on one side only: for pan `p` in
-64..63, the left gain is 255 for `p <= 0` and `255 - p x 255 / 63` otherwise;
the right gain is 255 for `p >= 0` and `255 - (-p) x 255 / 64` otherwise. Mono
ignores pan.

## Voices and Calls

| Behaviour | Rule |
|---|---|
| Channel given (`note_on`, `note`) | That voice is reset and restarted; a channel at or past the voice count is ignored without a result |
| No channel (`play_sample`) | First inactive voice; when all are busy, **voice 0** is taken (returns 0); -1 only when the sample is missing. With a [reserve](#voices-and-reserves) set, the rules of that section |
| Volume 0 in `note_on` | The instrument's `default_volume` |
| Pan 0 (centre) in `note_on_pan` | The instrument's `default_pan` |
| Starting a voice | Writes its volume and pan into the channel volume and pan |
| `note_off` | Synth: release; PCM: stops at once |
| `prg32_audio_note(..., duration_ms)` | `note_on`, then a timer on the channel counted on the logical clock; at zero, as `note_off` |
| `stop_channel`, `stop_all` | Stop at once, no release |
| Unregistered instrument | The note is ignored |
| Bus of a voice | Tracker `NOTE_ON` and `PLAY_SAMPLE`: music. `play_sample`: SFX. `note_on`, `note`: the channel's bus, SFX unless `prg32_audio_set_channel_bus` changed it |
| Lost voices | Counted, never refused: see [buses and lost voices](#buses-and-lost-voices) |
| Voice count | 8 on the ESP32-C6 and QEMU, 32 on the ESP32-P4 (`CONFIG_PRG32_AUDIO_MAX_VOICES`, `prg32_audio_voice_count()`) |
| `note_at`, `note_off_at`, `play_sample_at` | Queued with an engine millisecond, then as the call above at the first frame of it: see [scheduled commands](#scheduled-commands) |

## Buses and Lost Voices

Added in Phase D increment 6 (2026-12-04), ABI 1.10 with the feature bit
`PRG32_FEATURE_AUDIO_BUSES` (`1 << 11`). The plan asks for music and SFX
buses and for no silent loss of voices. The legacy voice rules above stay as
they are, because cartridges depend on them (COMP-01): what changed is that
every loss is now counted, and a cartridge can ask before it plays.

**Buses.** Every voice belongs to one of two buses, which sit between the
channel volume and the master volume in the [mixing](#mixing) chain:

| Bus | Number | Voices on it |
|---|---:|---|
| `PRG32_AUDIO_BUS_MUSIC` | 0 | Notes and samples the tracker starts; cartridge notes on a channel moved to it |
| `PRG32_AUDIO_BUS_SFX` | 1 | Everything else a cartridge starts: `play_sample`, and `note_on`/`note` on channels left on it (all, by default) |

| Call | Effect |
|---|---|
| `prg32_audio_set_bus_volume(bus, volume)` | Bus volume 0..255 (255 is unity); a bus number of 2 or more does nothing |
| `prg32_audio_set_channel_bus(channel, bus)` | The bus of the notes the cartridge starts on `channel` from now on; a voice already playing keeps its bus. Out-of-range arguments do nothing |
| `prg32_audio_loss_count(kind)` | The counter of one kind below; 0 for an unknown kind |
| `prg32_audio_free_voices()` | Voices not playing, 0..voice count, so a cartridge can skip or delay a sound rather than steal |

A cartridge that plays its music with `prg32_audio_note` or
`prg32_audio_notes` can move those channels to the music bus, and then turn
music and effects up and down separately.

**Lost voices.** A start that cuts another sound, or does not happen, adds one
to a counter:

| Kind | Number | Counted when |
|---|---:|---|
| `PRG32_AUDIO_LOSS_STOLEN` | 0 | `play_sample` found every voice busy and took voice 0 ([finding 1](#findings-in-the-legacy-engine)) |
| `PRG32_AUDIO_LOSS_OVERRIDDEN` | 1 | A start on a channel whose voice was still sounding on the other bus: a tracker note cutting an effect, or a cartridge note cutting the music |
| `PRG32_AUDIO_LOSS_DROPPED` | 2 | A note or sample that did not start: a channel at or past the voice count, an unregistered instrument, a missing sample ([finding 2](#findings-in-the-legacy-engine)) |

A new note on a channel whose voice is on the same bus is how a melody plays,
not a loss, and is not counted. Voices in their release count as sounding.
Bus volumes, channel buses, and the counters return to their power-on values
(255, SFX, 0) when the engine resets and whenever a cartridge loads, so a
cartridge reads its own counts. The firmware's `/api/runtime` shows them as
`voices_stolen`, `voices_overridden`, and `notes_dropped`
([HTTP API](api.md)).

The golden harness checks every counter, the bus of tracker voices, the
out-of-range arguments, and the reset (`audio_buses.txt`). It checks eight bus
volumes, every frame, against a reference with the gain above, and a synth
voice on the music bus at 255 (equal to the SFX bus) and at 0 (silent). It
renders a track and effects while both bus volumes change (`audio_buses_*.pcm`).
Five mutations stop it: a gain without the `v >> 7` term, a steal not counted,
tracker notes on the SFX bus, no bus gain on synth voices, and a same-bus
retrigger counted. Every legacy vector is unchanged.

## Scheduled Commands

Added in Phase D increment 7 (2026-12-04), ABI 1.11 with the feature bit
`PRG32_FEATURE_AUDIO_SCHEDULE` (`1 << 12`). The plan asks for time-stamped
cartridge commands. A call such as `prg32_audio_note` acts in the next piece
of audio the audio task mixes, so when it is heard depends on where the
cartridge's frame falls between two output buffers: up to one buffer late
(5.8 ms on the boards, 20 ms on QEMU). Two notes a frame apart can be 11 ms
apart on one target and 22 ms on another. A scheduled call names the engine
millisecond it is for instead, and acts at the same frame on every target.

| Call | Effect |
|---|---|
| `prg32_audio_clock_ms()` | Engine time: the whole milliseconds the engine has rendered since it started. It wraps after 2^32 ms (49.7 days) |
| `prg32_audio_note_at(at_ms, channel, instrument, note, volume, duration_ms)` | `prg32_audio_note` at engine millisecond `at_ms` |
| `prg32_audio_note_off_at(at_ms, channel)` | `prg32_audio_note_off` at `at_ms` |
| `prg32_audio_play_sample_at(at_ms, sample_id, volume, pitch, pan)` | `prg32_audio_play_sample_pan` at `at_ms` |

The three `_at` calls return 0 when the call is queued and -1 when it is not
(the queue is full, or the engine is not running). What the call does when it
runs, including its bus and the [lost-voice](#buses-and-lost-voices) counts,
is what the immediate call does; a channel past the voice count or a missing
sample is found then, and counted as dropped.

**Timing.** While the queue holds a call, the engine stops its rendering at
every millisecond boundary, as it does for the tracker
([logical audio clock](#logical-audio-clock)), and after the tracker and the
note timers it runs the calls that are due. A call for millisecond `m` so acts
from frame `ceil(m x rate / 1000)`, the first frame of `m`, whatever the
buffer size. Calls due at the same boundary run in time order, then in the
order they were queued. A cartridge keeps its timing by reading the clock
once and adding to it, for example a beat every 125 ms:

```c
uint32_t t = prg32_audio_clock_ms() + 20;   /* leave room for one buffer */
for (int i = 0; i < 8; ++i) {
    prg32_audio_note_at(t + i * 125u, 0, PRG32_DEFAULT_INSTRUMENT_ID, 60 + i, 120, 100);
}
```

**Late calls and a full queue.** Each counts as a lost voice of a new kind:

| Kind | Number | Counted when |
|---|---:|---|
| `PRG32_AUDIO_LOSS_LATE` | 3 | A call queued for a millisecond that has already begun (`at_ms` at or before `prg32_audio_clock_ms()`): it is not refused, and runs at the next millisecond boundary |
| `PRG32_AUDIO_LOSS_QUEUE_FULL` | 4 | A call refused because `PRG32_AUDIO_SCHEDULE_SLOTS` (32) calls are waiting |

Times are compared on the wrapping clock (`(int32_t)(due - now) <= 0`), so a
call up to 24.8 days ahead is read correctly across the wrap.
`prg32_audio_stop_all` and every cartridge load empty the queue, and a load
resets both counters with the others. The firmware's `/api/runtime` shows them
as `scheduled_late` and `scheduled_refused` ([HTTP API](api.md)).

The golden harness checks that a pattern of 24 scheduled notes, samples and
note-offs renders the same PCM with buffers of 441, 128, 97 and 1 frames, mono
and stereo; that 25 calls start on the first frame of their millisecond; the
order of three calls due together; that a late call runs at the next boundary
and is counted; the 33rd call refused; the queue emptied by `stop_all` and the
counters reset by a load; and a call across the clock's wrap
(`audio_schedule.txt`, `audio_schedule_*.pcm`). Six mutations stop it: a call
one millisecond late, no stop at the boundary, reverse order, `stop_all`
keeping the queue, a late call not counted, and a plain unsigned time compare.

## Voices and Reserves

Added in Phase D increment 8 (2026-12-04), ABI 1.12 with the feature bit
`PRG32_FEATURE_AUDIO_VOICES` (`1 << 13`). The plan proposes 8 voices on the
ESP32-C6 and 32 on the ESP32-P4, and asks for no silent loss of the voices a
cartridge relies on. Increment 6 counts every loss; this increment lets a
cartridge prevent the ones between music and effects.

**Voice count.** `CONFIG_PRG32_AUDIO_MAX_VOICES` (1 to 32) is 8 on the
ESP32-C6 and QEMU and 32 on the ESP32-P4 (`profiles/sdkconfig.defaults.esp32p4`).
A cartridge reads it with `prg32_audio_voice_count()`; channels are 0 to that
number minus one. A track keeps to its first 8 channels on every target:

| Tracker command | Channel |
|---|---|
| `NOTE_ON` | `arg0 mod 8` (`PRG32_AUDIO_TRACKER_CHANNELS`; the voice count if it is below 8) |
| `NOTE_OFF`, `SET_VOLUME`, `SET_PAN` | `arg0`; nothing for 8 or more |

That is what every track did when no firmware had more than 8 voices, so a
track sounds the same on 32 voices, and voices 8 to 31 belong to the
cartridge.

| Call | Effect |
|---|---|
| `prg32_audio_voice_count()` | The voices of this firmware |
| `prg32_audio_reserve_voices(bus, count)` | Guarantee `count` voices to a bus; 0 on success, -1 for a bus of 2 or more or when the two reserves would add up to more than the voices (nothing changes) |
| `prg32_audio_bus_voices(bus)` | Voices playing on a bus (voices in their release count); 0 for an unknown bus |

**Reserves.** Both reserves are 0 by default and at every cartridge load. A
bus *owes* the other bus `reserve - playing` voices while the other bus plays
fewer voices than its reserve. A start on bus `B`, where `X` is the other bus:

| Start | Rule |
|---|---|
| Any start | May use a free voice only while the free voices are more than `X` is owed; may cut a voice of `B`, or a voice of `X` only while `X` plays more voices than its reserve |
| `play_sample` (no channel) | The first free voice it may use; otherwise the lowest-numbered voice it may cut, counted as stolen. While `B` plays fewer voices than its own reserve, it cuts only `X`'s voices |
| A named channel (`note_on`, `note`, a tracker `NOTE_ON`) | That channel if the rule allows it, otherwise nothing |
| Tracker `NOTE_OFF` | Does not release a cartridge voice that `X`'s reserve keeps |

A start these rules refuse plays nothing, `play_sample` returns -1, and the
refusal counts as `PRG32_AUDIO_LOSS_RESERVED` (5), shown as `reserve_refused`
in `/api/runtime` ([HTTP API](api.md)). A refused `prg32_audio_note` puts no
timer on the voice it would have replaced.

With both reserves 0 the rules are exactly the legacy ones: a free voice when
there is one, voice 0 when all are busy, any named channel. Because the
reserves never add up to more than the voices, a bus playing fewer voices than
its reserve always gets a voice from `play_sample`: a free one, or one of the
other bus's voices above that bus's reserve. A named channel cannot promise
that, since the channel is fixed: a note on a channel the other bus's reserve
keeps is refused.

```c
/* Music on a track; two effects always play, even over a full orchestra. */
prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 2);
prg32_audio_play_track(0);
...
prg32_audio_play_sample(SFX_JUMP, 200, 1024);   /* never refused, never cut by the music */
```

The golden harness runs every scenario twice, built for 8 and for 32 voices,
and the 32-voice build must render every output byte for byte as the 8-voice
build does when it runs with 8. It checks the calls, a reserve set while the
music fills every voice, the music refused on reserved voices (`note_on`,
`note`, a track's `NOTE_OFF`), free voices kept for the bus they are owed to,
a music reserve keeping `play_sample` off the music, every voice reserved, the
reset at a load, and 20,000 random starts and stops with changing reserves at
8 and 32 voices (`audio_reserve.txt`). With 32 voices it checks `play_sample`
33 times, the tracker's channels, 32 voices sounding at once, and the first
demo track equal on 32 and 8 voices (`audio_voices32.txt`,
`audio_voices32_*.pcm`, `audio_reserve_*.pcm`). Nine mutations stop it.

## Tracker

- A tick is `60000 / (bpm x 4)` ms, a 16th note, in whole milliseconds (125
  ms at 120 BPM). `prg32_audio_set_tempo` clamps to 30..300 BPM; the
  `SET_TEMPO` event takes `arg0` (at most 255), and 0 means 120.
- Only waiting consumes time; delta-0 events run in the same tick. One step
  runs at most 256 events, so a delta-0 `JUMP` to itself cannot hang the task.
- `NOTE_ON` plays on channel `arg0 mod 8` (the voice count if it is below 8;
  [voices and reserves](#voices-and-reserves)), with that channel number as
  the instrument and the channel volume as volume. `NOTE_OFF`, `SET_VOLUME`,
  and `SET_PAN` act on channel `arg0` below 8 only.
  `JUMP` goes to event `arg0 | arg1 << 8`; a target past the end stops the
  track, as do `END` and the last event. Unknown commands are skipped.

## `AUD0` Blocks

`prg32_audio_load_block` refuses a block (returns -1) when it is shorter than
the 40-byte header, the magic is not `AUD0`, the version is not 1,
`header_size` is under 40, `block_size` is larger than the data, a count is
above 64 samples, 32 instruments, or 16 tracks, a table runs past
`block_size`, or the event section starts after the sample data. A block
refused at that point leaves the assets loaded before it. Otherwise the
engine is reset to the default instruments and the block's tables are copied;
a sample or a track that points outside its section then empties the engine
back to the default instruments and the block is refused. The format itself
is in the [audio tools guide](../tools/audio.md).

## Findings in the Legacy Engine

Recorded by the Phase D inventory and kept as they are, because cartridges
may depend on them (COMP-01). The golden vectors record each one, so a later
change will be a visible, documented decision.

1. **Silent voice stealing.** `play_sample` with every voice busy takes voice
   0, whatever it plays. The plan requires no silent loss of baseline voices.
   **Counted since increment 6** (`PRG32_AUDIO_LOSS_STOLEN`); the voice
   taken is still voice 0 unless a cartridge sets a
   [reserve](#voices-and-reserves) (increment 8).
2. **Silent drops.** A note on a channel at or past the voice count, or on an
   unregistered instrument, does nothing and reports nothing. **Counted
   since increment 6** (`PRG32_AUDIO_LOSS_DROPPED`); the call still returns
   nothing.
3. **`prg32_audio_note` with an unregistered instrument** still sets the
   timer on its channel, so the note already playing there stops when the
   timer ends.
4. **`play_sample` changes the channel's mix.** It writes its volume and pan
   into the channel it takes, and later tracker notes on that channel use
   them.
5. **Pan 0 cannot force centre** on an instrument whose default pan is not 0.
6. **Tempo in whole milliseconds.** Tempos that do not divide 15000 are
   slightly fast (130 BPM: 115 ms ticks instead of 115.38).
7. **Sound depended on the sample rate.** Envelope times, synth pitch, and
   filter response are computed per sample rate, so the ESP32-P4 at 16 kHz
   rendered other PCM than the 22.05 kHz targets. **Resolved in increment
   2:** the engine runs at 22050 Hz everywhere and the
   [output stage](#output-stage) resamples. The engine still computes per
   rate, so a future change of the engine rate would change the sound.
8. **Undefined shift.** The PCM conversion was written `(s - 128) << 8`,
   undefined in C for negative values (UBSan reports it). Rewritten as a
   multiply in increment 1; the PCM is unchanged.
9. **The tracker sets the mix of a cartridge voice.** `SET_VOLUME` and
   `SET_PAN` change the channel volume and pan used by whatever voice plays on
   that channel, a cartridge effect too; reserves (increment 8) keep the
   voice but not its mix. Finding 4 is the same coupling the other way.

## Not Done Yet

The rest of Phase D: the common engine (resource handles, scheduled calls
beyond notes, note-offs and samples, a mix of a channel's own; the engine's
own events are sample-accurate since increment 4, 16-bit samples and
interpolation exist since increment 5, buses with counted voice losses since
increment 6, time-stamped cartridge calls with a counted queue since
increment 7, and 32 voices on the ESP32-P4 with per-bus reserves since
increment 8),
external I2S stereo on the boards, MOD playback (licence to be
chosen), and the host engines (PRG32-QT, PRG32-iOS). The SDK's
[WAV import](../tools/audio.md#wav-import) is done (increment 3).
Status: [roadmap](../roadmap/README.md#phase-d-progress).
