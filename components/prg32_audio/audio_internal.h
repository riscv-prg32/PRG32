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
    /* Signed 8-bit data, as in a MOD file (increment 9): byte s is s x 256
     * instead of (s - 128) x 256. Never set by an AUD0 block. */
    bool signed8;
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
    /* Sample position in 32.16 fixed point: index = position_fp >> 16.
     * 64 bits since increment 10, so samples of 65536 frames and more end
     * and loop where they should (finding 10); 32 bits wrapped there. */
    uint64_t position_fp;
    uint32_t step_fp;
    uint8_t volume;
    int8_t pan;
    bool loop;
    uint32_t loop_start;
    uint32_t loop_end;
    int32_t duration_left_ms;
    /* PRG32_AUDIO_BUS_MUSIC or PRG32_AUDIO_BUS_SFX (increment 6). */
    uint8_t bus;
    /* A voice the MOD player started (increment 9) plays this sample of the
     * MOD instead of samples[sample_id]; NULL for every other voice. */
    const prg32_audio_sample_slot_t *mod_sample;
    /* The E0x filter's state for a MOD voice (increment 12): the last output
     * of its one-pole low-pass, or the last sample while the filter is off. */
    int32_t mod_lowpass;
    prg32_audio_synth_voice_t synth_state;
    /* Starts of this voice, 1 to PRG32_AUDIO_VOICE_GENERATION_MASK, then 1
     * again (increment 14): every start advances it, whoever starts the
     * voice, and a handle names one generation. Kept across cartridge loads,
     * so a handle of the previous cartridge stays stale. */
    uint32_t generation;
} prg32_audio_voice_t;

#define PRG32_AUDIO_VOICE_GENERATION_MASK 0x7fffffu

/* The MOD player (audio_mod.c, increment 9): a ProTracker module read in
 * place from the cartridge's memory. Fixed size, no allocation. Since
 * increment 12 a module may have 1 to 32 channels; the player keeps state for
 * as many as the build has voices (at least 4), and refuses a module with
 * more channels than the engine's voice count. */
#if CONFIG_PRG32_AUDIO_MAX_VOICES < 4
#define PRG32_AUDIO_MOD_MAX_CHANNELS 4u
#else
#define PRG32_AUDIO_MOD_MAX_CHANNELS ((uint8_t)CONFIG_PRG32_AUDIO_MAX_VOICES)
#endif
#define PRG32_AUDIO_MOD_SAMPLES 31u
/* The E0x filter coefficient: 1 - exp(-2 pi 3275 / 22050) in Q15, a one-pole
 * stand-in for the Amiga's two-pole LED filter (cut-off about 3.3 kHz). The
 * engine always mixes at 22050 Hz (PRG32_AUDIO_ENGINE_RATE). */
#define PRG32_AUDIO_MOD_FILTER_Q15 19881
/* EFx, ProTracker's invert loop (Phase D increment 19): the bytes EFx has
 * inverted are kept as bits in RAM, one bit per sample byte, because the
 * module itself is never written. This many bitmap bytes are shared by the
 * samples of one module: 512 cover 4096 sample bytes. */
#define PRG32_AUDIO_MOD_FUNK_BITMAP_BYTES 512u
/* A sample's bitmap: not given yet, or refused for want of room. */
#define PRG32_AUDIO_MOD_FUNK_NONE (-1)
#define PRG32_AUDIO_MOD_FUNK_REFUSED (-2)

/* The bytes EFx inverts in one sample: ProTracker's loop, from the header's
 * loop start for its loop length (one word without a loop), cut at the
 * bytes the sample plays. `bitmap` is the offset of its bits in funk_bits. */
typedef struct {
    uint32_t start;
    uint32_t length;         /* 0: EFx changes nothing in this sample */
    int16_t bitmap;          /* >= 0, or PRG32_AUDIO_MOD_FUNK_NONE / _REFUSED */
} prg32_audio_mod_funk_region_t;

