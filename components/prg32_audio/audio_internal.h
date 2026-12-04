#ifndef PRG32_AUDIO_INTERNAL_H
#define PRG32_AUDIO_INTERNAL_H

#include "audio_config.h"
#include "audio_output_fir.h"
#include "prg32_audio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

typedef struct {
    const uint8_t *data;
    prg32_sample_desc_t desc;
    bool present;
} prg32_audio_sample_slot_t;

typedef struct {
    prg32_instrument_desc_t desc;
    bool present;
} prg32_audio_instrument_slot_t;

typedef struct {
    const prg32_audio_event_t *events;
    uint32_t event_count;
    bool present;
} prg32_audio_track_slot_t;

typedef struct {
    uint32_t phase;
    uint32_t phase_increment;
    uint32_t pulse_threshold;
    uint32_t lfsr;
    int32_t filter_low;
    int32_t filter_band;
    uint32_t envelope_level;
    uint32_t envelope_step;
    uint32_t sustain_level;
    uint8_t waveform;
    uint8_t cutoff;
    uint8_t resonance;
    uint8_t envelope_state;
    uint8_t attack;
    uint8_t decay;
    uint8_t sustain;
    uint8_t release;
} prg32_audio_synth_voice_t;

typedef struct {
    bool active;
    bool synth;
    uint16_t sample_id;
    uint32_t position_fp;
    uint32_t step_fp;
    uint8_t volume;
    int8_t pan;
    bool loop;
    uint32_t loop_start;
    uint32_t loop_end;
    int32_t duration_left_ms;
    /* PRG32_AUDIO_BUS_MUSIC or PRG32_AUDIO_BUS_SFX (increment 6). */
    uint8_t bus;
    prg32_audio_synth_voice_t synth_state;
} prg32_audio_voice_t;

/* One scheduled cartridge call (audio_schedule.c, increment 7). */
typedef enum {
    PRG32_AUDIO_SCHEDULED_NOTE = 1,
    PRG32_AUDIO_SCHEDULED_NOTE_OFF = 2,
    PRG32_AUDIO_SCHEDULED_SAMPLE = 3,
} prg32_audio_scheduled_kind_t;

typedef struct {
    bool used;
    uint8_t kind;          /* prg32_audio_scheduled_kind_t */
    uint8_t channel;
    uint8_t instrument;
    uint8_t note;
    uint8_t volume;
    int8_t pan;
    uint16_t sample_id;
    uint16_t pitch;
    uint32_t due_ms;       /* engine millisecond it acts at */
    uint32_t order;        /* queue order, for calls due at the same ms */
    uint32_t duration_ms;
} prg32_audio_scheduled_t;

typedef struct {
    bool active;
    uint16_t track_id;
    uint32_t event_index;
    uint32_t tick_accum;
    uint32_t next_delta;
    uint16_t tempo_bpm;
} prg32_audio_tracker_state_t;

