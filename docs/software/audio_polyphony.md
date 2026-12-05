# PRG32 Audio API Reference & Polyphony Guide

The PRG32 platform provides two distinct sets of audio APIs: the **Advanced I2S Mixer API** (for high-quality, asynchronous polyphony and trackers) and the **Legacy Buzzer API** (for simple, blocking sound generation on older hardware).

This document explains every available audio function, how they overlap, and how to manage polyphony effectively.

---

## 1. Advanced Mixer API (Asynchronous)

These functions are part of the modern, non-blocking I2S audio engine. They allow you to play multiple notes simultaneously without pausing your game's execution.

### Voice & Note Control
*   `void prg32_audio_note_on(uint8_t channel, uint8_t instrument, uint8_t note, uint8_t volume);`
    *   **Description:** Starts playing a specific MIDI `note` on a given `channel` using the specified `instrument` ID.
    *   **Usage:** Use this for dynamic in-game sound effects or manual music sequencing.
*   `void prg32_audio_note_on_pan(uint8_t channel, uint8_t instrument, uint8_t note, uint8_t volume, int8_t pan);`
    *   **Description:** Same as above, but explicitly overrides the instrument's default stereo panning (-64 to +63).
*   `void prg32_audio_note_off(uint8_t channel);`
    *   **Description:** Stops the note currently playing on the specified `channel`. For synth instruments, this triggers the ADSR Release phase rather than cutting the audio instantly.
*   `void prg32_audio_note(uint8_t channel, uint8_t instrument, uint8_t note, uint8_t volume, uint32_t duration_ms);`
    *   **Description:** An asynchronous helper that acts like `prg32_audio_note_on`, but automatically schedules the note to turn off after `duration_ms`.
*   `void prg32_audio_stop_channel(int channel);` / `void prg32_audio_stop_all(void);`
    *   **Description:** Instantly kills the audio on a channel (or all channels), bypassing any ADSR release fade-out.

### Melody Playback (Blocking)
*   `void prg32_audio_notes(uint8_t channel, uint8_t instrument, uint8_t volume, const prg32_midi_note_t *notes, size_t count);`
    *   **Description:** Plays a sequential array of MIDI note/duration pairs. **Blocks execution** until the entire sequence finishes.

### Instruments & Asset Loading
To use the advanced API, you must have instruments registered. The engine provides **Instrument 0** (`PRG32_DEFAULT_INSTRUMENT_ID`) by default (a basic pulse wave). You can define additional instruments:
*   **Manual (C Code):** Define a `prg32_instrument_desc_t` (setting waveform type like `PRG32_AUDIO_SYNTH_TRI` and ADSR envelopes) and register it using `prg32_audio_register_instrument(id, &desc)`.
*   **Automated (Data-Driven):** Define instruments in a `.json` file, compile it into a binary blob using `generate_audio.py`, and load everything at once during cartridge init using `prg32_audio_load_assets(blob, size)`.