typedef struct {
    uint8_t sample;          /* 1..31, 0 = none yet */
    uint8_t volume;          /* 0..64 */
    uint16_t period;         /* 113..856 (Amiga period, finetune applied) */
    uint16_t target;         /* tone portamento target */
    uint8_t porta_speed;     /* 3xx memory */
    uint8_t effect;          /* this row's effect and parameter */
    uint8_t param;
    uint8_t vib_speed, vib_depth, vib_pos;
    uint8_t trem_speed, trem_depth, trem_pos;
    uint8_t offset;          /* 9xx memory, in 256-byte units */
    uint8_t loop_row, loop_count;   /* E6x */
    uint16_t delayed_period; /* EDx: the note waiting for its tick */
    uint8_t delayed_sample;
    int8_t pan;              /* -64..63; 8xx and E8x set it (increment 12) */
    int8_t finetune;         /* -8..7: the sample's, or E5x's (increment 12) */
    uint8_t vib_wave;        /* E4x: waveform 0..3, +4 keeps the position */
    uint8_t trem_wave;       /* E7x: the same for the tremolo */
    bool glissando;          /* E3x: tone portamento in semitones */
    /* EFx (increment 19): the speed x (0 off), the counter that inverts a
     * byte each time it reaches 128, the sample whose loop it walks (1..31,
     * the last sample number on the channel; 0 none) and the last byte it
     * inverted, from the loop start. */
    uint8_t funk_speed;
    uint8_t funk_count;
    uint8_t funk_sample;
    uint32_t funk_pos;
    /* What the channel sends to its voice after this tick's effects. */
    uint16_t out_period;
    uint8_t out_volume;
} prg32_audio_mod_channel_t;

typedef struct {
    bool active;
    bool loop;               /* restart at the end of the song */
    const uint8_t *data;
    uint32_t size;
    uint8_t song_length;     /* 1..128 */
    uint8_t restart;
    uint8_t pattern_count;
    const uint8_t *orders;   /* 128 entries */
    const uint8_t *patterns; /* pattern_count x 64 rows x channels x 4 bytes */
    uint8_t channels;        /* 1..PRG32_AUDIO_MOD_MAX_CHANNELS (increment 12) */
    bool filter;             /* E0x: the Amiga LED filter is on (increment 12) */
    prg32_audio_sample_slot_t samples[PRG32_AUDIO_MOD_SAMPLES];
    uint8_t sample_volume[PRG32_AUDIO_MOD_SAMPLES];
    int8_t finetune[PRG32_AUDIO_MOD_SAMPLES];
    uint8_t speed;           /* ticks per row */
    uint8_t bpm;             /* a tick is 2500 / bpm ms */
    uint32_t tick_units;     /* elapsed ms x bpm not yet a whole tick (< 2500) */
    uint8_t tick;            /* tick within the row */
    uint8_t order;
    uint8_t row;
    uint8_t pattern_delay;   /* EEx rows still to repeat */
    bool repeat_row;         /* the current row is an EEx repeat */
    bool jump;               /* Bxx or Dxx this row */
    uint8_t jump_order;
    uint8_t jump_row;
    prg32_audio_mod_channel_t ch[PRG32_AUDIO_MOD_MAX_CHANNELS];
    /* EFx (increment 19): each sample's region, the bits of the inverted
     * bytes (bit i of a region is its byte start + i), the bitmap bytes
     * handed out, and the samples refused because their region did not fit
     * in what was left. A module start clears them all, so a module always
     * starts from its own bytes; a loop of the song keeps them. */
    prg32_audio_mod_funk_region_t funk[PRG32_AUDIO_MOD_SAMPLES];
    uint8_t funk_bits[PRG32_AUDIO_MOD_FUNK_BITMAP_BYTES];
    uint16_t funk_used;
    uint8_t funk_refused;
} prg32_audio_mod_state_t;

