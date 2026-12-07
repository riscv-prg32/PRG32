#ifndef PRG32_AUDIO_H
#define PRG32_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PRG32_AUDIO_PAN_LEFT   (-64)
#define PRG32_AUDIO_PAN_CENTER 0
#define PRG32_AUDIO_PAN_RIGHT  63

#define PRG32_DEFAULT_INSTRUMENT_ID 0

#define PRG32_AUDIO_BLOCK_MAGIC "AUD0"
#define PRG32_AUDIO_BLOCK_VERSION 1

#define PRG32_AUDIO_SAMPLE_LOOP (1u << 0)
/* Phase D increment 5 (docs/software/audio_engine.md#16-bit-samples-and-interpolation).
 * PCM16: the data is signed 16-bit little-endian, two bytes per sample;
 * length, loop_start, and loop_end still count samples. A cartridge whose AUDIO
 * block holds one requires PRG32_FEATURE_AUDIO_PCM16: older firmware would
 * read the bytes as 8-bit samples. INTERPOLATE: linear interpolation between
 * neighbouring samples instead of the nearest one, for 8-bit and 16-bit data;
 * older firmware ignores it and plays the nearest sample. Samples with neither
 * flag play exactly as before. */
#define PRG32_AUDIO_SAMPLE_PCM16 (1u << 1)
#define PRG32_AUDIO_SAMPLE_INTERPOLATE (1u << 2)
/* Phase D increment 10: a sample may hold 65536 samples and more; it ends and
 * loops where it should (finding 10). Firmware without
 * PRG32_FEATURE_AUDIO_LONG_SAMPLES wraps such a sample to its start after
 * sample 65535, so a cartridge with one requires that feature. */

/* Values 0..63 remain ordinary PCM sample slots.  Bit 15 selects a
 * procedural instrument without changing prg32_instrument_desc_t. */
#define PRG32_AUDIO_SYNTH_MARKER 0x8000u
#define PRG32_AUDIO_SYNTH_WAVE_TRIANGLE 0u
#define PRG32_AUDIO_SYNTH_WAVE_SAW      1u
#define PRG32_AUDIO_SYNTH_WAVE_PULSE    2u
#define PRG32_AUDIO_SYNTH_WAVE_NOISE    3u
#define PRG32_AUDIO_SYNTH_ID(waveform, pulse_width, cutoff, resonance) \
    ((uint16_t)(PRG32_AUDIO_SYNTH_MARKER | \
                (((uint16_t)(resonance) & 0x03u) << 10) | \
                (((uint16_t)(cutoff) & 0x0fu) << 6) | \
                (((uint16_t)(pulse_width) & 0x0fu) << 2) | \
                ((uint16_t)(waveform) & 0x03u)))
#define PRG32_AUDIO_SYNTH_TRI(cutoff, resonance) \
    PRG32_AUDIO_SYNTH_ID(PRG32_AUDIO_SYNTH_WAVE_TRIANGLE, 8, cutoff, resonance)
#define PRG32_AUDIO_SYNTH_SAW(cutoff, resonance) \
    PRG32_AUDIO_SYNTH_ID(PRG32_AUDIO_SYNTH_WAVE_SAW, 8, cutoff, resonance)
#define PRG32_AUDIO_SYNTH_PULSE(pulse_width, cutoff, resonance) \
    PRG32_AUDIO_SYNTH_ID(PRG32_AUDIO_SYNTH_WAVE_PULSE, pulse_width, cutoff, resonance)
#define PRG32_AUDIO_SYNTH_NOISE(cutoff, resonance) \
    PRG32_AUDIO_SYNTH_ID(PRG32_AUDIO_SYNTH_WAVE_NOISE, 8, cutoff, resonance)
#define PRG32_AUDIO_IS_SYNTH_ID(sample_id) \
    ((((uint16_t)(sample_id)) & PRG32_AUDIO_SYNTH_MARKER) != 0u)