typedef struct {
    bool initialized;
    bool i2s_ready;
    bool task_stop;
    prg32_audio_config_t config;
    uint8_t master_volume;
    uint8_t max_voices;
    uint8_t channel_volume[CONFIG_PRG32_AUDIO_MAX_VOICES];
    int8_t channel_pan[CONFIG_PRG32_AUDIO_MAX_VOICES];
    prg32_audio_voice_t voices[CONFIG_PRG32_AUDIO_MAX_VOICES];
    /* Buses and lost voices (increment 6): each bus's volume (255 = unity),
     * the bus of the notes a cartridge starts on each channel, and the
     * PRG32_AUDIO_LOSS_* counters since the engine reset or cartridge load. */
    uint8_t bus_volume[PRG32_AUDIO_BUS_COUNT];
    uint8_t channel_bus[CONFIG_PRG32_AUDIO_MAX_VOICES];
    uint32_t loss[PRG32_AUDIO_LOSS_KINDS];
    /* Voices each bus is guaranteed (increment 8); both 0 by default. */
    uint8_t reserve[PRG32_AUDIO_BUS_COUNT];
    /* Engine time in whole milliseconds rendered (wraps after 49.7 days), and
     * the scheduled cartridge calls (increment 7). */
    uint32_t clock_ms;
    prg32_audio_scheduled_t scheduled[PRG32_AUDIO_SCHEDULE_SLOTS];
    uint8_t scheduled_count;
    uint32_t schedule_order;
    prg32_audio_sample_slot_t samples[PRG32_AUDIO_MAX_SAMPLES];
    prg32_audio_instrument_slot_t instruments[PRG32_AUDIO_MAX_INSTRUMENTS];
    prg32_audio_track_slot_t tracks[PRG32_AUDIO_MAX_TRACKS];
    prg32_audio_tracker_state_t tracker;
    /* Logical audio clock: frames x 1000 not yet counted as a whole
     * millisecond (always < config.sample_rate). See prg32_audio_render(). */
    uint32_t clock_remainder;
    /* Engine frames rendered since the reset (prg32_audio_render). */
    uint64_t rendered_frames;
    /* Output stage (Phase D increment 2): the physical output rate, and the
     * resampler from PRG32_AUDIO_ENGINE_RATE to it. config.sample_rate is
     * always PRG32_AUDIO_ENGINE_RATE after a reset. */
    uint32_t output_rate;
    struct {
        /* Output position between `current` and `next`, in 1/output_rate
         * engine frames: 0 <= phase < output_rate. */
        uint32_t phase;
        /* Channels of the frames held here; 0 = not started (or the mode
         * changed): the next output frame starts from a fresh block. */
        uint8_t channels;
        uint16_t block_pos;
        uint16_t block_len;
        int16_t current[2];
        int16_t next[2];
        int16_t block[PRG32_AUDIO_ENGINE_BLOCK_FRAMES * 2];
        /* Anti-aliasing filter (increment 3): the Q15 taps chosen for the
         * output rate (audio_output_fir.h), or NULL when the output rate is
         * not below the engine rate; the last engine frames per channel, a
         * ring that `history_pos` points into (the newest frame). */
        const int16_t *fir;
        uint8_t history_pos;
        int16_t history[2][PRG32_AUDIO_OUTPUT_FIR_TAPS];
    } resampler;
    SemaphoreHandle_t lock;
    TaskHandle_t task;
} prg32_audio_state_t;

extern prg32_audio_state_t g_prg32_audio;

void prg32_audio_restore_defaults(void);
/* Clear the whole engine state and set the power-on values: the given
 * configuration and master volume, 120 BPM, full channel volume, centred pan.
 * Platform-independent; the host golden vectors call it too. Leaves `lock`,
 * `task`, `initialized`, and `i2s_ready` zero for the caller to set. */
void prg32_audio_engine_reset(const prg32_audio_config_t *config,
                              uint8_t master_volume);
void prg32_audio_lock(void);
void prg32_audio_unlock(void);
void prg32_audio_tracker_step(uint32_t elapsed_ms);
/* Tracker NOTE_ON and PLAY_SAMPLE (audio_tracker.c): as prg32_audio_note_on
 * and prg32_audio_play_sample, on the music bus. */
void prg32_audio_note_on_bus(uint8_t channel, uint8_t instrument, uint8_t note,
                             uint8_t volume, uint8_t bus);
int prg32_audio_play_sample_bus(uint16_t sample_id, uint8_t volume,
                                uint16_t pitch, int8_t pan, uint8_t bus);
/* Scheduled calls (audio_schedule.c): run every call due at or before the
 * engine millisecond just reached, in time order and, at the same time, in
 * the order queued. The render step calls it at each millisecond boundary. */
void prg32_audio_schedule_run(void);
/* Forget every scheduled call. Call with the lock held. Inline so that
 * audio_assets.c still builds on its own. */