### PCM Sample Playback
*   `int prg32_audio_play_sample(uint16_t sample_id, uint8_t volume, uint16_t pitch);`
    *   **Description:** Automatically finds a free channel and plays a raw PCM sample. Returns the allocated channel ID, or -1 if the sample is not registered. When every channel is busy it takes channel 0 and returns 0, cutting whatever played there ([voice rules](audio_engine.md#voices-and-calls)).
*   `int prg32_audio_play_sample_pan(uint16_t sample_id, uint8_t volume, uint16_t pitch, int8_t pan);`
    *   **Description:** Same as above, but allows you to specify stereo panning.

### Tracker Engine
*   `void prg32_audio_play_track(uint16_t track_id);`
    *   **Description:** Arms the background tracker engine to begin playing the sequence of events defined in the specified track ID.
    *   **Note:** The tracker shares the same channels/voices as the manual APIs!
*   `void prg32_audio_stop_track(void);`
    *   **Description:** Stops the tracker from advancing. Does *not* automatically send `note_off` to currently playing channels.
*   `void prg32_audio_set_tempo(uint16_t bpm);`
    *   **Description:** Dynamically changes the beats-per-minute of the tracker engine.

### Global & Channel Mixing
*   `void prg32_audio_set_master_volume(uint8_t volume);`
*   `void prg32_audio_set_channel_volume(uint8_t channel, uint8_t volume);`
*   `void prg32_audio_set_channel_pan(uint8_t channel, int8_t pan);`

### Music and SFX Buses
*   `void prg32_audio_set_bus_volume(uint8_t bus, uint8_t volume);`
    *   **Description:** Sets the volume of `PRG32_AUDIO_BUS_MUSIC` (0, the tracker's voices) or `PRG32_AUDIO_BUS_SFX` (1, the sounds your code starts). 255 is unity, the default.
*   `void prg32_audio_set_channel_bus(uint8_t channel, uint8_t bus);`
    *   **Description:** Puts the notes your code starts on `channel` on a bus, for example the channels you play your music on with `prg32_audio_note`.
*   `uint8_t prg32_audio_free_voices(void);` and `uint32_t prg32_audio_loss_count(uint8_t kind);`
    *   **Description:** How many voices are free, and how many sounds were stolen, cut by the other bus, or dropped since your cartridge was loaded ([buses and lost voices](audio_engine.md#buses-and-lost-voices)).

### Voices and Reserves
*   `uint8_t prg32_audio_voice_count(void);`
    *   **Description:** The voices of this firmware: 8 on the ESP32-C6 and QEMU, 32 on the ESP32-P4.
*   `int prg32_audio_reserve_voices(uint8_t bus, uint8_t count);`
    *   **Description:** Guarantees `count` voices to a bus: while it plays fewer, the other bus can neither take its free voices nor cut its voices, and a start the rule refuses is counted. Returns -1 when the two reserves would exceed the voices ([voices and reserves](audio_engine.md#voices-and-reserves)).
*   `uint8_t prg32_audio_bus_voices(uint8_t bus);`
    *   **Description:** How many voices play on a bus.

### Scheduled Calls
*   `uint32_t prg32_audio_clock_ms(void);`
    *   **Description:** Engine time in milliseconds. Read it once, then add to it.
*   `int prg32_audio_note_at(uint32_t at_ms, uint8_t channel, uint8_t instrument, uint8_t note, uint8_t volume, uint32_t duration_ms);`, `int prg32_audio_note_off_at(uint32_t at_ms, uint8_t channel);`, `int prg32_audio_play_sample_at(uint32_t at_ms, uint16_t sample_id, uint8_t volume, uint16_t pitch, int8_t pan);`
    *   **Description:** The same calls, made by the engine at engine millisecond `at_ms`, so rhythms keep their timing on every board. They return 0 when queued and -1 when the 32-call queue is full. A time already past plays at the next millisecond and is counted late ([scheduled commands](audio_engine.md#scheduled-commands)).
*   `int prg32_audio_set_channel_volume_at(uint32_t at_ms, uint8_t channel, uint8_t volume);`, `int prg32_audio_set_channel_pan_at(uint32_t at_ms, uint8_t channel, int8_t pan);`, `int prg32_audio_set_bus_volume_at(uint32_t at_ms, uint8_t bus, uint8_t volume);`, `int prg32_audio_set_tempo_at(uint32_t at_ms, uint16_t bpm);`
    *   **Description:** Volume, pan, bus volume and tempo changes on the same queue, for fades and tempo changes on exact frames (ABI 1.14).

### Channel Mix
*   `int prg32_audio_set_mix_mode(uint8_t mode);`
    *   **Description:** `PRG32_AUDIO_MIX_SHARED` (the default at every load): one volume and pan per channel, shared by the music and your effects. `PRG32_AUDIO_MIX_PER_BUS`: the music bus and the SFX bus each keep their own, so the track's volume and pan changes leave your effects alone and the other way round. Returns -1 for another value ([channel mix per bus](audio_engine.md#channel-mix-per-bus)).

### Voice Handles
*   `int prg32_audio_play_sample_handle(uint16_t sample_id, uint8_t volume, uint16_t pitch, int8_t pan);`, `int prg32_audio_note_handle(uint8_t channel, uint8_t instrument, uint8_t note, uint8_t volume, uint32_t duration_ms);`
    *   **Description:** `play_sample_pan` and `prg32_audio_note` (`duration_ms` 0: until released) that return a handle (above 0) naming that one sound, -1 when nothing started, or -2 when a reserve refused it (ABI 1.15).
*   `int prg32_audio_voice_playing(int handle);`, `int prg32_audio_voice_stop(int handle);`, `int prg32_audio_voice_release(int handle);`, `int prg32_audio_voice_set_volume(int handle, uint8_t volume);`, `int prg32_audio_voice_set_pan(int handle, int8_t pan);`, `int prg32_audio_voice_set_pitch(int handle, uint16_t pitch);`
    *   **Description:** Ask about, stop, release, or change that sound alone (its own volume and pan, not the channel's). Once the sound has ended, even if its voice now plays something else, they do nothing and return -1 ([voice handles](audio_engine.md#voice-handles)).
*   `int prg32_audio_release_sample(uint16_t sample_id);`
    *   **Description:** Stop every voice playing a sample and forget the sample until the next load; returns the voices stopped ([sample lifetime](audio_engine.md#sample-lifetime-and-unload)).

### MOD Playback
*   `int prg32_audio_mod_play(const uint8_t *mod, uint32_t size, uint8_t flags);`
    *   **Description:** Plays a ProTracker module kept in your cartridge on the music bus, channel c on voice c (4 channels; 1 to 32, up to the voice count, with the `audio_mod_extended` feature of increment 12); `PRG32_AUDIO_MOD_LOOP` repeats the song. Returns 0, or a negative `PRG32_AUDIO_MOD_ERR_*` value and plays nothing. It replaces a playing track, and `prg32_audio_play_track` replaces it ([MOD playback](audio_engine.md#mod-playback)).
*   `void prg32_audio_mod_stop(void);` and `uint32_t prg32_audio_mod_position(void);`
    *   **Description:** Stop the module; read `(order << 8) | row`, or `PRG32_AUDIO_MOD_STOPPED`.

Every cartridge starts with a fresh mixer. Loading a cartridge's audio block,
or clearing the audio assets, stops every voice and the tracker, sets every
channel volume to 255 and centres every pan; it also puts every bus back at 255,
every channel on the SFX bus, the loss counters and voice reserves at 0,
empties the queue of scheduled calls, stops a playing module, and returns to the shared channel mix. Starting a voice stores its volume
as the channel volume, and tracker notes play at the channel volume, so without
this reset the sounds of the setup menu or of the previous cartridge would
change how the next cartridge's notes sound.

---

## 2. Legacy / Buzzer API (Synchronous)

> [!WARNING]
> **Blocking Behavior:** These legacy APIs are **strictly blocking**. When you call them, your game's CPU thread will sleep (`vTaskDelay`) until the sound finishes playing! They are prefixed with `prg32_buzzer_` and are designed to drive the passive PWM hardware directly.

*   `void prg32_buzzer_tone(uint32_t hz, uint32_t ms, uint16_t duty);`
    *   **Description:** Plays a tone directly on the hardware buzzer with a specific frequency (Hz) and PWM duty cycle. Blocks execution.
    *   **Note:** In QEMU, where the physical buzzer is disabled, this uses audio mixer channel 0 and the default instrument. Frequency is rounded to the nearest MIDI note and duty is scaled to mixer volume.
*   `void prg32_buzzer_play_notes(const prg32_note_t *notes, size_t count);`
    *   **Description:** Plays a sequential array of raw frequency/duration pairs on the buzzer. Blocks execution.
*   `void prg32_buzzer_sample_u8(const uint8_t *samples, size_t count, uint32_t sample_rate);`
    *   **Description:** A highly legacy function that uses CPU microsecond delays (`esp_rom_delay_us`) to manually bit-bang 8-bit PCM audio directly to the PWM buzzer for low-quality digital audio.

---

## 3. Polyphony & Channel Management

Polyphony (playing multiple sounds at once) is exclusively handled by the **Advanced Mixer API** by utilizing different **channels** (0 through `prg32_audio_voice_count() - 1`: 0 to 7 on the ESP32-C6 and QEMU, 0 to 31 on the ESP32-P4). Tracks always play on channels 0 to 7.

### Manual Polyphony
To play a chord manually, issue multiple non-blocking `prg32_audio_note_on` (or `prg32_audio_note`) calls targeting different channels:
```c
prg32_audio_note(0, PRG32_DEFAULT_INSTRUMENT_ID, 60, 255, 500); // C on channel 0
prg32_audio_note(1, PRG32_DEFAULT_INSTRUMENT_ID, 64, 255, 500); // E on channel 1
prg32_audio_note(2, PRG32_DEFAULT_INSTRUMENT_ID, 67, 255, 500); // G on channel 2
```

### Automated Polyphony (Tracker)
When authoring a background music track in the data-driven tracker format, polyphony is achieved using the `delta` (time delay) parameter. Setting `delta = 0` tells the tracker to execute the next event in the exact same frame.
```json
[
  {"delta": 0, "command": "NOTE_ON", "arg0": 0, "arg1": 60},
  {"delta": 0, "command": "NOTE_ON", "arg0": 1, "arg1": 64},
  {"delta": 4, "command": "NOTE_ON", "arg0": 2, "arg1": 67}
]
```
*(The engine processes the first three notes instantly before waiting 4 ticks).*

### Resolving API Conflicts
Because the automated Tracker Engine and your manual C code share the same physical channel pool, they can cut each other off. If the tracker plays a note on Channel 4, it is literally calling `prg32_audio_note_on(4, ...)` under the hood.

**Best Practice:**
Partition your voices explicitly.
1. When composing your `.json` tracker music, restrict it to using channels `0` through `5`.
2. When triggering sound effects from your game code, ensure you only call `prg32_audio_note_on` or `prg32_audio_play_sample` targeting channels `6` and `7`.
3. Reserve the voices your effects must never lose: `prg32_audio_reserve_voices(PRG32_AUDIO_BUS_SFX, 2)` keeps two voices for `prg32_audio_play_sample` that the music can neither take nor cut ([voices and reserves](audio_engine.md#voices-and-reserves)). On the ESP32-P4, channels 8 to 31 are yours alone: no track plays on them. A MOD plays on channels 0 to 3; with 8 voices an SFX reserve of up to 4 leaves it all four.
4. While testing, read `prg32_audio_loss_count()` (or `/api/runtime`): a
   count that grows shows where your music and effects cut each other. Check
   `prg32_audio_free_voices()` before an effect that may skip.
5. Avoid the Legacy Buzzer APIs entirely in modern cartridges unless you are building a simple, single-threaded application that doesn't need to run game logic while sound is playing.