typedef enum {
    PRG32_AUDIO_MODE_MONO = 1,
    PRG32_AUDIO_MODE_STEREO = 2
} prg32_audio_mode_t;

typedef enum {
    PRG32_AUDIO_CMD_NOTE_ON = 1,
    PRG32_AUDIO_CMD_NOTE_OFF = 2,
    PRG32_AUDIO_CMD_SET_VOLUME = 3,
    PRG32_AUDIO_CMD_SET_PAN = 4,
    PRG32_AUDIO_CMD_SET_TEMPO = 5,
    PRG32_AUDIO_CMD_PLAY_SAMPLE = 6,
    PRG32_AUDIO_CMD_JUMP = 7,
    PRG32_AUDIO_CMD_END = 255,
} prg32_audio_command_t;

typedef struct {
    uint32_t sample_rate;
    prg32_audio_mode_t mode;
    uint8_t max_voices;
    int gpio_bclk;
    int gpio_lrclk;
    int gpio_data;
    int gpio_sd;
} prg32_audio_config_t;

typedef struct {
    uint32_t offset;
    uint32_t length;
    uint32_t loop_start;
    uint32_t loop_end;
    uint16_t base_note;
    uint8_t flags;
    uint8_t reserved;
} prg32_sample_desc_t;

typedef struct {
    uint16_t sample_id;
    uint8_t default_volume;
    int8_t default_pan;
    uint8_t attack;
    uint8_t decay;
    uint8_t sustain;
    uint8_t release;
} prg32_instrument_desc_t;

typedef struct {
    uint8_t delta_ticks;
    uint8_t command;
    uint8_t arg0;
    uint8_t arg1;
} prg32_audio_event_t;

typedef struct {
    uint32_t event_offset;
    uint32_t event_count;
} prg32_audio_track_desc_t;

typedef struct __attribute__((packed)) {
    char magic[4];
    uint16_t version;
    uint16_t header_size;
    uint16_t sample_count;
    uint16_t instrument_count;
    uint16_t track_count;
    uint16_t reserved;
    uint32_t samples_offset;
    uint32_t instruments_offset;
    uint32_t tracks_offset;
    uint32_t events_offset;
    uint32_t data_offset;
    uint32_t block_size;
} prg32_audio_block_header_t;

bool prg32_audio_init(const prg32_audio_config_t *config);
void prg32_audio_shutdown(void);
const char *prg32_audio_last_error(void);

prg32_audio_mode_t prg32_audio_get_mode(void);
void prg32_audio_set_mode(prg32_audio_mode_t mode);
int prg32_audio_is_ready(void);

int prg32_audio_register_sample(uint16_t sample_id,
                                const uint8_t *samples,
                                uint32_t length,
                                uint16_t base_note,
                                uint8_t flags,
                                uint32_t loop_start,
                                uint32_t loop_end);
int prg32_audio_register_instrument(uint16_t instrument_id,
                                    const prg32_instrument_desc_t *instrument);
int prg32_audio_register_track(uint16_t track_id,
                               const prg32_audio_event_t *events,
                               uint32_t event_count);
int prg32_audio_load_block(const void *block, size_t block_size);
void prg32_audio_clear_assets(void);

int prg32_audio_play_sample(uint16_t sample_id, uint8_t volume, uint16_t pitch);
int prg32_audio_play_sample_pan(uint16_t sample_id,
                                uint8_t volume,
                                uint16_t pitch,
                                int8_t pan);

typedef struct {
    uint8_t note;
    uint16_t duration_ms;
} prg32_midi_note_t;

void prg32_audio_stop_channel(int channel);
void prg32_audio_stop_all(void);

void prg32_audio_note_on(uint8_t channel,
                         uint8_t instrument,
                         uint8_t note,
                         uint8_t volume);
void prg32_audio_note_on_pan(uint8_t channel,
                             uint8_t instrument,
                             uint8_t note,
                             uint8_t volume,
                             int8_t pan);
void prg32_audio_note_off(uint8_t channel);