/* One scheduled cartridge call (audio_schedule.c, increment 7). */
typedef enum {
    PRG32_AUDIO_SCHEDULED_NOTE = 1,
    PRG32_AUDIO_SCHEDULED_NOTE_OFF = 2,
    PRG32_AUDIO_SCHEDULED_SAMPLE = 3,
    /* Increment 13: the mix and tempo calls. */
    PRG32_AUDIO_SCHEDULED_CHANNEL_VOLUME = 4,
    PRG32_AUDIO_SCHEDULED_CHANNEL_PAN = 5,
    PRG32_AUDIO_SCHEDULED_BUS_VOLUME = 6,
    PRG32_AUDIO_SCHEDULED_TEMPO = 7,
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
    uint8_t bus;           /* BUS_VOLUME */
    uint16_t bpm;          /* TEMPO */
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
    /* The channel mix: each channel's volume and pan. In the shared mix mode
     * (the default) every voice on a channel uses it, whoever started the
     * voice. In the per-bus mode (increment 13) it is the music bus's mix,
     * and voices of the SFX bus use sfx_channel_volume and sfx_channel_pan
     * instead: see prg32_audio_mix_volume(). */
    uint8_t channel_volume[CONFIG_PRG32_AUDIO_MAX_VOICES];
    int8_t channel_pan[CONFIG_PRG32_AUDIO_MAX_VOICES];
    uint8_t mix_mode;      /* PRG32_AUDIO_MIX_SHARED or PRG32_AUDIO_MIX_PER_BUS */
    uint8_t sfx_channel_volume[CONFIG_PRG32_AUDIO_MAX_VOICES];
    int8_t sfx_channel_pan[CONFIG_PRG32_AUDIO_MAX_VOICES];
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
    prg32_audio_mod_state_t mod;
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

/* The channel volumes and pans a voice of `bus` uses and its starts write
 * (increment 13): the SFX bus's own tables in the per-bus mix mode, the shared
 * channel_volume and channel_pan otherwise. The music bus always uses the
 * shared tables, so the tracker and the MOD player read and write the same
 * mix in both modes, and in the shared mode, the default, every voice uses it
 * exactly as before increment 13. Lock held. */
static inline uint8_t *prg32_audio_mix_volume(uint8_t bus) {
    return (g_prg32_audio.mix_mode == PRG32_AUDIO_MIX_PER_BUS &&
            bus == PRG32_AUDIO_BUS_SFX)
               ? g_prg32_audio.sfx_channel_volume
               : g_prg32_audio.channel_volume;
}
static inline int8_t *prg32_audio_mix_pan(uint8_t bus) {
    return (g_prg32_audio.mix_mode == PRG32_AUDIO_MIX_PER_BUS &&
            bus == PRG32_AUDIO_BUS_SFX)
               ? g_prg32_audio.sfx_channel_pan
               : g_prg32_audio.channel_pan;
}
/* Set the volume or pan of `channel` in the mix of `bus` (increment 13): the
 * tracker's SET_VOLUME and SET_PAN pass the music bus, the cartridge's
 * prg32_audio_set_channel_volume and _pan the channel's bus. The pan also
 * moves the voice playing on the channel when it uses that mix (every voice
 * in the shared mode, as before). */
void prg32_audio_set_channel_volume_bus(uint8_t channel, uint8_t volume, uint8_t bus);
void prg32_audio_set_channel_pan_bus(uint8_t channel, int8_t pan, uint8_t bus);
void prg32_audio_restore_defaults(void);
/* Clear the whole engine state and set the power-on values: the given
 * configuration and master volume, 120 BPM, full channel volume, centred pan.
 * Platform-independent; the host golden vectors call it too. Leaves `lock`,
 * `task`, `initialized`, and `i2s_ready` zero for the caller to set. */
void prg32_audio_engine_reset(const prg32_audio_config_t *config,
                              uint8_t master_volume);
void prg32_audio_lock(void);
void prg32_audio_unlock(void);
/* Audio stress test measurements (audio.c, Phase D increment 17): restart the
 * window whose longest buffer render_window_max_us() reports (0 on QEMU,
 * which times no buffer), and the least stack, in bytes, the audio task has
 * had left since it started. */
void prg32_audio_render_window_restart(void);
uint32_t prg32_audio_render_window_max_us(void);
uint32_t prg32_audio_task_stack_free(void);
/* Nonzero while prg32_audio_selftest_run() holds the engine (audio.c); read
 * with the engine lock held. */
bool prg32_audio_selftest_active(void);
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
/* MOD player (audio_mod.c): advance by the milliseconds just rendered, a
 * tick every 2500 / bpm ms on average. The render step calls it after the
 * tracker. */
void prg32_audio_mod_step(uint32_t elapsed_ms);
/* Stop the MOD, silence the voices it started, and forget it. Call with the
 * lock held. Only a MOD start sets mod_sample (every other start clears the
 * voice), so a voice another start has taken is left alone. Inline so that
 * audio_assets.c and audio_tracker.c still build on their own. */
static inline void prg32_audio_mod_stop_locked(void) {
    for (uint8_t i = 0; i < CONFIG_PRG32_AUDIO_MAX_VOICES; ++i) {
        if (g_prg32_audio.voices[i].mod_sample) {
            g_prg32_audio.voices[i].active = false;
            g_prg32_audio.voices[i].mod_sample = NULL;
        }
    }
    g_prg32_audio.mod.active = false;
    g_prg32_audio.mod.data = NULL;
}
/* EFx (increment 19): 0xff when byte `index` of a MOD sample slot is
 * inverted, else 0. The mixer reads byte ^ mask, which is ProTracker's
 * -1 - byte on a signed byte. Costs one test while no EFx has inverted any
 * byte of the module (funk_used == 0). Lock held, as for every mix. */
static inline uint8_t prg32_audio_mod_funk_mask(const prg32_audio_sample_slot_t *sample,
                                                uint32_t index) {
    const prg32_audio_mod_state_t *mod = &g_prg32_audio.mod;
    if (mod->funk_used == 0u || sample < &mod->samples[0] ||
        sample >= &mod->samples[PRG32_AUDIO_MOD_SAMPLES]) {
        return 0;
    }
    const prg32_audio_mod_funk_region_t *region = &mod->funk[sample - &mod->samples[0]];
    uint32_t i = index - region->start; /* wraps above length below the start */
    if (region->bitmap < 0 || i >= region->length) {
        return 0;
    }
    return (uint8_t)(((mod->funk_bits[(uint32_t)region->bitmap + (i >> 3)] >> (i & 7u)) & 1u)
                         ? 0xffu
                         : 0u);
}
/* Start voice `channel` (below the voice count) on a MOD sample, on the music
 * bus, under the reserve rules of increment 8. Lock held. Returns the channel,
 * -1 when the channel is past the voices, -2 when a reserve refuses it. */
int prg32_audio_mod_voice_start_locked(uint8_t channel,
                                       const prg32_audio_sample_slot_t *sample,
                                       uint32_t offset, uint32_t step_fp,
                                       uint8_t volume, int8_t pan);
/* The bus and loss settings of power-on: every bus at 255, every channel on
 * the SFX bus, the loss counters and the voice reserves at 0, and the shared
 * channel mix (increment 13). Call with the lock held. */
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

#if CONFIG_PRG32_AUDIO_UDA1334
/* External UDA1334A stereo DAC (audio_uda1334.c). Its PLL regenerates the
 * system clock from WS for 16 to 50 kHz (UDA1334ATS data sheet, table 1).
 * audio_i2s.c checks the rate before the I2S channel, starts the DAC (unmutes
 * it) after the channel, and stops it (mutes it) before the channel. */
#define PRG32_AUDIO_UDA1334_MIN_RATE 16000u
#define PRG32_AUDIO_UDA1334_MAX_RATE 50000u
int prg32_audio_uda1334_check_rate(uint32_t sample_rate, char *error, size_t error_size);
int prg32_audio_uda1334_start(uint32_t sample_rate, char *error, size_t error_size);
void prg32_audio_uda1334_stop(void);
#endif

int prg32_audio_i2s_start(const prg32_audio_config_t *config);
void prg32_audio_i2s_stop(void);
int prg32_audio_i2s_write(const int16_t *samples,
                          size_t frames,
                          prg32_audio_mode_t mode);
/* Buffers written and underruns since prg32_audio_i2s_start (audio_i2s.c). */
void prg32_audio_i2s_counters(uint32_t *buffers, uint32_t *underruns);
/* The longest time between two buffers written, the writes that found the
 * queued sound already run out, and how long it had run out in all, in
 * microseconds, since prg32_audio_i2s_start (audio_i2s.c, Phase F
 * increments 4 and 5). */
void prg32_audio_i2s_gaps(uint32_t *gap_max_us, uint32_t *starved, uint32_t *starved_us);
/* I2S DMA buffers of PRG32_AUDIO_MIX_FRAMES output frames for an output rate:
 * the queue that absorbs a late buffer (audio_i2s.c). */
uint32_t prg32_audio_i2s_dma_buffers(uint32_t sample_rate);

#endif
