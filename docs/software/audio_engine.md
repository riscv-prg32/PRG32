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
(increment 6), [scheduled commands](#scheduled-commands) (increment 7),
[voices and reserves](#voices-and-reserves) (increment 8),
[MOD playback](#mod-playback) (increment 9, completed in increment 12),
[long samples](#long-samples) (increment 10), the
[channel mix per bus](#channel-mix-per-bus) (increment 13), and
[voice handles](#voice-handles) with
[sample lifetime and unload](#sample-lifetime-and-unload) (increment 14),
and the [board PCM self-test](#board-pcm-self-test) that compares a board's
engine with the golden vectors (increment 15, extended to every audio PCM
vector in increment 16).

For an overview of the engine and the MOD player, and of where the audio task
runs among the firmware's tasks and cores, read the
[firmware architecture](firmware_architecture.md#portable-audio-engine).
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
| ESP32-C6, every profile | 22050 Hz | 22050 Hz | 8 | 128 | 5.805 ms | I2S to MAX98357A (or a UDA1334A DAC with `--audio uda1334`) |
| ESP32-P4 | 22050 Hz | 48000 Hz (resampled) | 32 | 128 | 2.667 ms | I2S to the ES8311 codec (or a UDA1334A DAC with `--audio uda1334`) |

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
3. Step the tracker, a playing [MOD](#mod-playback) and the timed notes by
   the milliseconds that completed, then run the scheduled calls now due.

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
and 19.988 to 19.994 s on the ESP32-P4. With the old stepping the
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
- **Other output rates** (the ESP32-P4's ES8311 at 48 kHz since increment 11,
  16 kHz before): the engine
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

**48 kHz on the ESP32-P4 (increment 11, 2026-12-04).** The P4 profile sets
`CONFIG_PRG32_AUDIO_SAMPLE_RATE=48000` (Kconfig range 8000 to 48000). Above the
engine rate the resampler only interpolates, with no filter: each output frame
lies between two engine frames, about 2.18 output frames per engine frame. The
interpolation's response is `sinc^2(f / 22050)`, so the first image of an
engine tone at `f`, at `22050 - f`, is attenuated against the tone by about
53 dB at 1 kHz, 40 dB at 2 kHz, 21 dB at 5 kHz, and 10 dB at 8 kHz (computed
from that response, not measured at the speaker); the tone itself loses
0.06, 0.24, 1.5, and 3.9 dB. The golden harness records the output stage at
48 kHz (`p4_48000`, mono, 10 s) beside the old 16 kHz vector (`p4_cadence`) and
checks every sample at 48 kHz mono and stereo and at 44.1 kHz against the
reference resampler. At 48 kHz MCLK is 256 x fs = 12.288 MHz from the audio
PLL ([ES8311 clock](../hardware/audio.md#esp32-p4-es8311-codec)).

**DMA queue.** A buffer is always 128 frames, so at 48 kHz it lasts 2.667 ms
instead of 8 ms at 16 kHz. `audio_i2s.c` sizes the I2S DMA queue to hold at
least the time of four buffers at the engine rate (23.2 ms, the ESP32-C6's
queue): `ceil(4 x rate / 22050)` buffers, at least 4. That is 4 at 22050 Hz and
below (the C6 and every rate up to the engine rate are unchanged), 8 at
44100 Hz, and 9 at 48000 Hz (24.0 ms, 4608 bytes of DMA memory). Four buffers
at 48 kHz would last only 10.7 ms. A profile may ask for more with the Kconfig option
`PRG32_AUDIO_QUEUE_MIN_MS` (default 0): since Phase F increment 5 the ESP32-P4
asks for 64 ms, 24 buffers (12 KiB of DMA memory), because a 4 KiB sector erase
of its flash stops the audio task for about 45 ms, and since increment 6 the
ESP32-C6 asks for 46 ms, 8 buffers (4 KiB), for its 19 ms sector erase, the
pause after it, and network load
([audio during a compaction](save_abi.md#audio-during-a-compaction)). Every
sound then reaches the codec up to that long after the engine renders it.
QEMU keeps four buffers.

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

**CPU (increment 11).** The stats also report `render_us`, the microseconds the
audio task spent in `prg32_audio_render_output()` since boot (the wait for I2S
left out), and `render_max_us`, its longest single buffer. `render_us` is 32-bit
so that another core reads it whole; it wraps every 71.6 minutes, so a reader
takes the difference of two reads modulo 2^32 and divides it by the time
between them: the task's share of one core. QEMU reports 0 for both.

### Output Gaps

Phase F increments 4 and 5 (2026-12-06). The audio task cannot run while
the flash erases or programs, and the output stage (`audio_i2s.c`) measures
what that costs the output itself, in the stats and `/api/runtime`, since
the output started:

| Field | Meaning |
|---|---|
| `output_gap_max_us` | the longest time between two buffers handed to I2S |
| `output_starved` | writes that found the sound already queued run out |
| `output_starved_us` | how long it had run out, in all: old sound played |

The task keeps the time at which the sound it has queued runs out: each
buffer written adds one buffer's time, and never more than the DMA queue
holds (`prg32_audio_i2s_dma_buffers()` buffers, since a write waits while the
queue is full). A write later than that time counts as starved, for the
difference. This counts a stall that is followed by too slow a refill, which
the time between two writes alone does not; increment 4's first counter did
only that and called the C6's sector erases clean. The measure is good to
about one buffer (5.8 ms at 22050 Hz, 2.7 ms at 48 kHz). QEMU reports 0 for
all three. Under load it reports late writes that are not: in Phase F
increment 7's 30-minute soaks it counted 243 (303.5 ms) on the C6 and 7,176
(413.8 ms) on the P4 with no underrun, because a busy task's write returns
later than the buffer it waited for. Read it with `underruns`, which counts
only a queue that really ran out; `save-audio` fails on underruns alone
since increment 8.

**The I2S interrupt in internal RAM.** Since increment 5 the common profile
sets `CONFIG_I2S_ISR_IRAM_SAFE` and `CONFIG_GDMA_ISR_IRAM_SAFE` (the I2S one
alone leaves the GDMA interrupt that calls the I2S driver in flash). Before,
the interrupt waited out every flash operation, and ESP-IDF's driver then
handed the audio task only the last buffer the DMA had finished: the others
were not refilled before the DMA played them again, and the underrun
counter, an interrupt too, missed the stall. Now each played buffer is
handed back, and `underruns` counts during flash operations as well
([audio during a compaction](save_abi.md#audio-during-a-compaction)).

#### Waiting for a Full Queue

Phase F increment 8 (2026-12-06). `prg32_audio_wait_output_full(max_wait_ms)`
(`include/prg32_audio_output.h`, not part of the cartridge ABI) lets other
firmware give the audio task time to fill its I2S DMA queue: it sleeps one
tick at a time until at most one DMA buffer is free, or the time limit
passes, and returns at once when no I2S output runs (QEMU, audio off). The
save store calls it between the flash operations of a compaction.

The free buffers are counted exactly, from the driver's callbacks
(`audio_i2s.c`): ESP-IDF keeps played buffers in a queue of
`dma_desc_num - 1` entries, adding each one the DMA finishes (`on_sent`)
and dropping the oldest when the queue is full (`on_send_q_ovf`, an
underrun), and each write of one buffer takes one entry. So the free
buffers are the ones sent, less the ones dropped and the ones written, all
counted from the channel's start. A first version took a write that waited
an eighth of a buffer for a full queue; on the ESP32-P4 other tasks
interrupt writes, and it returned early.

### Audio Task Core

Increment 11 (2026-12-04). One audio task runs on every target, at priority
`tskIDLE_PRIORITY + 6` with a 3 KB stack on the boards and 4 KB on QEMU
(`audio.c`). On a chip with two cores
it is pinned to the core chosen by the Kconfig choice
`PRG32_AUDIO_TASK_CORE_CHOICE` in `components/prg32_audio/Kconfig` (menu
PRG32 Audio, "Audio task core"): any core, core 0, or core 1, the default.
The ESP32-P4 profile states core 1 (`CONFIG_PRG32_AUDIO_TASK_CORE_1=y`): the
main task, which runs the cartridge's frames, is on core 0
(`CONFIG_ESP_MAIN_TASK_AFFINITY_CPU0`). The choice is hidden on single-core
chips (`CONFIG_FREERTOS_UNICORE`, the ESP32-C6 and the QEMU ESP32-C3), where
`CONFIG_PRG32_AUDIO_TASK_CORE` is -1 and the task is created with
`tskNO_AFFINITY` as before. `/api/runtime` reports the value as `task_core`.

`render_us` is wall time, so it includes the time the task was preempted on its
core. Measured on 2026-12-04 over 20 s windows
([evidence](../../evidence/phase-d-inc11-2026-12-04/checks.txt)), with increment 8's
voices probe keeping every voice on a filtered pulse note, and the same again
while a host fetched `/api/screenshot.bmp` back to back:

| Board | Output | Task core | Idle | Every voice | Longest buffer | Underruns |
|---|---|---|---:|---:|---:|---:|
| ESP32-P4 | 48000 Hz, 32 voices | 1 | 7.6 % | 58.8 % (57.7 % with HTTP load) | 4.2 ms | 0 |
| ESP32-P4 | 48000 Hz, 32 voices | 0 | 6.6 % | 59.1 % (62.0 % with HTTP load) | 8.1 ms | 0 |
| ESP32-C6 `pcb1` | 22050 Hz, 8 voices | none (one core) | 3.0 % | 35.0 % (38.8 % with HTTP load) | 6.4 ms | 0 |

The percentages are shares of one core. The share hardly depends on the core;
the longest buffer does: on core 0 the task shares its core with the main task
and the network tasks, and its worst buffer was twice as long as on core 1.
Both worst buffers stay within the P4's 24 ms DMA queue (64 ms since Phase F
increment 5), which is why no
underrun was counted; a single buffer's limit is 2.667 ms at 48 kHz, so the
queue, not each buffer, is what absorbs them.

### Optimized Render Loops

The firmware is built with `-Og`, ESP-IDF's default. On the ESP32-P4,
`audio_mixer.c` and `audio_synth.c` are built with `-O2` instead
(Kconfig `CONFIG_PRG32_AUDIO_RENDER_O2`, set in
`profiles/sdkconfig.defaults.esp32p4`, 2026-12-26), because the stress test
failed its 80 % limit on the profile with HDMI and a stereo DAC,
`waveshare_none_esp32p4devkit_lt8912b_uda1334a`. That profile resamples two
channels to 48 kHz, while the DSI output reads its frame buffer from PSRAM.

| ESP32-P4, HDMI and UDA1334A, 32 voices | `-Og` | `-O2` |
|---|---:|---:|
| audio task CPU, no load, 20 s | 82.6 % | 62.0 % |
| audio task CPU, screenshots back to back, 60 s | 87.9 % | 68.6 % |
| underruns | 0 | 0 |

The code is integer, and all 39 outputs of the
[board PCM self-test](#board-pcm-self-test) still equal the golden vectors
([record](../../evidence/full-test-2026-12-26/checks.txt)). The ESP32-C6 (46 %
under load) and QEMU keep `-Og`.

## Numbers

All arithmetic is integer. `>>` on a negative value is an arithmetic shift
(division rounded toward minus infinity) on every supported compiler; `/` in C
rounds toward zero. Both matter for bit-exact host engines.

### PCM Samples

- Source samples are unsigned 8-bit unless flagged 16-bit
  ([below](#16-bit-samples-and-interpolation)). An 8-bit sample becomes
  signed 16-bit as `(s - 128) x 256`.
- Pitch is Q10: 1024 (`PRG32_AUDIO_PITCH_BASE`) plays the sample at its own
  rate; 0 means 1024. The step is `pitch x 65536 / 1024`, the position is Q16
  (32.16 fixed point in 64 bits since increment 10, see
  [long samples](#long-samples)), and the sample read is
  `data[position >> 16]`: the nearest sample, unless the sample is flagged for
  interpolation.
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

### Long Samples

Added in Phase D increment 10 (2026-12-04), feature bit
`PRG32_FEATURE_AUDIO_LONG_SAMPLES` (`1 << 15`), no new ABI entries (the ABI
stays 1.13, hash `0x22f1daae`). It resolves
[finding 10](#findings-in-the-legacy-engine).

A voice's position (`prg32_audio_voice_t.position_fp`) is 32.16 fixed point
in a `uint64_t`; it was a `uint32_t`, so the index `position >> 16` wrapped
to 0 after sample 65535. The rules are the ones above, now for any length:

```text
index = position >> 16                  compared with length in 64 bits
position = position + step              after the sample is read
loop:     while position >= loop_end x 65536:
              position = position - (loop_end - loop_start) x 65536
```

`loop_end x 65536` and the loop length are computed in 64 bits too, so loop
points past 65535 are exact. In closed form, a voice started at position 0
plays frame `k` at `k x step`, folded into `[loop_start, loop_end)` once it
reaches `loop_end`; a one-shot stops on the first frame `k` with
`floor(k x step / 65536) >= length`, `k = ceil(length x 65536 / step)`. The
interpolation weight is still the low 16 bits of the position.

A sample under 65536 samples plays as before: no PCM vector changed. The
32-bit position could also overflow on the last step of a sample shorter
than that, at a high pitch (a 65500-sample one-shot at pitch 65535): it
restarted instead of stopping, and now stops. On RV32 the position add and
compare take a few more instructions per voice and frame; the RAM cost is
8 bytes a voice (see [memory](../hardware/memory.md)).

The engine has no length limit of its own: an AUD0 sample is limited by the
cartridge (128 KiB slot), a MOD sample by its format (65535 words, 131070
bytes), and the [MOD player](#mod-playback) no longer refuses long samples.
Firmware without the feature wraps such a sample, so a cartridge with one
requires `PRG32_FEATURE_AUDIO_LONG_SAMPLES`. `python3 -m prg32 cartridge
build` adds the bit when an AUDIO block holds a sample over 65535 samples
(lengths count samples, 16-bit ones too); a cartridge that passes such a MOD
to `prg32_audio_mod_play` adds it with `--required-feature
audio_long_samples`.

The golden harness (`audio_long.txt`) runs ten single-voice cases frame by
frame (8-bit and 16-bit, nearest and interpolated, one-shot and looped, at
pitches 700 to 65535, lengths 65500 to 131070, a loop across sample 65536)
and two MOD cases (a 131070-byte sample at B-3, without and with a loop of
bytes 65536..131070). At every frame the voice's position and whether it
still plays must equal the closed form above, and the PCM must equal the
16-bit reference. Six mutations stop it, among them the 32-bit position and
the mixer of increment 9. Tool side: [long samples](../tools/audio.md#long-samples).

On the targets, two probe cartridges play through the ABI table a 70000-frame
AUD0 one-shot (it stops on frame 70000, 3174.6 engine ms after the start) and
a module with a 70000-byte sample at B-3 (frame 49175, 2230.2 ms). The probe
sees each stop at its next frame: QEMU 3200 and 2240 ms, the ESP32-C6 `pcb1`
3210 and 2276 ms, the ESP32-P4 3216 and 2275 ms, each within the
longest gap between two of its frames (40 to 75 ms); firmware with 32-bit
positions never stops the first and refuses the second
(`evidence/phase-d-inc10-2026-12-04/`).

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
| Starting a voice | Writes its volume and pan into the channel volume and pan (of its own bus in the [per-bus mix](#channel-mix-per-bus)) |
| `note_off` | Synth: release; PCM: stops at once |
| `prg32_audio_note(..., duration_ms)` | `note_on`, then a timer on the channel counted on the logical clock; at zero, as `note_off` |
| `stop_channel`, `stop_all` | Stop at once, no release |
| Unregistered instrument | The note is ignored |
| Bus of a voice | Tracker `NOTE_ON` and `PLAY_SAMPLE`: music. `play_sample`: SFX. `note_on`, `note`: the channel's bus, SFX unless `prg32_audio_set_channel_bus` changed it |
| Lost voices | Counted, never refused: see [buses and lost voices](#buses-and-lost-voices) |
| Voice count | 8 on the ESP32-C6 and QEMU, 32 on the ESP32-P4 (`CONFIG_PRG32_AUDIO_MAX_VOICES`, `prg32_audio_voice_count()`) |
| `note_at`, `note_off_at`, `play_sample_at` | Queued with an engine millisecond, then as the call above at the first frame of it: see [scheduled commands](#scheduled-commands) |
| `play_sample_handle`, `note_handle`, `voice_*` | As `play_sample_pan` and `prg32_audio_note`, returning a handle that names that one start; the `voice_*` calls act on it only while it plays: see [voice handles](#voice-handles) |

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
| `prg32_audio_set_channel_volume_at(at_ms, channel, volume)` | `prg32_audio_set_channel_volume` at `at_ms` (increment 13) |
| `prg32_audio_set_channel_pan_at(at_ms, channel, pan)` | `prg32_audio_set_channel_pan` at `at_ms` (increment 13) |
| `prg32_audio_set_bus_volume_at(at_ms, bus, volume)` | `prg32_audio_set_bus_volume` at `at_ms` (increment 13) |
| `prg32_audio_set_tempo_at(at_ms, bpm)` | `prg32_audio_set_tempo` at `at_ms` (increment 13) |

The `_at` calls return 0 when the call is queued and -1 when it is not
(the queue is full, or the engine is not running). What the call does when it
runs, including its bus and the [lost-voice](#buses-and-lost-voices) counts,
is what the immediate call does; a channel past the voice count or a missing
sample is found then, and counted as dropped. The four mix and tempo calls of
increment 13 (feature `PRG32_FEATURE_AUDIO_MIX`, ABI 1.14) share the queue:
an out-of-range channel or bus is ignored when the call runs, a pan is clamped
and a tempo kept to 30..300 BPM as by the immediate call. The tracker steps at
a boundary before the queue runs, so a tempo due at millisecond `m` times the
ticks from `m + 1` on, as `prg32_audio_set_tempo` called at `m` would; a
tempo does not change a [MOD](#mod-playback), which keeps its own speed and
BPM.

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

## Channel Mix per Bus

Added in Phase D increment 13 (2026-12-05), ABI 1.14 with the feature bit
`PRG32_FEATURE_AUDIO_MIX` (`1 << 17`). Every channel has a volume and a pan,
and in the legacy engine every voice on the channel uses them, whoever
started it: a track's `SET_VOLUME` changes a sound effect playing on that
channel, and a sound effect's volume and pan become those of the track's next
note there ([findings 4 and 9](#findings-in-the-legacy-engine)). Cartridges may
depend on that (COMP-01), so it stays the default; a cartridge can choose to
keep the two buses' mixes apart instead.

| Call | Effect |
|---|---|
| `prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_SHARED)` | One mix per channel, used by every voice: the legacy engine, and the mode at every cartridge load |
| `prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_PER_BUS)` | Two mixes per channel, one for each [bus](#buses-and-lost-voices) |
| `prg32_audio_set_mix_mode(other)` | Returns -1; nothing changes (0 otherwise) |

In the per-bus mode:

| Rule | Shared mode (default) | Per-bus mode |
|---|---|---|
| Channel volume a voice is mixed with ([mixing](#mixing)) | The channel's | The channel's on the voice's bus |
| A start (note, sample, MOD voice) writes its volume and pan into | The channel's mix | Its bus's mix of the channel |
| Tracker `SET_VOLUME`, `SET_PAN` set | The channel's mix; the pan moves the voice on the channel | The music mix; the pan moves the voice only if it is on the music bus |
| Tracker `NOTE_ON` takes its volume and pan from | The channel's mix | The music mix |
| `prg32_audio_set_channel_volume`, `_pan` set | The channel's mix; the pan moves the voice on the channel | The mix of the channel's bus (SFX unless [`prg32_audio_set_channel_bus`](#buses-and-lost-voices) moved it); the pan moves the voice only if it is on that bus |
| `prg32_audio_note_on`, `prg32_audio_note` (pan 0 or none) take the pan of | The channel's mix | The mix of the channel's bus |

The music bus keeps the shared mix in both modes, so the tracker and the MOD
player read and write the same values whatever the mode; only voices of the
SFX bus change tables. Entering the per-bus mode copies the shared mix to the
SFX mix, so no voice changes level or pan at the switch; choosing it again
copies nothing. Returning to the shared mode makes the music mix the shared
one again, and SFX voices take its volume from then on. A cartridge load (and
an engine reset) returns to the shared mode with the SFX mix at 255 and centre.
`/api/runtime` shows the mode as `mix_mode` ([HTTP API](api.md)).

```c
/* Effects keep their own level, whatever SET_VOLUME the music sends. */
prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_PER_BUS);
prg32_audio_play_track(0);
prg32_audio_play_sample(SFX_COIN, 200, 1024);
/* A one-second fade-out of the music, on the engine clock. */
uint32_t t = prg32_audio_clock_ms() + 20;
for (int i = 1; i <= 10; ++i) {
    prg32_audio_set_bus_volume_at(t + i * 100u, PRG32_AUDIO_BUS_MUSIC, 255 - i * 25);
}
```

The golden harness (`audio_mix.txt`) renders finding 9 (a track's
`SET_VOLUME` and `SET_PAN` on the channel of a playing effect) and finding 4
(a track's note after an effect on its channel): in the shared mode 42,586 and
42,548 of 44,100 samples differ from the effect or track alone, in the per-bus
mode none. It checks the cartridge's volume and pan on the music's channel,
the pan of cartridge notes, entering the per-bus mode mid-sound (0 samples
changed, mono and stereo), the mode calls and the reset. For the scheduled
calls it checks each kind on the first frame of its millisecond (15 cases
each), a pattern of 28 mix and tempo calls over a track and two effects that
renders the same PCM at 441-, 128-, 97- and 1-frame buffers
(`audio_mix_schedule_*.pcm`), a tempo change timing the tracker's ticks
against a reference and hand-worked times, a late call, ignored and clamped
arguments, a full queue and `stop_all`. Every legacy vector is unchanged, so
the shared mode is the legacy engine. 23 mutations stop the harness.

## Voice Handles

Added in Phase D increment 14 (2026-12-05), ABI 1.15 with the feature bit
`PRG32_FEATURE_AUDIO_HANDLES` (`1 << 18`). `play_sample` returns a voice
number and `note_on` takes one, but a voice number names whatever plays on
that voice now: once a sound ends, the voice starts the next sound that needs
one, a track note, a MOD row or another effect, and a cartridge that keeps
the number stops or changes that sound instead. A handle names one start.

Every voice counts its starts, whoever makes them (a cartridge, the tracker,
the MOD player): its generation, 1 to 2^23 - 1, then 1 again (0 is skipped).
A handle is `(generation << 8) | voice`, always above 0. A handle call acts
only while that voice is still playing that start, a synth note's release
included; otherwise the call does nothing, returns
`PRG32_AUDIO_VOICE_ERR_STALE` (-1), and adds one to the loss counter
`PRG32_AUDIO_LOSS_STALE` (6), which `/api/runtime` shows as
`stale_handles` ([HTTP API](api.md)). Generations are kept across cartridge
loads, so a handle of the previous cartridge never names a new sound.

| Call | Effect |
|---|---|
| `prg32_audio_play_sample_handle(sample, volume, pitch, pan)` | `prg32_audio_play_sample_pan` (SFX bus, same voice choice, same channel mix written); returns the handle, -1 when nothing started, `PRG32_AUDIO_VOICE_ERR_RESERVED` (-2) when the music bus's [reserve](#voices-and-reserves) refused it |
| `prg32_audio_note_handle(channel, instrument, note, volume, duration_ms)` | `prg32_audio_note` on the channel's bus, `duration_ms` 0 meaning until released; a note that does not start sets no timer ([finding 3](#findings-in-the-legacy-engine)); returns as above |
| `prg32_audio_voice_playing(handle)` | 1 while the start plays, 0 otherwise; never counted |
| `prg32_audio_voice_stop(handle)` | Silence at once, no release |
| `prg32_audio_voice_release(handle)` | As `note_off`: a synth voice plays its release, a sample stops |
| `prg32_audio_voice_set_volume(handle, volume)` | The voice's own volume (the first gain in [mixing](#mixing)); the channel's mix is not touched |
| `prg32_audio_voice_set_pan(handle, pan)` | The voice's pan, clamped to -64..63; the channel's mix is not touched |
| `prg32_audio_voice_set_pitch(handle, pitch)` | A sample voice's step, as `play_sample`'s pitch (1024 = the sample's rate, 0 = 1024); `PRG32_AUDIO_VOICE_ERR_KIND` (-3), not counted, for a synth voice (its pitch is its note's) or a MOD voice (the module sets it at every tick) |
| `prg32_audio_release_sample(sample)` | See [sample lifetime and unload](#sample-lifetime-and-unload) |

The `voice_*` calls return 0 when they act. The start and its handle are read
under one lock, so the tracker cannot take the voice in between. Handles
change nothing for a cartridge that does not use them: every legacy vector is
unchanged.

```c
/* An engine hum that follows the player's speed, then stops: never another
 * sound, even if the hum ended and its voice now plays something else. */
int hum = prg32_audio_play_sample_handle(SFX_HUM, 160, 1024, 0);
...
prg32_audio_voice_set_pitch(hum, 768 + speed * 8);
prg32_audio_voice_set_volume(hum, 100 + speed);
...
prg32_audio_voice_stop(hum);   /* -1, and nothing stopped, if it had ended */
```

## Sample Lifetime and Unload

Added in Phase D increment 14. The engine reads sound data in place and
copies none of it: an `AUD0` block's samples, instruments and tracks, and a
MOD module. What it reads, and until when:

| Data | Where it is | Read until |
|---|---|---|
| A cartridge's `AUD0` block | The cartridge image: the slot's flash, mapped while the cartridge is loaded | The next cartridge load or unload (both clear it, below), or a write to that slot ([memory: no heap copy](../hardware/memory.md#maximizing-free-heap)) |
| A MOD module | The cartridge's own RAM, passed to `prg32_audio_mod_play` | `prg32_audio_mod_stop`, `stop_all`, a track start, the end of a module played once, or a load or unload |
| A sample registered by firmware code (`prg32_audio_register_sample`, not in the cartridge ABI) | Wherever that code keeps it | `prg32_audio_release_sample`, registering the slot again, or a load or unload |

The mixer reads each sample through its table slot at every frame, under the
audio lock. So once `prg32_audio_release_sample(sample)` returns, no voice
plays that sample and no later frame reads its memory. It stops every voice
playing the sample, at once, and forgets it; MOD voices (which play the
module's own samples) and synth voices are left alone. It returns the number
of voices stopped, 0 for a sample not registered, or -1 for a number past the
table. Notes of instruments that use the sample, and scheduled calls that
play it, are dropped from then on and counted as `PRG32_AUDIO_LOSS_DROPPED`.
Registering a sample slot again while a voice plays it moves that voice to
the new memory from the next frame, as before; the old memory is not read
again. For a cartridge, whose samples all come from its `AUDIO` block,
`release_sample` is the way to stop every instance of a sound at once and to
keep it from playing again until the next load.

**Firmware load and unload.** Before increment 14 the firmware copied a new
cartridge's code into the execution window while the old cartridge's sound
went on: a MOD playing from the old cartridge's RAM read the bytes being
replaced, and its order table could then name a pattern far past the module.
`prg32_cart.c` now calls `prg32_audio_clear_assets()` before it touches the
window, and at an unload, where it called `prg32_audio_stop_all()`. That
call stopped the voices and the MOD but not a playing track, which went on
starting notes from the unloaded cartridge's events (`stop_all` from a
cartridge keeps that legacy behaviour). `clear_assets` stops the voices, the
track, the MOD and the scheduled calls, forgets the samples, instruments and
tracks, and registers the default instrument again.

**MOD order table.** `prg32_audio_mod_play` checks the whole module once. A
cartridge can still overwrite its module while it plays; the player now
checks each order's pattern number when it reads a row, and an order that
names a pattern past those found at the start stops the module (as
`prg32_audio_mod_stop`) instead of reading past its end. A module left as it
was never stops there.

The golden harness (`audio_handles.txt`) checks a handle's calls against its
voice and its channel mix, every call on a stopped handle (refused and
counted, the query not counted), the case handles are for (a click's voice
taken by `play_sample`, by a track note and by a MOD: the handle reaches none
of them, where `stop_channel` stops the new sound), timed and synth notes,
finding 3 with and without handles, a reserve refusal, 1000 starts of one
voice, the generation wrap and a cartridge load between two starts. It
renders `release_sample` and a re-registration twice, the second time
scribbling over the old memory, and finds 0 samples changed; it overwrites a
playing module's order table (the module stops) and shows a track running on
after `stop_all` and nothing after `clear_assets`. A pattern of handle calls
over a track renders `audio_handles_*.pcm`. 18 mutations stop the harness;
`cart_storage.txt` records the firmware's new load and unload order.

## MOD Playback

Added in Phase D increment 9 (2026-12-04), ABI 1.13 with the feature bit
`PRG32_FEATURE_AUDIO_MOD` (`1 << 14`). The plan asks for MOD playback on the
common engine. PRG32's player (`components/prg32_audio/audio_mod.c`) is
written for the project from the published 4-channel ProTracker format; it
contains no third-party player code. It reads the module in place from the
cartridge's memory and allocates nothing. Increment 12 (2026-12-05) completed
it, with the feature bit `PRG32_FEATURE_AUDIO_MOD_EXTENDED` (`1 << 16`, no new
ABI entries, so the ABI stays 1.13): modules of 1 to 32 channels, every `E`
command, and `8xx` panning. Older firmware refuses a module of other than 4
channels with `PRG32_AUDIO_MOD_ERR_FORMAT` and ignores those effects, so a
cartridge that needs them is built with `--required-feature
audio_mod_extended` (the [MOD Demo](../../cartridges/moddemo/README.md) is).

| Call | Effect |
|---|---|
| `prg32_audio_mod_play(mod, size, flags)` | Check the module and play it from order 0, row 0; 0, or an error below and nothing plays. `PRG32_AUDIO_MOD_LOOP` (bit 0) restarts at the end of the song |
| `prg32_audio_mod_stop()` | Stop the module and its voices |
| `prg32_audio_mod_position()` | `(order << 8) \| row` while a module plays, otherwise `PRG32_AUDIO_MOD_STOPPED` (`0xffffffff`) |

The module must stay in memory while it plays: a cartridge passes an array of
its own. One song plays at a time: `mod_play` stops a playing AUD0 track and a
playing module, and `prg32_audio_play_track`, `prg32_audio_stop_all` and every
cartridge load stop the module.

**Accepted modules.** 31 samples, 64 rows a pattern, and the channel count
the tag at byte 1080 gives:

| Tag | Channels |
|---|---|
| `M.K.`, `M!K!`, `4CHN`, `FLT4` | 4 |
| `1CHN` to `9CHN` | 1 to 9 (since increment 12) |
| `10CH` to `32CH`, `10CN` to `32CN` | 10 to 32 (since increment 12) |
| `CD81`, `OKTA`, `OCTA` | 8 (since increment 12) |
| `TDZ1` to `TDZ3` | 1 to 3 (since increment 12) |

A pattern is 64 rows x channels x 4 bytes (1024 for 4 channels). `FLT8`, whose
8-channel patterns are stored as two 4-channel halves, is not accepted. The
checks, in order:

| Check | Result |
|---|---|
| `mod` NULL, the engine not started, fewer than 4 voices | `PRG32_AUDIO_MOD_ERR_ARGS` (-1) |
| Under 1084 bytes, or a tag not in the table above | `PRG32_AUDIO_MOD_ERR_FORMAT` (-2) |
| Song length (byte 950) outside 1..128, or any of the 128 order entries above 127 | `PRG32_AUDIO_MOD_ERR_FORMAT` |
| More channels than the engine has voices (8 on the ESP32-C6 and QEMU, 32 on the ESP32-P4: `prg32_audio_voice_count()`) | `PRG32_AUDIO_MOD_ERR_CHANNELS` (-5, increment 12) |
| Fewer bytes than the patterns: 1084 + pattern size x (highest order entry + 1), counting entries past the song length | `PRG32_AUDIO_MOD_ERR_TRUNCATED` (-3) |
| A sample header longer than 65535 bytes | Played since increment 10 ([long samples](#long-samples)); firmware before it returns `PRG32_AUDIO_MOD_ERR_SAMPLE` (-4), [finding 10](#findings-in-the-legacy-engine) |

Samples follow the patterns in header order. A sample the file cuts short
plays the bytes present. A loop exists when its length is over one word and it
starts inside the sample; it ends at most at the end of the sample, and the
sample then ends with the loop, since nothing after it can be heard. Volumes
above 64 are taken as 64, finetune is a signed nibble (8..15 are -8..-1), and
a restart position at or past the song length is taken as 0. Sample bytes are
signed 8-bit: byte `s` is `s x 256` on the engine's 16-bit scale, where AUD0
8-bit samples are `(s - 128) x 256`.

**Voices.** Channel `c` plays on voice `c`, on the music bus, under the
[reserve rules](#voices-and-reserves) of a named channel: a start the SFX
reserve refuses counts as `RESERVED` and that channel stays silent until its
next note. Channels start panned left, right, right, left, repeated every four
channels (channel `c` at -32 when `c mod 4` is 0 or 3, +32 otherwise: half
the Amiga's separation), and a MOD voice's channel volume is 255. `8xx` and
`E8x` change a channel's pan, which its voice and channel take on that row's
first tick. A cartridge start on a module's voice takes that voice from the
module (counted as overridden when it is on the SFX bus): the module goes on
and changes that voice no more until its next note there.

**Pitch and volume.** A period `p` plays at the Amiga PAL rate
3546895 / `p` samples a second, so the voice steps
`floor(3546895 x 65536 / (p x 22050))` (16.16) a frame; a period below 28 is
taken as 28. The module's volume 0..64 is the voice volume
`(v x 255 + 32) / 64`. A note with a finetuned sample plays the period of the
nearest finetune-0 note times `2^(-finetune / 96)`, an eighth of a semitone a
step, computed in Q16 as `(p x m + 32768) >> 16` with `m` in
`{69433, 68933, 68438, 67945, 67456, 66971, 66489, 66011, 65536, 65065, 64596,
64132, 63670, 63212, 62757, 62306}` for finetune -8..7. ProTracker keeps a
table per finetune instead; a finetuned period here can differ from it by one
unit.

**Time.** A tick lasts `2500 / bpm` ms, 20 ms at the default 125 BPM; a row
lasts `speed` ticks, 6 by default. The engine counts `elapsed ms x bpm` at
every millisecond boundary of the [render step](#logical-audio-clock) and
runs a tick each time the count reaches 2500, after the tracker and before
the note timers. So the average tick length is exact, every tick starts on the
first frame of a millisecond, and any sequence of buffer sizes renders the
same PCM. `mod_play` runs row 0, tick 0 at once. A tick does a fixed amount of
work and every row lasts at least one tick, so no module can stall the audio
task.

**Rows.** A cell's sample number (1..31) selects that sample and sets the
channel to its volume; with no period it restarts nothing. A period starts the
sample at that note, resets the vibrato and tremolo positions, and starts at
the 9xx offset if the cell has one. The effects:

| Effect | Tick 0 | Ticks after |
|---|---|---|
| `0xy` arpeggio | the note | the note, +x, +y semitones by tick mod 3 |
| `1xx` / `2xx` portamento up / down | | period -xx / +xx, within 113..856 |
| `3xx` tone portamento (00 keeps the speed) | the cell's note becomes the target, not a new note | xx toward the target, stopping on it; with `E31` the period sent is rounded to a semitone |
| `4xy` vibrato (0 keeps x or y) | the period | period +/- `wave(pos) x y / 128`, + in the first half of the cycle; `pos += 4x` (of 256) |
| `5xy` / `6xy` | as 3 00 / 4 00 | as 3 00 / 4 00, then as Axy |
| `7xy` tremolo | the volume | volume +/- `wave(pos) x y / 64`, clamped to 0..64 |
| `8xx` panning (increment 12) | pan `xx / 2 - 64`: 00 full left (-64), 80 centre, FF full right (63) | |
| `9xx` sample offset (00 repeats the last) | start at 256 x xx bytes; at or past the end nothing plays | |
| `Axy` volume slide | | +x, or -y when x is 0, within 0..64 |
| `Bxx` position jump | after this row, order xx, row 0 (or the row of a `Dxx` in the same row) | |
| `Cxx` set volume | xx, above 64 taken as 64 | |
| `Dxy` pattern break | after this row, the next order (or a `Bxx`'s order), row x x 10 + y; above 63 row 0 | |
| `E0x` filter (increment 12) | 0: the Amiga LED filter on, 1: off (bit 0; see below) | |
| `E1x` / `E2x` fine portamento | period -x / +x, within 113..856 | |
| `E3x` glissando (increment 12) | 0: off, otherwise on: `3xx` and `5xy` send the highest note (at the channel's finetune) whose period is at most the channel's, as ProTracker's search from C-1 up | |
| `E4x` vibrato waveform (increment 12) | `x & 3`: 0 sine, 1 ramp down, 2 and 3 square; `x & 4`: a new note keeps the position | |
| `E5x` finetune (increment 12) | the channel's finetune becomes x (a signed nibble), the cell's own note included, until a sample number brings back the sample's | |
| `E6x` pattern loop | 0: mark this row; x: back to the mark x times | |
| `E7x` tremolo waveform (increment 12) | as `E4x`, for the tremolo | |
| `E8x` coarse panning (increment 12) | as `8xx` with `xx = x x 17` (E80 -64, E88 4, E8F 63) | |
| `E9x` retrigger | | the sample restarts on ticks that are multiples of x |
| `EAx` / `EBx` fine volume | +x / -x | |
| `ECx` note cut | volume 0 when x is 0 | volume 0 on tick x |
| `EDx` note delay | | the cell's note starts on tick x |
| `EEx` pattern delay | the row lasts x more rows; the repeats run the effects of ticks after 0 only | |
| `EFx` invert loop (increment 19) | the channel's EFx speed becomes x (0 stops it), then one EFx step | one EFx step on every tick, whatever the row's effect (see below) |
| `Fxx` speed or tempo | below 32 the speed, otherwise the BPM; F00 is ignored (ProTracker stops there) | |

`wave(pos)` is a magnitude 0..255 at index `i = (pos / 4) mod 32`, as
ProTracker 2 computes it: the sine is ProTracker's half-period table of 32
values `0, 24, 49, 74, 97, 120, 141, 161, 180, 197, 212, 224, 235, 244, 250,
253, 255, 253, 250, ...` (symmetric); the ramp is `8i` in the first half of the
cycle and `255 - 8i` in the second; the square is 255. Waveform 3 is a square
as in ProTracker 2 (other trackers make it random). ProTracker computes the
tremolo's ramp from the vibrato's position, a known quirk; PRG32 uses the
tremolo's own. Without `E4x`/`E7x` the sine plays, as in increment 9.

The `E0x` filter is a one-pole low-pass on the module's voices, at 3275 Hz:
each sample `x` a MOD voice reads becomes `y += (x - y) x 19881 >> 15` at the
22050 Hz engine rate, 19881 being `1 - exp(-2 pi 3275 / 22050)` in Q15, before
the voice's volumes. The Amiga's LED filter is a two-pole filter near 3.3 kHz,
so this is a stand-in that softens the same high notes, not a copy. It starts
off, so a module without `E00` plays exactly as in increment 9; a voice that
starts while it is on starts from 0.

**`EFx`, invert loop** (increment 19, feature `audio_mod_invert_loop`;
ProTracker's "invert loop", also called funk repeat). ProTracker inverts the
sample bytes in memory, and the inverted bytes stay until the module is
loaded again. PRG32 plays the module in place from the cartridge and never
writes it, so it keeps the inverted bytes as bits in RAM and every voice of
the module reads `byte ^ 0xff` where a bit is set (ProTracker's `-1 - byte`
on a signed byte). The rules, as ProTracker 2's:

- Each sample has a region: its loop as the header gives it (loop start, loop
  length; one word when the sample has no loop), cut at the bytes the
  sample plays. A region that starts past them is empty, and EFx changes
  nothing in it.
- Each channel keeps its EFx speed x (0 off) until its next `EFx`, a counter,
  and a place in the region of its last sample number; a cell with a sample
  number puts the channel back on the region's first byte. The counter starts
  at 0 when the module starts.
- An EFx step: if the speed is not 0, the counter grows by
  `{0, 5, 6, 7, 8, 10, 11, 13, 16, 19, 22, 26, 32, 43, 64, 128}[x]`; when it
  reaches 128 it goes back to 0, and the channel moves to the next byte of
  the region (back to its first byte after its last) and inverts it. So the
  first byte inverted after a sample number is the region's second.
- A channel takes a step on the first tick of a row with an `EFx` cell (after
  the cell's note) and on every tick after the first, whatever its row's
  effect; an `EEx` repeat counts as ticks after the first, its first tick
  included (ProTracker also reads the `EFx` cell again there, so a repeated
  `EFx` row takes one step more in ProTracker).
- A second inversion of a byte gives the byte back. Two channels on the same
  sample invert the same bytes.

The bits of one module share `PRG32_AUDIO_MOD_FUNK_BITMAP_BYTES`, 512 bytes:
4096 sample bytes. A sample takes its share, a bit per byte of its region,
the first time EFx inverts one of its bytes; a sample whose region no longer
fits is refused and plays its own bytes for the rest of the module (the
player counts it in `funk_refused`, which the golden harness reads; it is not
reported elsewhere). ProTracker writes past a sample's end when its loop says
so, into the next sample; PRG32's region stops at the sample's last byte. A
new `prg32_audio_mod_play` clears every bit, so a module always starts from
its own bytes, where ProTracker keeps the bytes of the last play; a loop of
the song keeps them, as in ProTracker. A module without `EFx` costs the mixer
one test a sample and plays exactly as before. Firmware before increment 19
(without the `audio_mod_invert_loop` bit) reads `EFx` and ignores it.

A jump to an order at or past the song length, or the end of the
last row of the last order, ends the song: it stops, or restarts at the
restart position with the loop flag.

```c
extern const uint8_t song_mod[];        /* a 4-channel module in the cartridge */
extern const uint32_t song_mod_size;

prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 2); /* effects keep 2 voices */
if (prg32_audio_mod_play(song_mod, song_mod_size, PRG32_AUDIO_MOD_LOOP) != 0) {
    prg32_audio_play_track(0);          /* fall back to the AUD0 track */
}
```

With an SFX reserve the module may lose a channel: of 8 voices, a reserve of 6
leaves it voices 0 and 1, and channels 2 and 3 count as `RESERVED` at each
note. A reserve of 4 or less leaves a 4-channel module all four; an 8-channel
module on 8 voices keeps all of them only without a reserve.

The golden harness builds its test modules byte by byte, with procedural
samples and an original tune, so the vectors need no third-party file
(`audio_mod.txt`, `audio_mod_*.pcm`). It checks every effect above tick by
tick against periods and volumes worked out by hand from these rules, with
the step and volume each voice receives; the finetune, the tempo over 1000
ms, a row on the first frame of its millisecond, jumps, breaks, loops, delays
and the end of the song; every header rule; the voices, pan, reserve and the
calls that stop the module; the demo song alike at buffers of 441, 128, 97 and
1 frames; every truncation of the demo song and 3000 modules with random bytes
changed, each in a heap block of its exact size (refused, or played with its
position inside the song). The 32-voice build renders the same. 24 mutations
of the player stop it
([`mutate.py`](../../evidence/phase-d-inc9-2026-12-04/mutate.py)).
Increment 12 adds `audio_mod_ext.txt`: `E5x`, `E3x`, `E4x` (ramp, square,
square keeping its position, waveform 3), `E7x` and `EFx` traced tick by tick
against hand-worked periods and volumes; the pans of `8xx` and `E8x` and a
full-left channel silent on the right; the `E0x` filter state frame by frame
against the formula above; every tag (refused ones too), the voices and pans
of 1 to 8 channels, one byte short, more channels than voices, an SFX reserve
on 8 channels; and an 8-channel song using the new effects
(`audio_mod8_*.pcm`, `audio_mod8_song.mod`), alike at every buffer size. The
32-voice build plays 16- and 32-channel modules (`audio_mod32.txt`). 22
mutations of the new rules stop the harness
([`mutate.py`](../../evidence/phase-d-inc12-2026-12-05/mutate.py)).
Increment 19 adds `audio_mod_funk.txt`: the bytes `EFx` inverts, tick by
tick, against hand-worked sets (speeds 1, 5 and 15, `EF0`, a sample number
restarting the walk, a sample without a loop, a loop that starts at byte 32
wrapping, an `EEx` repeat), a new start clearing them with the module bytes
unchanged, three 2048-byte regions sharing the bitmap (the third refused),
a voice that sounds as the same module with the byte inverted in its file;
and an original 4-channel song that walks its loops with `EFx`
(`audio_modfunk_*.pcm`, `audio_modfunk_song.mod`), unlike the same song
without `EFx` and alike at every buffer size. 16 mutations of the `EFx`
rules stop the harness
([`mutate.py`](../../evidence/phase-d-inc19-2026-12-07/mutate.py)).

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
   timer ends. **Avoidable since increment 14:**
   [`prg32_audio_note_handle`](#voice-handles) sets no timer for a note
   that did not start.
4. **`play_sample` changes the channel's mix.** It writes its volume and pan
   into the channel it takes, and later tracker notes on that channel use
   them. **Avoidable since increment 13:** in the
   [per-bus mix](#channel-mix-per-bus) it writes the SFX mix only.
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
   **Avoidable since increment 13:** in the
   [per-bus mix](#channel-mix-per-bus) the tracker sets the music mix only.
10. **Samples over 65535 frames never end.** Voice positions are 16.16
    fixed point in 32 bits, so the sample index wraps to 0 after frame 65535:
    an AUD0 one-shot of 70,000 frames is still playing, from its start again,
    after 140,000 frames (`evidence/phase-d-inc9-2026-12-04/finding10.c`).
    Found in increment 9, when the MOD player refused such samples
    (`PRG32_AUDIO_MOD_ERR_SAMPLE`). **Resolved in increment 10:** positions
    are 64 bits ([long samples](#long-samples)); a cartridge with such a
    sample requires `PRG32_FEATURE_AUDIO_LONG_SAMPLES`.

## Board PCM Self-Test

Increment 15 (2026-12-05) checks the engine on the targets themselves: the
firmware renders scenarios whose PCM the [golden vectors](golden_vectors.md)
record, hashes it with SHA-256, and a host compares the hashes. Equal hashes
mean the board's engine, built by the RISC-V compiler with the firmware's
options, produced the same samples as the host and QEMU. No cartridge ABI
changes.

**Scenarios.** Every audio PCM vector is a scenario of
`components/prg32_audio/audio_selftest.c`
([`prg32_audio_selftest.h`](../../components/prg32_audio/include/prg32_audio_selftest.h)),
which the harness and the firmware both build. The harness writes each
output to its golden file and keeps its own checks around it; the trace lines
go to the same text files as before, and the move changed no vector.

| Scenarios | Since | Outputs |
|---|---|---|
| `default_notes`, `samples`, `synth`, `voices`, `tracker`, `sample_edges`: the legacy engine | increment 15 | mono and stereo |
| `pcm16`, `buses`, `schedule`, `reserve`: 16-bit samples, buses, scheduled calls, reserves | increment 16 | mono and stereo |
| `mix_schedule`, `handles`: the per-bus mix with scheduled mix calls, voice handles (whose results the scenario checks) | increment 16 | mono and stereo |
| `mod`, `mod8`: the harness's 4- and 8-channel MOD songs, 12 s | increment 16 | mono and stereo |
| `modfunk`: the harness's 4-channel song with `EFx`, 12 s | increment 19 | mono and stereo |
| `bachdemo`, `blackjack`: track 0 of each cartridge's AUD0 block, 10 s | increment 16 | mono and stereo |
| `bachdemo_c6_cadence`: the Bach track in 128-frame renders, the boards' cadence | increment 16 | mono |
| `bachdemo_p4_cadence`, `bachdemo_p4_48000`: the Bach track through the output stage at 16 and 48 kHz, 128 output frames at a time | increment 16 | mono |
| `voices32`: 32 voices at once (32-voice builds only, the ESP32-P4) | increment 16 | mono and stereo |

That is 37 outputs, 39 on the ESP32-P4, and about 172 s of audio (12 outputs and
16.5 s in increment 15; 35 and 37 outputs, 148 s, in increments 16 to 18). Every scenario uses the golden reference
configuration: the engine rate, 8 voices (also on the P4's 32-voice build,
except `voices32`), master volume 96, and calls timed in 441-frame buffers
(`PRG32_AUDIO_SELFTEST_FRAMES`), whatever buffer the target's audio task
uses (128 frames on the boards); the three cadence scenarios keep the
boards' 128-frame blocks, as their vectors were recorded.
`prg32_audio_selftest_render_one()` renders one scenario at another buffer
size, which the harness uses for its "the same PCM at every buffer size"
checks. A host build configured like the boards reproduces every vector.

**Data.** The AUD0 and MOD scenarios play bytes the self-test does not build:
the Bach demo and Blackjack AUD0 blocks and the harness's two MOD songs. The
harness passes its own; the firmware embeds copies of those golden outputs
from [`components/prg32_audio/selftest/`](../../components/prg32_audio/selftest/README.md)
(`audio_selftest_data.c`, about 25 KiB of flash), refreshed by
`python3 tests/golden/golden.py --write-selftest-data`. A unit test fails
when a copy differs from its vector.

**Run** (`prg32_audio_selftest_run()`, `audio.c`):

1. The audio task is asked to park and does so between two buffers, outside
   every engine call; while parked it feeds the I2S DMA silence in the mode
   the output had (on QEMU it sends nothing).
2. The caller takes the engine lock and keeps it for the whole run, so every
   other audio call waits. Its own engine calls skip the lock, and the lock
   handle lives outside `g_prg32_audio` (`s_lock`), because each scenario
   resets the engine state.
3. The engine state is copied, every scenario renders into the caller's
   sink, and the copy is written back: the sound that played before goes on
   where it stopped, with its counters.

The firmware's sink (`components/prg32/prg32_audio_selftest_report.c`) hashes
each output with mbedtls SHA-256 (the golden files store little-endian
`int16`, the byte order of every target), times it, yields to the idle task
every 16 buffers so that the task watchdog stays quiet, and builds the JSON
reply. It refuses while a cartridge runs, so a cartridge's own audio calls,
or a `prg32_audio_init()` it makes, cannot interleave with the scenarios.

**Transports.** `POST /api/audio/selftest` ([HTTP API](api.md#audio-self-test))
on the boards, and the device protocol's
[AUDIO_SELFTEST](usb_protocol.md#audio-self-test) message on QEMU and on
boards whose protocol port is reachable. `python3 -m prg32 {esp32c6,esp32p4,qemu}
audio-selftest` sends either one and compares every output's size and
SHA-256 with `tests/golden/vectors.json`; it exits 1 when one differs.

Results: [board PCM self-test results](#board-pcm-self-test-results).

### Board PCM Self-Test Results

Increment 19 (2026-12-07), with the `modfunk` song: every output equal to its
golden vector.

| Target | Transport | Outputs equal | Run time | Caller stack left |
|---|---|---|---|---|
| QEMU (ESP32-C3 machine) | device protocol, socket | 37 of 37 | 9.1 s | 2,224 bytes |
| ESP32-P4 (`p4devkit1_ili9341`) | HTTP | 39 of 39 | 20.3 s | 4,368 bytes |
| ESP32-C6 (`pcb1`) | HTTP | 37 of 37 | 44.1 s | 4,484 bytes |

The C6 reported feature bit 22 (`audio_mod_invert_loop`) and the unchanged
ABI hash `0x61cd4735`. 60 s [stress tests](#board-stress-test) with screenshot
load met every limit on both boards afterwards. Evidence:
[`evidence/phase-d-inc19-2026-12-07/`](../../evidence/phase-d-inc19-2026-12-07/checks.txt).

Increment 16 (2026-12-05), with no cartridge loaded: every output equal, size
and SHA-256, to its golden vector.

| Target | Transport | Outputs equal | Run time | Caller stack left |
|---|---|---|---|---|
| QEMU (ESP32-C3 machine) | device protocol, socket | 35 of 35, twice | 8.3 s | 2,240 bytes |
| ESP32-P4 (`p4devkit1_ili9341`) | device protocol, USB-UART | 37 of 37 | 18.7 s | 2,216 bytes |
| ESP32-P4 (`p4devkit1_ili9341`) | HTTP | 37 of 37 | 18.8 s | 4,428 bytes |
| ESP32-C6 (`pcb1`) | HTTP | 35 of 35 | 39.7 s | 4,540 bytes |

The longest output on both boards is `bachdemo_p4_cadence` (the 47-tap
filter of the 16 kHz output stage): 6.25 s on the C6, 3.12 s on the P4. Over
the 20 s after each board run the engine mixed 22,052 (C6) and 22,047 (P4)
frames per host second with no new underrun. A host build with the boards'
128-frame mix buffer and the firmware's data copies reproduced all 35
outputs (8 voices) and 37 (32 voices). The embedded data and the new
scenarios added 28 KiB to the C6 image (0x197230 to 0x19e130) and 28 KiB to
the P4's (0x18a1c0 to 0x191150). Evidence:
[`evidence/phase-d-inc16-2026-12-05/`](../../evidence/phase-d-inc16-2026-12-05/checks.txt).

Increment 15 (2026-12-05), the six legacy scenarios: every target rendered
the twelve outputs equal, size and SHA-256, to the golden vectors, with no
cartridge loaded:

| Target | Transport | Outputs equal | Run time | Caller stack left |
|---|---|---|---|---|
| QEMU (ESP32-C3 machine) | device protocol, socket | 12 of 12, twice | 0.56 s | 2,252 bytes |
| ESP32-P4 (`p4devkit1_ili9341`) | device protocol, USB-UART | 12 of 12 | 0.99 s | 2,216 bytes |
| ESP32-P4 (`p4devkit1_ili9341`) | HTTP | 12 of 12 | 1.00 s | 4,384 bytes |
| ESP32-C6 (`pcb1`) | HTTP | 12 of 12 | 1.94 s | 4,528 bytes |

The longest output, `audio_tracker_stereo.pcm` (8.9 s of audio), took
0.48 s on the C6 and 0.27 s on the P4. After each board run the engine went
on mixing at 22,221 frames per second with no new underrun (P4 0 before and
after; the C6's 25 were counted at boot, before the run). With the
increment 14 probe cartridge running on QEMU the command was refused, exit 1,
"a cartridge is running: stop it before the audio self-test". The C6 was
reached over HTTP only, because the `pcb1` board's native USB is dead; its
device protocol path is the one QEMU and the P4 exercised. Commands and
outputs:
[`evidence/phase-d-inc15-2026-12-05/`](../../evidence/phase-d-inc15-2026-12-05/checks.txt).

## Board Stress Test

Increment 17 (2026-12-05) measures what the heaviest use a cartridge can make
of the engine costs on the targets, while a host loads the board. A firmware
task, the stress driver
([`prg32_audio_stress.h`](../../components/prg32_audio/include/prg32_audio_stress.h),
`components/prg32_audio/audio_stress.c`), calls the public engine API every
20 ms (`PRG32_AUDIO_STRESS_TICK_MS`, about one cartridge frame) for 1 to 600 s
while the audio task plays as usual. No cartridge ABI changes.

**Workload.** Three workloads take turns, 5 s each:

| Workload | What sounds | What changes every tick |
|---|---|---|
| `mod` | the self-test's 8-channel MOD song, looped; on a firmware with more voices (the P4's 32) one sound effect a tick on the voices left | restarted if found stopped (`mod_restarts`) |
| `synth` | every voice on a filtered synth note (pulse, saw, triangle, noise, resonance on), 200 ms long | a quarter of the voices released and started again with a handle |
| `pcm16` | every voice on the self-test's looped, interpolated 16-bit ramp, started with a handle | each handle's pitch and pan; a stolen voice started again |

In every workload, every tick also fills the scheduled-call queue until it
refuses a call (notes, samples, note-offs, channel volume and pan, bus
volume, due 10 to 300 ms ahead), sets one channel's volume and pan, and moves
both bus volumes. Each workload switches the mix mode and the SFX reserve
(none, or a quarter of the voices) relative to the one before, so each meets
both. A fixed linear congruential generator chooses the values: every run
makes the same calls. Voices are stolen, overridden and refused for the
reserve on purpose, and the reply counts them.

**Run.** `prg32_audio_stress_start()` copies the engine state under the
engine lock, then starts the driver at priority `tskIDLE_PRIORITY + 5`, the
priority of the HTTP server and the device protocol task, below the audio
task (6). At + 4 a stream of `/api/screenshot.bmp` requests left the driver
18% of its ticks on the ESP32-C6, so the load starved the stress instead of
the audio; at the same priority FreeRTOS shares the CPU tick by tick. At the
end the copy is written back, except the logical clock, the frames rendered,
the output resampler and the output mode, which have moved on; the menu then
sounds as before, and the loss counters of `/api/runtime` are those of before
the run. A cartridge load, or a cartridge slot being erased, ends a run first
without restoring (`prg32_audio_stress_abort()`), because the loader clears
the engine's assets next. The self-test and a stress run refuse each other:
each checks the other under the engine lock. Starting is refused while a
cartridge runs (and over the device protocol while an upload runs).

**Measurements.** The firmware reports numbers only
(`components/prg32/prg32_audio_stress_report.c`): the differences over the
run of the output's underruns, the engine frames and the audio task's
rendering time ([audio task core](#audio-task-core)), the longest buffer of
the run (`render_max_us`, its own window, apart from the longest since boot in
`/api/runtime`), the least stack the audio task and the driver have had left,
the free heap before the run (with the run's own memory taken), after it and
at its lowest, the driver's ticks and calls, and the loss counters. `buffer_us`
and `queue_us` state one buffer and the I2S DMA queue that absorbs a late one
(`prg32_audio_i2s_dma_buffers()`, the same formula `audio_i2s.c` uses).

**Limits.** The host checks them (`prg32/esp32c6/audio_stress_esp32c6.py`):

| Check | Limit | Why |
|---|---|---|
| `state` | `done` | ran the whole time; `stopped`, `aborted` and `failed` fail |
| underruns | 0 | each is heard as a buzz |
| longest buffer | below `queue_us` | a buffer may outlast its own time; the DMA queue covers it |
| audio task CPU | at most 80 % of a core | the rest is left to the cartridge and the network |
| engine frames per second | the engine rate within 0.5 % | the music keeps its tempo |
| audio task and driver stack left | at least 512 bytes each | no stack overflow near |
| heap after | at least the heap before minus 1 KiB | no leak |
| driver ticks | at least 90 % of the run's time in ticks | the workload ran as asked |
| queue kept full | refused calls in at least 90 % of the ticks | the scheduled queue was full; under load the audio task may free a slot between two calls |

On QEMU the audio task renders for the host's player, so the first four
timing checks do not apply ("n/a"). A host that loads the board
(`--load-url`) reads the heap again 2 s after its last request
(`heap_now`), because a screenshot still being sent when the run ends holds
heap that is not a leak: on the C6 `heap_after` was taken during one, 1 KiB
below `heap_before`, and the heap was back 2 s later.

**Transports.** `POST /api/audio/stress` with `{"seconds":n}` starts a run
and `{"stop":true}` stops it, `GET /api/audio/stress` reads it
([HTTP API](api.md#audio-stress-test)); the device protocol's
[AUDIO_STRESS](usb_protocol.md#audio-stress-test) message does the same.
`python3 -m prg32 {esp32c6,esp32p4,qemu} audio-stress` starts a run, polls it
every 2 s, optionally fetches `/api/screenshot.bmp` back to back meanwhile
(`--load-url`), checks the limits and exits 1 when one is not met
([tooling](../usage/tooling.md)).

### Board Stress Test Results

Increment 17 (2026-12-05), every limit met, no cartridge loaded:

| Target | Transport, load | Time | Underruns | Longest buffer (queue) | Audio task CPU | Frames/s | Audio stack left | Calls |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| QEMU (ESP32-C3 machine) | protocol, none | 20 s | n/a | n/a | n/a | n/a | 1,856 bytes | 15,563 |
| ESP32-C6 `pcb1`, 8 voices | HTTP, none | 60 s | 0 | 5.3 ms (23.2 ms) | 33.7 % | 22,049.9 | 3,044 bytes | 50,979 |
| ESP32-C6 `pcb1`, 8 voices | HTTP, 105 screenshots | 120 s | 0 | 7.8 ms (23.2 ms) | 43.3 % | 22,050.2 | 3,044 bytes | 102,029 |
| ESP32-P4, 32 voices | protocol, none | 60 s | 0 | 7.7 ms (24.0 ms) | 57.2 % | 22,048.6 | 3,000 bytes | 111,963 |
| ESP32-P4, 32 voices | HTTP, 132 screenshots | 120 s | 0 | 8.5 ms (24.0 ms) | 58.0 % | 22,049.9 | 3,000 bytes | 223,951 |

Every run made all its ticks (one per 20 ms) and filled the queue in each.
Compared with [increment 11](#audio-task-core), where every voice held one
filtered note, the C6 spends 33.7 % of its core against 35.0 % then (43.3 %
against 38.8 % under HTTP load), and its longest buffer under load is 7.8 ms
against 6.4 ms; the P4 spends 57.2 to 58.0 % against 58.8 %, and its longest
buffer doubles (8.5 ms against 4.2 ms), still about a third of its queue. The
heap read after each run was above the heap before it (which is measured with
the run's saved state, driver and stack taken); the lowest heap during a run
was 5 KiB below the heap before it without load and 13 to 14 KiB below with
load. Afterwards the self-test still matched all 35 (QEMU) and 37 (P4)
golden vectors, so the state came back whole, and three 5 s runs added no
underrun to the C6's `/api/runtime` (25 since boot, counted before the
first run). On QEMU a cartridge uploaded with `RUN` during a run ended it as
`aborted` after 2.5 s, and a start was then refused. The driver and its report added 7 KiB to the C6 image (0x19e130
to 0x19fc70) and 7 KiB to the P4's (0x191150 to 0x192cf0). Evidence:
[`evidence/phase-d-inc17-2026-12-05/`](../../evidence/phase-d-inc17-2026-12-05/checks.txt).

## Board Soak Test

Increment 18 (2026-12-05) runs the plan's stress validation: a board plays a
real cartridge for 30 minutes with graphics, audio, network and input at
once, and the host checks that nothing ran dry, stalled, leaked or restarted.
`python3 -m prg32 esp32c6 soak --url http://<board>` (or `esp32p4`,
`prg32/esp32c6/soak_esp32c6.py`):

- **Cartridge.** It selects a stored slot (`POST /api/games/select`; no slot
  is written), MODDemo by default: the 8-channel MOD song through the engine
  and the [MOD player](#mod-playback), and a screen redrawn every frame. The
  cartridge's own calls compete with the audio task, which the
  [stress driver](#board-stress-test) only stands in for. The two do not run
  together: the stress driver saves and restores the engine state and uses
  its slots, and refuses to start while a cartridge is loaded.
- **Input.** It presses a key every 3 s over
  [`POST /api/key`](api.md#controller-keys), in turn `START`, `LEFT`, `RIGHT`,
  `UP`, `DOWN`, `B` (MODDemo stops its song on `A`, so the default leaves it
  out; `START` plays the song from the beginning, which the MOD position in
  the log shows). The route is new in this increment, because the C6 `pcb1`
  board can be reached only over the network; the device protocol's KEY
  message uses the same parser.
- **Network.** It fetches `/api/screenshot.bmp` back to back in a thread, the
  heaviest request the board's HTTP server serves.
- **Measurements.** It polls `/api/runtime` every 10 s: the frame count, the
  engine frames and underruns, and, new in this increment, `uptime_ms`,
  `heap_free` and `heap_min` (the least free heap since boot). `--log` keeps
  every poll.

The limits, checked at the end (exit 1 when one is not met):

| Check | Limit | Why |
|---|---|---|
| Run time | the requested minutes | the run was not cut short |
| No restart | uptime and frame count grow at every poll | a reset or a crash starts both again; since Phase F increment 14 the value names the board's `reset_reason` |
| Cartridge | the same one, loaded, one generation, at every poll | it was not unloaded or reloaded |
| Underruns | none added during the run | the output never ran dry |
| Engine rate | engine frames over the run within 0.5 % of 22,050/s | the audio clock kept time |
| Audio running | at every poll | |
| Frame rate | no 10 s window under half the run's median | the main loop never stalled |
| Heap after | free heap 2 s after the load stops, at least the first poll's minus 4 KiB | no leak |
| Heap minimum | at least 8 KiB since boot | it never ran low |
| Polls | at most 5 % failed, no gap over 60 s | the board kept answering |
| Keys | every press accepted | input kept getting through |
| HTTP load | at most 5 % failed, at least one screenshot a minute | the network kept serving |

The frame-rate check compares the run with itself, so it finds a stall but
not a steady slowdown: the frame rate with and without load is in the results.

### Board Soak Test Results

Increment 18 (2026-12-05), MODDemo from a stored slot, a key every 3 s:

| Board | HTTP load | Time | Underruns | Frames/s median (lowest) | Heap first poll / after / least since boot | Audio task CPU | Keys | Screenshots | Result |
|---|---|---:|---:|---:|---:|---:|---:|---:|---|
| ESP32-P4 | screenshots | 30 min | 0 | 17.5 (17.2) | 156,060 / 154,952 / 136,292 | not measured | 455 | 1,355 | every limit met |
| ESP32-C6 `pcb1` | screenshots | 30 min | **1** | 5.5 (3.9) | 108,156 / 108,168 / 82,732 | 24.2 % | 515 | 1,717 | **underruns failed** |
| ESP32-C6 `pcb1` | none | 30 min | 0 | 16.5 (16.4) | 108,168 / 108,168 / 82,732 | 18.7 % | 592 | - | every limit met |

No board restarted, the cartridge stayed loaded, the engine kept 22,050.0
frames/s, every poll and key got through and no screenshot failed. Without
load MODDemo draws 16.5 frames/s on the C6 and 20.0 on the P4; the
screenshot load takes the C6 to a third (5.5), the P4 to 17.5.

The C6's underrun: its longest buffer (`render_max_us`, a maximum since boot)
was 11.0 ms when the loaded run started, 16.9 ms after 2.5 minutes, and at
18.3 minutes 27.9 ms, longer than its 23.2 ms DMA queue, with the underrun.
The audio task's average share of the core was 24 %, so one buffer was held
up, not slow to render: on the single-core C6 every task above the audio
task's priority (Wi-Fi, the network stack, timers) runs first. The same 30
minutes without load added no underrun; one event against none points at the
network load without proving it. The P4, whose audio task has core 1 to
itself, kept a longest buffer of 2.4 ms all run. Not fixed in this
increment: a deeper C6 DMA queue (each buffer 5.8 ms of latency) or other
task priorities is a design choice (Phase F increment 6 chose a 46 ms C6
queue, for save compactions, and the [rerun](#soak-with-the-deeper-queues) met every limit), and `/api/runtime` would need a
resettable longest buffer for a soak to see each run's own. Evidence:
[`evidence/phase-d-inc18-2026-12-05/`](../../evidence/phase-d-inc18-2026-12-05/checks.txt).

#### Soak With the Deeper Queues

Phase F increment 7 (2026-12-06) ran the same 30 minutes again, with
screenshot load, after the C6's queue went to 46 ms and the P4's to 64 ms
([audio during a compaction](save_abi.md#audio-during-a-compaction)):

| Board | HTTP load | Time | Underruns | Frames/s median (lowest) | Heap first poll / after / least since boot | Keys | Screenshots | Result |
|---|---|---:|---:|---:|---:|---:|---:|---|
| ESP32-P4 | screenshots | 30 min | 0 | 20.0 (19.97) | 117,688 / 117,692 / 78,196 | 494 | 989 | every limit met |
| ESP32-C6 `pcb1` | screenshots | 30 min | 0 | 5.4 (3.9) | 100,952 / 100,952 / 58,828 | 524 | 1,627 | every limit met |

The C6's longest buffer rose from 13.2 ms to 20.7 ms during the run, within
its 46.4 ms queue (`render_max_us` is a maximum since boot; the P4's
46.3 ms came from the stress run before the soak). The least free heap since
boot includes the save and stress tests run before. Evidence:
[`evidence/phase-f-inc7-2026-12-06/`](../../evidence/phase-f-inc7-2026-12-06/checks.txt).

#### Screenshot Load on the ESP32-C6

On 2026-12-13 the C6 `pcb1` failed the frame-rate check in two of three
10-minute soaks (median 1.7 to 2.6 frames/s, lowest 0.66 to 1.2), with
today's firmware and with the firmware before it
([record](../../evidence/psram-c6-p4-test-2026-12-13/checks.txt)). The
firmware was at fault, not the limit:

- **Cause.** `GET /api/screenshot.bmp` handed the 230,454-byte bitmap to the
  network stack 64 bytes at a time, about 3,600 send calls per screenshot.
  Each call is a hand-off from the HTTP server task (priority 5) to the lwIP
  task and the Wi-Fi driver, all above the main loop (priority 1, the
  `app_main` task). On the single-core C6 the main loop only runs when those
  tasks wait. With screenshots back to back, the network work took most
  of the core. How much it left changed with the Wi-Fi link from one 10 s
  window to the next. The median was low and the windows uneven, so the
  lowest fell under half the median.
- **Fix.** The handler now passes each 960-byte BMP row to the network
  stack in one call, and the stack splits it into segments. The screenshot
  is unchanged (same bytes, `Content-Length` and rows) and no buffer grew.
- **Measured** on the same board, MODDemo, a key every 3 s, `soak --url`:

| Firmware | Load | Time | Frames/s median (lowest) | Screenshots | Main-loop time per screenshot | Result |
|---|---|---:|---:|---:|---:|---|
| before (64-byte sends) | none | 2 min | 20.5 (20.3) | - | - | every limit met |
| before (64-byte sends) | screenshots | 3 min | 4.3 (2.05) | 190 | 0.75 s | **frame rate failed** |
| row per send | screenshots | 3 min | 11.3 (9.1) | 152 | 0.53 s | every limit met |
| row per send, `TCP_NODELAY` (trial, not kept) | screenshots | 3 min | 7.95 (5.75) | 185 | 0.60 s | every limit met |
| row per send | screenshots | 10 min | 9.68 (8.08) | 604 | 0.52 s | every limit met |
| row per send, second run | screenshots | 10 min | 9.38 (7.83) | 635 | 0.51 s | every limit met |

"Main-loop time per screenshot" is the share of frames the load took
(compared with 20.5 frames/s without load) divided by screenshots per second.
`TCP_NODELAY` made each screenshot quicker, so the board served more of them,
and it cost more main-loop time per screenshot, so it was left out. The
remaining cost is the rest of a 230 KB transfer on one core: building each
row and running TCP and Wi-Fi.

The 50 % floor stays. Without load the C6 now draws 20.5 frames/s (16.5 on
2026-12-05, before the [asynchronous flush](display_presentation.md#asynchronous-flush)).
Evidence:
[`evidence/c6-screenshot-load-2026-12-13/`](../../evidence/c6-screenshot-load-2026-12-13/checks.txt).

## Not Done Yet

The rest of Phase D: external I2S stereo on the boards (the ESP32-C6's one
underrun in the 30-minute [soak](#board-soak-test-results) under network
load is gone with its 46 ms queue: [rerun](#soak-with-the-deeper-queues)); and the host engines (PRG32-QT, PRG32-iOS), which should render
the same [self-test scenarios](#board-pcm-self-test) to show the same hashes. Done in the common
engine: sample-accurate events (increment 4), 16-bit samples and
interpolation (increment 5), buses with counted voice losses (increment 6),
time-stamped cartridge calls with a counted queue (increment 7), 32 voices on
the ESP32-P4 with per-bus reserves (increment 8), 4-channel MOD playback
(increment 9), samples of any length (increment 10), every MOD effect but
`EFx` with 1 to 32 channels and a demo cartridge (increment 12), `EFx` kept in
RAM (increment 19), a mix per bus
and scheduled volume, pan, bus volume and tempo calls (increment 13), and
voice handles, sample release and a safe cartridge load and unload
(increment 14). The board PCM self-test is done: the six legacy scenarios
(increment 15), then every audio PCM vector (increment 16), and so are the
board stress test (increment 17) and the 30-minute board soak test with a
cartridge, keys and network load (increment 18). The SDK's
[WAV import](../tools/audio.md#wav-import) is done (increment 3).
Status: [roadmap](../roadmap/README.md#phase-d-progress).