void prg32_audio_note(uint8_t channel, uint8_t instrument, uint8_t note,
                      uint8_t volume, uint32_t duration_ms);
void prg32_audio_notes(uint8_t channel, uint8_t instrument, uint8_t volume,
                       const prg32_midi_note_t *notes, size_t count);

void prg32_audio_play_track(uint16_t track_id);
void prg32_audio_stop_track(void);
void prg32_audio_set_tempo(uint16_t bpm);

void prg32_audio_set_default_master_volume(uint8_t volume);
void prg32_audio_set_master_volume(uint8_t volume);
void prg32_audio_set_channel_volume(uint8_t channel, uint8_t volume);
void prg32_audio_set_channel_pan(uint8_t channel, int8_t pan);

/* Music and SFX buses and lost voices (Phase D increment 6, feature
 * PRG32_FEATURE_AUDIO_BUSES; docs/software/audio_engine.md#buses-and-lost-voices).
 * Voices the tracker starts play on the music bus; voices a cartridge starts
 * play on the bus of their channel (SFX unless prg32_audio_set_channel_bus
 * moved it), and play_sample always on the SFX bus. A bus volume of 255 is
 * unity, so a cartridge that never sets one sounds as before. */
#define PRG32_AUDIO_BUS_MUSIC 0u
#define PRG32_AUDIO_BUS_SFX   1u
#define PRG32_AUDIO_BUS_COUNT 2u

/* Kinds for prg32_audio_loss_count: a voice taken from another sound because
 * every voice was busy (play_sample takes voice 0); a sounding voice cut by a
 * start from the other bus on its channel; a requested note or sample that
 * did not start (channel past the voices, unregistered instrument, missing
 * sample). */
#define PRG32_AUDIO_LOSS_STOLEN     0u
#define PRG32_AUDIO_LOSS_OVERRIDDEN 1u
#define PRG32_AUDIO_LOSS_DROPPED    2u
/* Increment 7 (scheduled commands): a scheduled call whose time had already
 * come when it was queued (it acts at the next millisecond), and a scheduled
 * call refused because the queue was full. */
#define PRG32_AUDIO_LOSS_LATE       3u
#define PRG32_AUDIO_LOSS_QUEUE_FULL 4u
/* Increment 8 (voice reserves): a start refused because it would take a
 * voice the other bus has reserved. */
#define PRG32_AUDIO_LOSS_RESERVED   5u
/* Increment 14 (voice handles): a handle call on a voice that has ended or
 * now plays another sound; the call does nothing. */
#define PRG32_AUDIO_LOSS_STALE      6u
#define PRG32_AUDIO_LOSS_KINDS      7u

void prg32_audio_set_bus_volume(uint8_t bus, uint8_t volume);
void prg32_audio_set_channel_bus(uint8_t channel, uint8_t bus);
uint32_t prg32_audio_loss_count(uint8_t kind);
uint8_t prg32_audio_free_voices(void);

/* Voices and reserves (Phase D increment 8, feature PRG32_FEATURE_AUDIO_VOICES;
 * docs/software/audio_engine.md#voices-and-reserves). prg32_audio_voice_count
 * is the number of voices of this firmware (8 on the ESP32-C6 and QEMU, 32 on
 * the ESP32-P4); channels are 0 to that number minus one. A bus with a reserve
 * of n always gets a voice while fewer than n of its voices play: the other bus
 * neither takes the free voices it is owed nor cuts its voices while it has n or
 * fewer. With both reserves 0, the default, every start behaves as before.
 * prg32_audio_reserve_voices returns 0, or -1 for a bus number of 2 or more or
 * when the two reserves would add up to more than the voices (nothing changes).
 * prg32_audio_bus_voices is the number of voices playing on a bus. */
uint8_t prg32_audio_voice_count(void);
int prg32_audio_reserve_voices(uint8_t bus, uint8_t count);
uint8_t prg32_audio_bus_voices(uint8_t bus);

