# `prg32_audio_play_track` Execution Flow

This document explains exactly how `prg32_audio_play_track` works step-by-step, from the initial function call to the underlying audio generation.

## 1. Initial Invocation

When your cartridge calls `prg32_audio_play_track(uint16_t track_id)` (e.g., `prg32_audio_play_track(0)` in `bach_stereo.c`), the function itself does very little. It simply primes the audio tracker's state:

1. It checks if the `track_id` is within bounds (`< PRG32_AUDIO_MAX_TRACKS`) and if the track is actually loaded into memory (`g_prg32_audio.tracks[track_id].present`).
2. It locks the audio mutex to prevent race conditions.
3. It sets `g_prg32_audio.tracker.active = true`.
4. It resets the tracker state variables:
   - `event_index = 0` (start at the first event)
   - `tick_accum = 0` (reset accumulated time)
   - `next_delta = 0` (process the first event immediately)
5. It unlocks the mutex and returns.

At this point, **no audio has been generated yet**. The tracker has simply been armed.

## 2. The Background Audio Task

The PRG32 system runs a dedicated FreeRTOS task named `audio_task` (defined in `audio.c`). This task loops continuously as long as the system is running.

In every iteration of this loop it fills one output buffer with
`prg32_audio_render_output()`. At the engine rate (QEMU, the ESP32-C6) that is
`prg32_audio_render()` itself; on the ESP32-P4, whose codec runs at 48 kHz,
the [output stage](audio_engine.md#output-stage) calls `prg32_audio_render()`
for 128-frame engine blocks and resamples them. `prg32_audio_render()`
repeats these steps until the buffer is full:
1. Mixes the active audio voices (via `prg32_audio_mix_stereo` or
   `prg32_audio_mix_mono`), up to the next millisecond boundary while a track
   plays, a timed note waits, or a scheduled call is queued, or the rest of
   the buffer otherwise.
2. Advances the [logical audio clock](audio_engine.md#logical-audio-clock)
   over those frames and turns them into elapsed milliseconds (`elapsed_ms`),
   keeping the sub-millisecond rest.
3. Calls `prg32_audio_tracker_step(elapsed_ms)` to advance the tracker,
   `prg32_audio_mod_step(elapsed_ms)` for a playing
   [MOD](audio_engine.md#mod-playback), and
   `prg32_audio_voices_step(elapsed_ms)` for timed notes, then
   `prg32_audio_schedule_run()` for the cartridge's
   [scheduled calls](audio_engine.md#scheduled-commands) now due.

So an event acts from the first frame of its millisecond, and the buffer size
changes no sample ([sample-accurate events](audio_engine.md#logical-audio-clock),
since Phase D increment 4; before it, the tracker stepped once per buffer,
before mixing).

Then the task writes the buffer to the I2S peripheral, which blocks until the
codec has room and so paces the loop, or to QEMU's virtual audio output.

No timer is read: engine time is the audio rendered, 20 ms per 441-frame
buffer on QEMU and 5.805 ms per 128-frame engine block on the ESP32-C6 and
the ESP32-P4, so music plays at the same tempo on every target. Until Phase D the ESP32-C6 task read
`esp_timer` and dropped the sub-millisecond rest of every buffer, which made
music about 14% slow there. On QEMU, while a cartridge runs, its frames decide
when the buffers are rendered. See the
[audio frame clock](../usage/qemu.md#qemu-audio-uart-redirection).

### Keeping the I2S Queue Fed on ESP32-C6

The I2S DMA queue holds 8 buffers of 128 frames, about 46 ms of sound (4
buffers, 23 ms, before Phase F increment 6;
[DMA queue](audio_engine.md#output-stage)). If the
audio task does not write a buffer in that time, the MAX98357A repeats stale
samples and the speaker buzzes. Three rules keep the task on time:

- **Priority.** The task runs at `tskIDLE_PRIORITY + 6`. That is above the HTTP
  server and the device protocol task (both + 5) and below lwIP and Wi-Fi. The
  main loop holds the cartridge and graphics locks for a whole frame. When one of
  those tasks waits for a lock, priority inheritance runs the main loop at + 5
  until the frame ends. At the old + 2 the audio task got no CPU in that time.
- **No console output in the loop.** `PRG32_AUDIO_TRACKER_TRACE`
  (`audio_tracker.c`) is 0. When it is set to 1, every tracker event and every
  60th step is printed for debugging a track. The USB Serial/JTAG console writes
  one character at a time and waits up to 50 ms whenever the host is slow to read.
  It does that inside the audio lock, so the cartridge's own audio calls wait as
  well and frames slow down.
- **One task at a time.** `prg32_audio_init()` replaces the task (the splash,
  the setup screen and cartridges call it). `prg32_audio_shutdown()` waits,
  without a time limit, for the semaphore that the old task gives as its very
  last step. Only then does it free the lock and clear the engine state. Every
  wait inside the task is bounded, so the shutdown always finishes. The old
  100 ms limit was shorter than the 500 ms the QEMU task can spend waiting for
  the audio player's credit. Two tasks then ran at once, and QEMU hung while it
  started a cartridge.

Measured on `breadboard1` on 2026-11-04 (`spiriti-napoli97`, `asteroids`,
`bachdemo`, 20 s per case) with a test build, not part of the repository, that
counted I2S underruns (`on_send_q_ovf`) and the longest gap between writes:

| Firmware | Console port closed | `/api/runtime` requests | `/api/screenshot.bmp` requests |
|---|---|---|---|
| `c53c491` (tracing on, + 2) | 6 underruns, 51 ms gap | not measured | not measured |
| tracing off, + 2 | 0 underruns, 3 ms gap | 1,600-2,000 underruns, 80-99 ms gaps | 2,400-2,600 underruns, 143-223 ms gaps |
| tracing off, + 6 | 0 underruns | 0 underruns, gap ≤ 10 ms | 0 underruns, gap ≤ 10 ms |

Requests for a missing page cost about the same network time as `/api/runtime`
and caused few underruns, because they never wait for the main loop's locks. That
points to priority inheritance as the cause. Heavy HTTP polling still lowers the
frame rate (Bach: 231 to 38 frames per 20 s with back-to-back screenshots),
because the network tasks use the CPU. The sound no longer breaks up.

## 3. Advancing the Tracker (`prg32_audio_tracker_step`)

This is where the actual track data is interpreted. Inside `audio_tracker.c`, `prg32_audio_tracker_step` receives the elapsed time and does the following:

1. It adds `elapsed_ms` to `tracker->tick_accum`.
2. It enters a `while` loop that runs as long as the track is active.

Inside this `while` loop, the tracker handles timing and event execution:
- **If it's waiting:** If `tracker->next_delta > 0`, it calculates `ms_per_tick` from the current tempo (BPM). If `tick_accum < ms_per_tick`, it breaks out of the loop and waits for the next call. Otherwise it subtracts `ms_per_tick` from `tick_accum`, decrements `next_delta`, and loops. Calculating `ms_per_tick` for every tick ensures `SET_TEMPO` takes effect instantly. Waiting is the **only** thing that consumes ticks.
- **If it's time to play:** If `tracker->next_delta == 0`, it fetches the next `prg32_audio_event_t` from the track data without consuming any time.
- It sets `tracker->next_delta = event.delta_ticks`. This establishes the wait time *after* the current event.
- It calls `execute_event(&event)` to actually perform the action (or handles `JUMP`/`END` itself).

> [!NOTE]
> Because fetching an event consumes no time, multiple events with `delta_ticks = 0` (like a chord) are processed in the exact same tick. The first events of a track run on the very first `prg32_audio_tracker_step` call after `prg32_audio_play_track`, at the end of the first millisecond the engine renders.

> [!IMPORTANT]
> One step executes at most `PRG32_AUDIO_TRACKER_MAX_EVENTS_PER_STEP` (256) events. This protects the audio task from malformed tracks, such as a delta-0 `JUMP` to itself, that would otherwise never wait. Any remaining events resume on the next step.

## 4. Executing Events (`execute_event`)

The `execute_event` function acts as a large `switch` statement for the different tracker commands:

- **`PRG32_AUDIO_CMD_NOTE_ON`**:
  It calls `prg32_audio_note_on_bus(...)`, which is `prg32_audio_note_on` with the voice placed on the music bus ([buses](audio_engine.md#buses-and-lost-voices)). It uses the event's `arg0` modulo 8 as the channel number (`PRG32_AUDIO_TRACKER_CHANNELS`: tracks keep to channels 0 to 7 on every target, so the ESP32-P4's voices 8 to 31 stay the cartridge's; [voices and reserves](audio_engine.md#voices-and-reserves)). It passes the **channel number as both the channel AND the instrument ID**. It uses `arg1` as the MIDI note. `PRG32_AUDIO_CMD_PLAY_SAMPLE` likewise plays its sample on the music bus.
- **`PRG32_AUDIO_CMD_NOTE_OFF`**:
  It calls `prg32_audio_note_off_bus(event->arg0, PRG32_AUDIO_BUS_MUSIC)` for a channel below 8: a note-off, except on a cartridge voice that the SFX bus's reserve keeps. `SET_VOLUME` and `SET_PAN` below likewise ignore a channel of 8 or more.
- **`PRG32_AUDIO_CMD_SET_VOLUME`**:
  It updates the internal `g_prg32_audio.channel_volume` array for the given channel.
- **`PRG32_AUDIO_CMD_SET_PAN`**:
  It updates the panning for the given channel.
- **`PRG32_AUDIO_CMD_SET_TEMPO`**:
  It updates the tracker's internal BPM, which immediately changes the `ms_per_tick` calculation.

## 5. Playing the Note (`prg32_audio_note_on`)

When a `NOTE_ON` event occurs, the execution reaches the same code as `prg32_audio_note_on` in `audio_mixer.c`, with the music bus.

1. It looks up the instrument definition (`g_prg32_audio.instruments[instrument]`). Remember, for tracks, the instrument ID is implicitly the channel number.
2. If the instrument isn't registered or isn't present, **it ignores the note** and counts it as dropped (`prg32_audio_loss_count`, since Phase D increment 6).
3. It converts the requested MIDI note into an internal pitch step value using a ratio lookup table (`note_pitch()`).
4. It allocates the requested channel (or finds a free voice) in the `g_prg32_audio.voices` array.
5. It configures the voice:
   - Sets `voice->active = true`.
   - Copies the instrument's envelope parameters (attack, decay, sustain, release).
   - If it's a procedural synth (indicated by the `PRG32_AUDIO_SYNTH_MARKER` bit), it initializes the waveform generator.
   - If it's a PCM sample, it sets up the sample start/loop points.

## 6. Audio Generation

Once the voice is marked as `active`, the next iteration of the `audio_task`'s mixing phase (`prg32_audio_mix_stereo` or `prg32_audio_mix_mono`) will see it.

The mixer will step through the voice's synth generator (or PCM sample buffer), apply the ADSR envelope, apply the channel volume and master volume, apply the stereo panning, and accumulate the result into the final audio buffer sent to the speakers.