static inline void prg32_audio_schedule_clear_locked(void) {
    for (uint32_t i = 0; i < PRG32_AUDIO_SCHEDULE_SLOTS; ++i) {
        g_prg32_audio.scheduled[i].used = false;
    }
    g_prg32_audio.scheduled_count = 0;
}
/* The channels the tracker plays on (increment 8). AUD0 tracks were written
 * for at most 8 voices: NOTE_ON takes arg0 modulo this number and the other
 * channel commands ignore a channel at or past it, as they did when no build
 * had more than 8 voices, so a firmware with more voices (the ESP32-P4's 32)
 * plays every track exactly as before and leaves the voices past 8 to the
 * cartridge. */
#if CONFIG_PRG32_AUDIO_MAX_VOICES < 8
#define PRG32_AUDIO_TRACKER_CHANNELS CONFIG_PRG32_AUDIO_MAX_VOICES
#else
#define PRG32_AUDIO_TRACKER_CHANNELS 8
#endif
/* Tracker NOTE_OFF (audio_tracker.c): as prg32_audio_note_off, except that a
 * voice of the SFX bus kept by its reserve is not released. */
void prg32_audio_note_off_bus(uint8_t channel, uint8_t bus);
/* The bus and loss settings of power-on: every bus at 255, every channel on
 * the SFX bus, the loss counters and the voice reserves at 0. Call with the
 * lock held. */
void prg32_audio_reset_buses_locked(void);
void prg32_audio_voices_step(uint32_t elapsed_ms);
/* Logical audio clock (Phase D, docs/software/audio_engine.md): engine time is
 * the number of frames rendered, never a wall clock. Returns the whole
 * milliseconds that `frames` frames add at config.sample_rate and keeps the
 * rest for the next call, so no time is lost: after N frames in any buffer
 * sizes, the engine has advanced exactly floor(N * 1000 / sample_rate) ms. */
uint32_t prg32_audio_clock_advance(size_t frames);
/* One buffer of the audio task on every target: mix `frames` frames
 * (interleaved left/right in stereo mode) into `buffer`, advancing the logical
 * clock over them. While a track plays or a timed note waits, the mix stops at
 * every millisecond boundary to step the tracker and the timed notes there, so
 * events are sample-accurate and the PCM does not depend on the buffer size
 * (docs/software/audio_engine.md#logical-audio-clock). */
void prg32_audio_render(int16_t *buffer, size_t frames);
/* One buffer at the physical output rate (output_rate): `frames` frames,
 * interleaved in stereo. At the engine rate it is prg32_audio_render() itself;
 * otherwise the engine renders blocks of PRG32_AUDIO_ENGINE_BLOCK_FRAMES
 * frames, the same blocks on every board, and output frame k is the linear interpolation
 * of the engine frames around position k x engine_rate / output_rate. */
void prg32_audio_render_output(int16_t *buffer, size_t frames);
/* Wait between prg32_audio_notes notes (audio.c: rendered under the audio frame clock). */
void prg32_audio_wait_ms(uint32_t ms);
void prg32_audio_synth_start(prg32_audio_voice_t *voice,
                             const prg32_instrument_desc_t *instrument,
                             uint8_t note, uint32_t sample_rate);
void prg32_audio_synth_release(prg32_audio_voice_t *voice,
                               uint32_t sample_rate);
int32_t prg32_audio_synth_next(prg32_audio_voice_t *voice,
                               uint32_t sample_rate);

#if CONFIG_PRG32_AUDIO_ES8311
/* ESP32-P4 DEV-KIT onboard codec (audio_es8311.c). audio_i2s.c starts it
 * after the I2S channel, which supplies its master clock, and stops it before
 * the channel. */
#define PRG32_AUDIO_ES8311_MCLK_MULTIPLE 256u
int prg32_audio_es8311_start(uint32_t sample_rate, char *error, size_t error_size);
void prg32_audio_es8311_stop(void);
#endif

int prg32_audio_i2s_start(const prg32_audio_config_t *config);
void prg32_audio_i2s_stop(void);
int prg32_audio_i2s_write(const int16_t *samples,
                          size_t frames,
                          prg32_audio_mode_t mode);
/* Buffers written and underruns since prg32_audio_i2s_start (audio_i2s.c). */
void prg32_audio_i2s_counters(uint32_t *buffers, uint32_t *underruns);

#endif