/* Scheduled commands (Phase D increment 7, feature PRG32_FEATURE_AUDIO_SCHEDULE;
 * docs/software/audio_engine.md#scheduled-commands). prg32_audio_clock_ms is
 * engine time: the whole milliseconds the engine has rendered. A call
 * scheduled for engine millisecond `at_ms` acts from the first frame of that
 * millisecond, as a tracker event does, whatever the buffer size and whenever
 * the cartridge's frame runs. The queue holds PRG32_AUDIO_SCHEDULE_SLOTS
 * calls; the _at calls return 0 when queued and -1 when the queue is full. */
#define PRG32_AUDIO_SCHEDULE_SLOTS 32u

uint32_t prg32_audio_clock_ms(void);
int prg32_audio_note_at(uint32_t at_ms, uint8_t channel, uint8_t instrument,
                        uint8_t note, uint8_t volume, uint32_t duration_ms);
int prg32_audio_note_off_at(uint32_t at_ms, uint8_t channel);
int prg32_audio_play_sample_at(uint32_t at_ms, uint16_t sample_id, uint8_t volume,
                               uint16_t pitch, int8_t pan);

/* Channel mix per bus and scheduled mix calls (Phase D increment 13, feature
 * PRG32_FEATURE_AUDIO_MIX; docs/software/audio_engine.md#channel-mix-per-bus).
 * In the shared mix mode, the default, every channel has one volume and pan,
 * used by whatever voice plays on it: a track's SET_VOLUME changes a sound
 * effect on that channel, and a sound effect's volume becomes the volume of
 * the track's next notes there (findings 4 and 9). In the per-bus mode each
 * channel has one mix for the music bus (the tracker, the MOD player, notes on
 * channels moved to it) and one for the SFX bus; a voice uses and its start
 * writes its own bus's mix, and prg32_audio_set_channel_volume and _pan set
 * the mix of the channel's bus (prg32_audio_set_channel_bus). Switching to the
 * per-bus mode copies the shared mix to the SFX mix, so no voice changes at
 * the switch. Every cartridge load returns to the shared mode.
 * prg32_audio_set_mix_mode returns 0, or -1 for an unknown mode (nothing
 * changes). The _at calls queue the immediate call for engine millisecond
 * at_ms, as prg32_audio_note_at does (same queue, return values, and late and
 * queue-full counts); an argument the immediate call ignores is found when the
 * call runs and ignored then. */
#define PRG32_AUDIO_MIX_SHARED  0u
#define PRG32_AUDIO_MIX_PER_BUS 1u

int prg32_audio_set_mix_mode(uint8_t mode);
int prg32_audio_set_channel_volume_at(uint32_t at_ms, uint8_t channel, uint8_t volume);
int prg32_audio_set_channel_pan_at(uint32_t at_ms, uint8_t channel, int8_t pan);
int prg32_audio_set_bus_volume_at(uint32_t at_ms, uint8_t bus, uint8_t volume);
int prg32_audio_set_tempo_at(uint32_t at_ms, uint16_t bpm);

/* Voice handles and sample release (Phase D increment 14, feature
 * PRG32_FEATURE_AUDIO_HANDLES; docs/software/audio_engine.md#voice-handles).
 * play_sample and note_on name a voice by its number, and that number soon
 * plays something else: the sample ends and the voice starts another sound,
 * or the tracker takes it. A handle names one start of one voice: each voice
 * counts its starts (its generation), and a handle is
 * (generation << 8) | voice, always above 0. A handle call acts only while
 * that voice still plays that start (a synth note's release included);
 * otherwise it does nothing, returns PRG32_AUDIO_VOICE_ERR_STALE and counts
 * PRG32_AUDIO_LOSS_STALE. prg32_audio_voice_playing asks without counting.
 * The volume and pan calls change the voice alone, never its channel's mix.
 * prg32_audio_play_sample_handle is play_sample_pan; prg32_audio_note_handle
 * is prg32_audio_note (duration_ms 0: until released), except that a note
 * that does not start sets no timer (finding 3). Both return the handle, or
 * -1 (nothing started) or -2 (refused for the other bus's reserve).
 * prg32_audio_release_sample stops every voice playing a registered sample
 * and forgets it; once it returns, the engine never reads the sample's
 * memory again, so the cartridge may reuse it. It returns the number of
 * voices it stopped, or -1 for a sample number past the table. */
#define PRG32_AUDIO_VOICE_ERR_STALE    (-1)
#define PRG32_AUDIO_VOICE_ERR_RESERVED (-2)
#define PRG32_AUDIO_VOICE_ERR_KIND     (-3)

int prg32_audio_play_sample_handle(uint16_t sample_id, uint8_t volume,
                                   uint16_t pitch, int8_t pan);
int prg32_audio_note_handle(uint8_t channel, uint8_t instrument, uint8_t note,
                            uint8_t volume, uint32_t duration_ms);
int prg32_audio_voice_playing(int handle);
int prg32_audio_voice_stop(int handle);
int prg32_audio_voice_release(int handle);
int prg32_audio_voice_set_volume(int handle, uint8_t volume);
int prg32_audio_voice_set_pan(int handle, int8_t pan);
int prg32_audio_voice_set_pitch(int handle, uint16_t pitch);
int prg32_audio_release_sample(uint16_t sample_id);

/* MOD playback (Phase D increment 9, feature PRG32_FEATURE_AUDIO_MOD;
 * docs/software/audio_engine.md#mod-playback). A 4-channel ProTracker module
 * ("M.K.", "M!K!", "4CHN" or "FLT4") plays from the cartridge's own memory,
 * which must stay valid while it plays, on voices 0 to 3 and the music bus.
 * With PRG32_FEATURE_AUDIO_MOD_EXTENDED (increment 12) a module may have 1 to
 * 32 channels ("6CHN", "8CHN", "16CH", ...), channel c on voice c, up to the
 * engine's voice count (prg32_audio_voice_count), and the E commands, 8xx and
 * E8x panning play; older firmware refuses such a module with
 * PRG32_AUDIO_MOD_ERR_FORMAT and ignores the E commands it lacks. With
 * PRG32_FEATURE_AUDIO_MOD_INVERT_LOOP (increment 19) EFx inverts the bytes
 * of a sample's loop, kept in RAM: the module's memory is still only read.
 * It replaces a playing AUD0 track, and prg32_audio_play_track stops it.
 * prg32_audio_mod_play returns 0, or a PRG32_AUDIO_MOD_ERR_* value and plays
 * nothing. prg32_audio_mod_position is (order << 8) | row while it plays,
 * PRG32_AUDIO_MOD_STOPPED otherwise. */
#define PRG32_AUDIO_MOD_LOOP           (1u << 0)
#define PRG32_AUDIO_MOD_ERR_ARGS       (-1)
#define PRG32_AUDIO_MOD_ERR_FORMAT     (-2)
#define PRG32_AUDIO_MOD_ERR_TRUNCATED  (-3)
/* Returned only by firmware without PRG32_FEATURE_AUDIO_LONG_SAMPLES, for a
 * sample over 65535 bytes; since increment 10 every sample length plays. */
#define PRG32_AUDIO_MOD_ERR_SAMPLE     (-4)
/* More channels than the engine has voices (increment 12). */
#define PRG32_AUDIO_MOD_ERR_CHANNELS   (-5)
#define PRG32_AUDIO_MOD_STOPPED        0xffffffffu

int prg32_audio_mod_play(const uint8_t *mod, uint32_t size, uint8_t flags);
void prg32_audio_mod_stop(void);
uint32_t prg32_audio_mod_position(void);

void prg32_audio_mix_mono(int16_t *buffer, size_t frames);
void prg32_audio_mix_stereo(int16_t *buffer, size_t frames);
uint8_t prg32_audio_pan_left_gain(int8_t pan);
uint8_t prg32_audio_pan_right_gain(int8_t pan);

#ifdef __cplusplus
}
#endif

#endif
