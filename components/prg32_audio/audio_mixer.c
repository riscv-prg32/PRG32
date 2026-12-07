#include "audio_internal.h"
#include <string.h>

/* The anti-aliasing filter for an output rate: none at or above the engine
 * rate; otherwise the filter of the largest band not above the rate (the
 * lowest band's below it), cut off at half the band's rate. */
static const int16_t *output_fir_for(uint32_t output_rate) {
  if (output_rate >= PRG32_AUDIO_ENGINE_RATE) {
    return NULL;
  }
  uint32_t chosen = 0;
  for (uint32_t i = 0; i < PRG32_AUDIO_OUTPUT_FIR_BANDS; ++i) {
    if (prg32_audio_output_fir_band[i] <= output_rate) {
      chosen = i;
    }
  }
  return prg32_audio_output_fir[chosen];
}

void prg32_audio_engine_reset(const prg32_audio_config_t *config,
                              uint8_t master_volume) {
  memset(&g_prg32_audio, 0, sizeof(g_prg32_audio));
  g_prg32_audio.config = *config;
  /* The configured rate is the physical output; the engine always runs at the
   * one logical rate. */
  g_prg32_audio.output_rate =
      config->sample_rate ? config->sample_rate : PRG32_AUDIO_ENGINE_RATE;
  g_prg32_audio.config.sample_rate = PRG32_AUDIO_ENGINE_RATE;
  g_prg32_audio.resampler.fir = output_fir_for(g_prg32_audio.output_rate);
  g_prg32_audio.master_volume = master_volume;
  g_prg32_audio.max_voices = config->max_voices;
  g_prg32_audio.tracker.tempo_bpm = 120;
  for (uint8_t i = 0; i < CONFIG_PRG32_AUDIO_MAX_VOICES; ++i) {
    g_prg32_audio.channel_volume[i] = 255;
    g_prg32_audio.channel_pan[i] = PRG32_AUDIO_PAN_CENTER;
  }
  prg32_audio_reset_buses_locked();
}

/* ---- Buses and lost voices (Phase D increment 6) ------------------------- */

void prg32_audio_set_bus_volume(uint8_t bus, uint8_t volume) {
  if (bus >= PRG32_AUDIO_BUS_COUNT) {
    return;
  }
  prg32_audio_lock();
  g_prg32_audio.bus_volume[bus] = volume;
  prg32_audio_unlock();
}

/* The bus of the notes a cartridge starts on `channel` from now on; a voice
 * already playing keeps its bus. */
void prg32_audio_set_channel_bus(uint8_t channel, uint8_t bus) {
  if (channel >= CONFIG_PRG32_AUDIO_MAX_VOICES || bus >= PRG32_AUDIO_BUS_COUNT) {
    return;
  }
  prg32_audio_lock();
  g_prg32_audio.channel_bus[channel] = bus;
  prg32_audio_unlock();
}

uint32_t prg32_audio_loss_count(uint8_t kind) {
  if (kind >= PRG32_AUDIO_LOSS_KINDS) {
    return 0;
  }
  prg32_audio_lock();
  uint32_t count = g_prg32_audio.loss[kind];
  prg32_audio_unlock();
  return count;
}

uint8_t prg32_audio_free_voices(void) {
  uint8_t free_voices = 0;
  prg32_audio_lock();
  for (uint8_t i = 0; i < g_prg32_audio.max_voices; ++i) {
    if (!g_prg32_audio.voices[i].active) {
      free_voices++;
    }
  }
  prg32_audio_unlock();
  return free_voices;
}

/* ---- Voices and reserves (Phase D increment 8) --------------------------- */

uint8_t prg32_audio_voice_count(void) {
  prg32_audio_lock();
  uint8_t count = g_prg32_audio.max_voices;
  prg32_audio_unlock();
  return count;
}

/* Voices playing on `bus` (voices in their release count). Lock held. */
static uint8_t bus_voices_locked(uint8_t bus) {
  uint8_t count = 0;
  for (uint8_t i = 0; i < g_prg32_audio.max_voices; ++i) {
    if (g_prg32_audio.voices[i].active && g_prg32_audio.voices[i].bus == bus) {
      count++;
    }
  }
  return count;
}

uint8_t prg32_audio_bus_voices(uint8_t bus) {
  if (bus >= PRG32_AUDIO_BUS_COUNT) {
    return 0;
  }
  prg32_audio_lock();
  uint8_t count = bus_voices_locked(bus);
  prg32_audio_unlock();
  return count;
}

/* The reserves never add up to more than the voices, so the free voices can
 * always cover what both buses are owed. A new reserve cuts nothing: a bus
 * below it takes the voices it is owed as they come free or, when none is
 * free, from the other bus's voices above that bus's reserve. */
int prg32_audio_reserve_voices(uint8_t bus, uint8_t count) {
  if (bus >= PRG32_AUDIO_BUS_COUNT) {
    return -1;
  }
  int result = -1;
  prg32_audio_lock();
  uint8_t other = g_prg32_audio.reserve[1u - bus];
  if ((uint32_t)count + other <= g_prg32_audio.max_voices) {
    g_prg32_audio.reserve[bus] = count;
    result = 0;
  }
  prg32_audio_unlock();
  return result;
}

/* Free voices a bus is still owed: its reserve minus its playing voices, or
 * 0. Lock held. */
static uint8_t owed_locked(uint8_t bus) {
  uint8_t playing = bus_voices_locked(bus);
  uint8_t reserve = g_prg32_audio.reserve[bus];
  return reserve > playing ? (uint8_t)(reserve - playing) : 0u;
}

/* True when a start on `bus` may cut voice `index`: it plays on the same bus,
 * or on the other bus while that bus has more voices than its reserve. With
 * both reserves 0 every playing voice may be cut, as before increment 8. */
static bool may_cut_locked(uint8_t index, uint8_t bus) {
  const prg32_audio_voice_t *voice = &g_prg32_audio.voices[index];
  return voice->bus == bus ||
         bus_voices_locked(voice->bus) > g_prg32_audio.reserve[voice->bus];
}

static uint8_t free_voices_locked(void) {
  uint8_t count = 0;
  for (uint8_t i = 0; i < g_prg32_audio.max_voices; ++i) {
    if (!g_prg32_audio.voices[i].active) {
      count++;
    }
  }
  return count;
}

/* A bus volume 0..255 as a gain 0..256: v + (v >> 7). 255 gives 256, and
 * (pcm x 256) >> 8 is pcm exactly, so at the default volume the bus changes no
 * sample (the legacy golden vectors are unchanged); 0 is silence. */
static int32_t bus_gain(uint8_t bus) {
  uint32_t volume = g_prg32_audio.bus_volume[bus < PRG32_AUDIO_BUS_COUNT ? bus : 0];
  return (int32_t)(volume + (volume >> 7));
}

/* Moved unchanged from audio.c (Phase A engine/platform split). */
void prg32_audio_set_master_volume(uint8_t volume) {
  prg32_audio_lock();
  g_prg32_audio.master_volume = volume;
  prg32_audio_unlock();
}

/* A cartridge sets the mix of the channel's bus (increment 13); in the
 * shared mix mode both buses use one mix, as before. */
void prg32_audio_set_channel_volume(uint8_t channel, uint8_t volume) {
  if (channel >= CONFIG_PRG32_AUDIO_MAX_VOICES) {
    return;
  }
  prg32_audio_set_channel_volume_bus(channel, volume,
                                     g_prg32_audio.channel_bus[channel]);
}

void prg32_audio_set_channel_pan(uint8_t channel, int8_t pan) {
  if (channel >= CONFIG_PRG32_AUDIO_MAX_VOICES) {
    return;
  }
  prg32_audio_set_channel_pan_bus(channel, pan, g_prg32_audio.channel_bus[channel]);
}

void prg32_audio_set_channel_volume_bus(uint8_t channel, uint8_t volume, uint8_t bus) {
  if (channel >= CONFIG_PRG32_AUDIO_MAX_VOICES) {
    return;
  }
  prg32_audio_lock();
  prg32_audio_mix_volume(bus)[channel] = volume;
  prg32_audio_unlock();
}

/* The pan also moves the voice on the channel, as it always did, but in the
 * per-bus mode only a voice of that bus: a track's SET_PAN no longer moves a
 * sound effect, nor a cartridge's pan the music. */
void prg32_audio_set_channel_pan_bus(uint8_t channel, int8_t pan, uint8_t bus) {
  if (channel >= CONFIG_PRG32_AUDIO_MAX_VOICES) {
    return;
  }
  if (pan < PRG32_AUDIO_PAN_LEFT) {
    pan = PRG32_AUDIO_PAN_LEFT;
  }
  if (pan > PRG32_AUDIO_PAN_RIGHT) {
    pan = PRG32_AUDIO_PAN_RIGHT;
  }
  prg32_audio_lock();
  prg32_audio_mix_pan(bus)[channel] = pan;
  if (channel < g_prg32_audio.max_voices &&
      (g_prg32_audio.mix_mode == PRG32_AUDIO_MIX_SHARED ||
       g_prg32_audio.voices[channel].bus == bus)) {
    g_prg32_audio.voices[channel].pan = pan;
  }
  prg32_audio_unlock();
}

/* Shared or per-bus channel mix (increment 13). Entering the per-bus mode
 * copies the shared mix to the SFX bus's mix, so every voice keeps its level
 * and pan at the switch; leaving it makes the music bus's mix the shared one
 * again, and SFX voices take its volume from then on. */
int prg32_audio_set_mix_mode(uint8_t mode) {
  if (mode != PRG32_AUDIO_MIX_SHARED && mode != PRG32_AUDIO_MIX_PER_BUS) {
    return -1;
  }
  prg32_audio_lock();
  if (mode == PRG32_AUDIO_MIX_PER_BUS &&
      g_prg32_audio.mix_mode != PRG32_AUDIO_MIX_PER_BUS) {
    memcpy(g_prg32_audio.sfx_channel_volume, g_prg32_audio.channel_volume,
           sizeof(g_prg32_audio.sfx_channel_volume));
    memcpy(g_prg32_audio.sfx_channel_pan, g_prg32_audio.channel_pan,
           sizeof(g_prg32_audio.sfx_channel_pan));
  }
  g_prg32_audio.mix_mode = mode;
  prg32_audio_unlock();
  return 0;
}

static int16_t clamp16(int32_t value) {
  if (value > 32767) {
    return 32767;
  }
  if (value < -32768) {
    return -32768;
  }
  return (int16_t)value;
}

static uint16_t note_pitch(uint8_t note, uint16_t base_note) {
  static const uint16_t ratio_q10[12] = {
      1024, 1085, 1149, 1218, 1290, 1367, 1448, 1534, 1625, 1722, 1825, 1933,
  };
  int delta = (int)note - (int)base_note;
  int octave = delta / 12;
  int semitone = delta % 12;
  if (semitone < 0) {
    semitone += 12;
    octave -= 1;
  }
  uint32_t pitch = ratio_q10[semitone];
  while (octave > 0) {
    pitch <<= 1;
    octave--;
  }
  while (octave < 0 && pitch > 1) {
    pitch >>= 1;
    octave++;
  }
  if (pitch > 65535) {
    pitch = 65535;
  }
  return (uint16_t)pitch;
}

static uint32_t pitch_to_step(uint16_t pitch) {
  if (pitch == 0) {
    pitch = PRG32_AUDIO_PITCH_BASE;
  }
  return ((uint32_t)pitch << PRG32_AUDIO_FP_SHIFT) / PRG32_AUDIO_PITCH_BASE;
}

/* Result of start_voice when the start would break the other bus's reserve. */
#define START_REFUSED_RESERVED (-2)

/* A voice for a start on `bus` with no channel given: the first inactive
 * voice, unless the free voices are all owed to the other bus; otherwise the
 * lowest-numbered voice it may cut, and `*stolen` is set so that the loss is
 * counted. A bus below its own reserve cuts only the other bus's voices, so
 * it gains a voice instead of replacing one of its own; one such voice always
 * exists, because the reserves add up to no more than the voices. With both
 * reserves 0 this is the legacy rule: the first inactive voice, or voice 0
 * when every voice is busy (finding 1 of the engine reference). Returns -1
 * with no voice at all, START_REFUSED_RESERVED when every voice is kept by
 * the other bus's reserve. */
static int alloc_voice(uint8_t bus, bool *stolen) {
  if (g_prg32_audio.max_voices == 0) {
    return -1;
  }
  if (free_voices_locked() > owed_locked(1u - bus)) {
    for (uint8_t i = 0; i < g_prg32_audio.max_voices; ++i) {
      if (!g_prg32_audio.voices[i].active) {
        return i;
      }
    }
  }
  bool below_reserve = bus_voices_locked(bus) < g_prg32_audio.reserve[bus];
  for (uint8_t i = 0; i < g_prg32_audio.max_voices; ++i) {
    const prg32_audio_voice_t *voice = &g_prg32_audio.voices[i];
    if (voice->active && may_cut_locked(i, bus) &&
        !(below_reserve && voice->bus == bus)) {
      *stolen = true;
      return i;
    }
  }
  return START_REFUSED_RESERVED;
}

/* Whether a start on `bus` may use channel `chosen` (below the voice count):
 * an inactive voice while the free voices are more than the other bus is
 * owed, the bus's own voice, or the other bus's voice while that bus has more
 * voices than its reserve. Always true with both reserves 0. */
static bool channel_allowed(uint8_t chosen, uint8_t bus) {
  const prg32_audio_voice_t *voice = &g_prg32_audio.voices[chosen];
  if (!voice->active) {
    return free_voices_locked() > owed_locked(1u - bus);
  }
  return may_cut_locked(chosen, bus);
}

/* Clear `voice` for a new start and advance its generation (increment 14),
 * skipping 0, so that a handle of an earlier start no longer matches. Every
 * start goes through here: a cartridge's, the tracker's, the MOD player's. */
static void voice_clear_for_start(prg32_audio_voice_t *voice) {
  uint32_t generation =
      (voice->generation + 1u) & PRG32_AUDIO_VOICE_GENERATION_MASK;
  memset(voice, 0, sizeof(*voice));
  voice->generation = generation ? generation : 1u;
}

/* Start a voice on `channel`, or on a free one when `channel` is -1. Call
 * with the lock held. Every start that does not happen counts as dropped, and
 * a start that cuts a sounding voice as stolen (no free voice) or overridden
 * (that voice belongs to the other bus); restarting a voice of the same bus
 * on its channel is how a melody plays, not a loss. A start that would take a
 * voice the other bus has reserved does not happen and counts as reserved
 * (increment 8); it returns START_REFUSED_RESERVED. */
static int start_voice(int channel, uint16_t sample_id, uint8_t volume,
                       uint16_t pitch, int8_t pan,
                       const prg32_instrument_desc_t *instrument,
                       uint8_t note, uint8_t bus) {
  bool synth = instrument && PRG32_AUDIO_IS_SYNTH_ID(sample_id);
  if (!g_prg32_audio.initialized) {
    return -1;
  }
  if (!synth && (sample_id >= PRG32_AUDIO_MAX_SAMPLES ||
                 !g_prg32_audio.samples[sample_id].present)) {
    g_prg32_audio.loss[PRG32_AUDIO_LOSS_DROPPED]++;
    return -1;
  }
  if (pan < PRG32_AUDIO_PAN_LEFT) {
    pan = PRG32_AUDIO_PAN_LEFT;
  }
  if (pan > PRG32_AUDIO_PAN_RIGHT) {
    pan = PRG32_AUDIO_PAN_RIGHT;
  }

  bool stolen = false;
  int chosen = channel >= 0 ? channel : alloc_voice(bus, &stolen);
  if (chosen == START_REFUSED_RESERVED) {
    g_prg32_audio.loss[PRG32_AUDIO_LOSS_RESERVED]++;
    return START_REFUSED_RESERVED;
  }
  if (chosen < 0 || chosen >= g_prg32_audio.max_voices) {
    g_prg32_audio.loss[PRG32_AUDIO_LOSS_DROPPED]++;
    return -1;
  }
  if (channel >= 0 && !channel_allowed((uint8_t)chosen, bus)) {
    g_prg32_audio.loss[PRG32_AUDIO_LOSS_RESERVED]++;
    return START_REFUSED_RESERVED;
  }

  prg32_audio_voice_t *voice = &g_prg32_audio.voices[chosen];
  if (stolen) {
    g_prg32_audio.loss[PRG32_AUDIO_LOSS_STOLEN]++;
  } else if (voice->active && voice->bus != bus) {
    g_prg32_audio.loss[PRG32_AUDIO_LOSS_OVERRIDDEN]++;
  }
  voice_clear_for_start(voice);
  voice->active = true;
  voice->bus = bus;
  voice->sample_id = sample_id;
  voice->volume = volume;
  voice->pan = pan;
  voice->synth = synth;
  voice->duration_left_ms = -1;
  if (synth) {
    prg32_audio_synth_start(voice, instrument, note,
                            g_prg32_audio.config.sample_rate);
  } else {
    prg32_audio_sample_slot_t *sample = &g_prg32_audio.samples[sample_id];
    voice->step_fp = pitch_to_step(pitch);
    voice->loop = (sample->desc.flags & PRG32_AUDIO_SAMPLE_LOOP) != 0u;
    voice->loop_start = sample->desc.loop_start;
    voice->loop_end = sample->desc.loop_end;
  }
  /* A start records its volume and pan as its channel's mix (findings 4 and
   * 9): the shared mix, or its own bus's in the per-bus mode (increment 13). */
  prg32_audio_mix_volume(bus)[chosen] = volume;
  prg32_audio_mix_pan(bus)[chosen] = pan;
  return chosen;
}

uint8_t prg32_audio_pan_left_gain(int8_t pan) {
  if (pan < PRG32_AUDIO_PAN_LEFT) {
    pan = PRG32_AUDIO_PAN_LEFT;
  }
  if (pan > PRG32_AUDIO_PAN_RIGHT) {
    pan = PRG32_AUDIO_PAN_RIGHT;
  }
  if (pan <= 0) {
    return 255;
  }
  return (uint8_t)(255 - ((int)pan * 255 / PRG32_AUDIO_PAN_RIGHT));
}

uint8_t prg32_audio_pan_right_gain(int8_t pan) {
  if (pan < PRG32_AUDIO_PAN_LEFT) {
    pan = PRG32_AUDIO_PAN_LEFT;
  }
  if (pan > PRG32_AUDIO_PAN_RIGHT) {
    pan = PRG32_AUDIO_PAN_RIGHT;
  }
  if (pan >= 0) {
    return 255;
  }
  return (uint8_t)(255 - ((int)(-pan) * 255 / (-PRG32_AUDIO_PAN_LEFT)));
}

int prg32_audio_play_sample(uint16_t sample_id, uint8_t volume,
                            uint16_t pitch) {
  return prg32_audio_play_sample_pan(sample_id, volume, pitch,
                                     PRG32_AUDIO_PAN_CENTER);
}

int prg32_audio_play_sample_pan(uint16_t sample_id, uint8_t volume,
                                uint16_t pitch, int8_t pan) {
  return prg32_audio_play_sample_bus(sample_id, volume, pitch, pan,
                                     PRG32_AUDIO_BUS_SFX);
}

int prg32_audio_play_sample_bus(uint16_t sample_id, uint8_t volume,
                                uint16_t pitch, int8_t pan, uint8_t bus) {
  prg32_audio_lock();
  int channel = start_voice(-1, sample_id, volume, pitch, pan, NULL, 60, bus);
  prg32_audio_unlock();
  return channel < 0 ? -1 : channel;
}

void prg32_audio_stop_channel(int channel) {
  if (channel < 0 || channel >= CONFIG_PRG32_AUDIO_MAX_VOICES) {
    return;
  }
  prg32_audio_lock();
  g_prg32_audio.voices[channel].active = false;
  prg32_audio_unlock();
}

/* Also forgets the scheduled calls (increment 7): after stop_all nothing
 * sounds, not even a note queued for later. */
void prg32_audio_stop_all(void) {
  prg32_audio_lock();
  for (uint8_t i = 0; i < CONFIG_PRG32_AUDIO_MAX_VOICES; ++i) {
    g_prg32_audio.voices[i].active = false;
  }
  prg32_audio_schedule_clear_locked();
  prg32_audio_mod_stop_locked();
  prg32_audio_unlock();
}

/* A MOD channel's start (audio_mod.c, increment 9): voice `channel` plays
 * `sample` from byte `offset` at `step_fp`, on the music bus. As a cartridge
 * note on a given channel: the reserve rules apply, a cut SFX voice counts as
 * overridden, and restarting the MOD's own voice is not a loss. */
int prg32_audio_mod_voice_start_locked(uint8_t channel,
                                       const prg32_audio_sample_slot_t *sample,
                                       uint32_t offset, uint32_t step_fp,
                                       uint8_t volume, int8_t pan) {
  const uint8_t bus = PRG32_AUDIO_BUS_MUSIC;
  if (channel >= g_prg32_audio.max_voices) {
    g_prg32_audio.loss[PRG32_AUDIO_LOSS_DROPPED]++;
    return -1;
  }
  if (!channel_allowed(channel, bus)) {
    g_prg32_audio.loss[PRG32_AUDIO_LOSS_RESERVED]++;
    return START_REFUSED_RESERVED;
  }
  prg32_audio_voice_t *voice = &g_prg32_audio.voices[channel];
  if (voice->active && voice->bus != bus) {
    g_prg32_audio.loss[PRG32_AUDIO_LOSS_OVERRIDDEN]++;
  }
  voice_clear_for_start(voice);
  /* A 9xx offset at or past the end plays nothing, as on the Amiga's
   * ProTracker when the offset passes a one-shot sample. */
  if (offset >= sample->desc.length) {
    return channel;
  }
  voice->active = true;
  voice->bus = bus;
  voice->mod_sample = sample;
  voice->volume = volume;
  voice->pan = pan;
  voice->duration_left_ms = -1;
  voice->position_fp = (uint64_t)offset << PRG32_AUDIO_FP_SHIFT;
  voice->step_fp = step_fp;
  voice->loop = (sample->desc.flags & PRG32_AUDIO_SAMPLE_LOOP) != 0u;
  voice->loop_start = sample->desc.loop_start;
  voice->loop_end = sample->desc.loop_end;
  g_prg32_audio.channel_volume[channel] = 255;
  g_prg32_audio.channel_pan[channel] = pan;
  return channel;
}

/* A note a cartridge starts plays on its channel's bus. */
static uint8_t cartridge_bus(uint8_t channel) {
  return channel < CONFIG_PRG32_AUDIO_MAX_VOICES ? g_prg32_audio.channel_bus[channel]
                                                 : PRG32_AUDIO_BUS_SFX;
}

/* The pan of the channel's mix for a note on `bus`: the shared mix, or that
 * bus's own in the per-bus mode (increment 13). */
static int8_t channel_pan_for(uint8_t channel, uint8_t bus) {
  return channel < CONFIG_PRG32_AUDIO_MAX_VOICES ? prg32_audio_mix_pan(bus)[channel]
                                                 : PRG32_AUDIO_PAN_CENTER;
}

void prg32_audio_note_on(uint8_t channel, uint8_t instrument, uint8_t note,
                         uint8_t volume) {
  prg32_audio_note_on_pan(channel, instrument, note, volume,
                          channel_pan_for(channel, cartridge_bus(channel)));
}

static int note_on_pan_bus(uint8_t channel, uint8_t instrument, uint8_t note,
                           uint8_t volume, int8_t pan, uint8_t bus);

void prg32_audio_note_on_pan(uint8_t channel, uint8_t instrument, uint8_t note,
                             uint8_t volume, int8_t pan) {
  (void)note_on_pan_bus(channel, instrument, note, volume, pan,
                        cartridge_bus(channel));
}

void prg32_audio_note_on_bus(uint8_t channel, uint8_t instrument, uint8_t note,
                             uint8_t volume, uint8_t bus) {
  (void)note_on_pan_bus(channel, instrument, note, volume,
                        channel_pan_for(channel, bus), bus);
}

/* Start a note with the lock held. Returns the channel, -1 when the note did
 * not start, or START_REFUSED_RESERVED. */
static int note_start_locked(uint8_t channel, uint8_t instrument, uint8_t note,
                             uint8_t volume, int8_t pan, uint8_t bus) {
  if (instrument >= PRG32_AUDIO_MAX_INSTRUMENTS ||
      !g_prg32_audio.instruments[instrument].present) {
    if (g_prg32_audio.initialized) {
      g_prg32_audio.loss[PRG32_AUDIO_LOSS_DROPPED]++;
    }
    return -1;
  }
  prg32_audio_instrument_slot_t *inst = &g_prg32_audio.instruments[instrument];
  uint8_t final_volume = volume ? volume : inst->desc.default_volume;
  int8_t final_pan = pan;
  if (pan == PRG32_AUDIO_PAN_CENTER) {
    final_pan = inst->desc.default_pan;
  }
  uint16_t sample_id = inst->desc.sample_id;
  uint16_t base_note = 60;
  if (sample_id < PRG32_AUDIO_MAX_SAMPLES &&
      g_prg32_audio.samples[sample_id].present) {
    base_note = g_prg32_audio.samples[sample_id].desc.base_note;
  }
  return start_voice(channel, sample_id, final_volume,
                     note_pitch(note, base_note), final_pan, &inst->desc, note,
                     bus);
}

/* Returns the channel, -1 when the note did not start, or
 * START_REFUSED_RESERVED. */
static int note_on_pan_bus(uint8_t channel, uint8_t instrument, uint8_t note,
                           uint8_t volume, int8_t pan, uint8_t bus) {
  prg32_audio_lock();
  int started = note_start_locked(channel, instrument, note, volume, pan, bus);
  prg32_audio_unlock();
  return started;
}

/* Release (synth) or stop (PCM) the voice on `channel`. Lock held. */
static void note_off_locked(uint8_t channel) {
  prg32_audio_voice_t *voice = &g_prg32_audio.voices[channel];
  if (voice->synth) {
    prg32_audio_synth_release(voice, g_prg32_audio.config.sample_rate);
  } else {
    voice->active = false;
  }
}

/* A tracker NOTE_OFF on a channel where the cartridge's SFX voice now plays
 * releases it only while that may be cut (may_cut_locked): a reserved SFX voice
 * is not stopped by the music. With both reserves 0 it is the legacy note-off. */
void prg32_audio_note_off_bus(uint8_t channel, uint8_t bus) {
  if (channel >= CONFIG_PRG32_AUDIO_MAX_VOICES) return;
  prg32_audio_lock();
  if (channel >= g_prg32_audio.max_voices ||
      !g_prg32_audio.voices[channel].active ||
      may_cut_locked(channel, bus)) {
    note_off_locked(channel);
  } else {
    g_prg32_audio.loss[PRG32_AUDIO_LOSS_RESERVED]++;
  }
  prg32_audio_unlock();
}

void prg32_audio_note_off(uint8_t channel) {
  if (channel >= CONFIG_PRG32_AUDIO_MAX_VOICES) return;
  prg32_audio_lock();
  prg32_audio_voice_t *voice = &g_prg32_audio.voices[channel];
  if (voice->synth) {
    prg32_audio_synth_release(voice, g_prg32_audio.config.sample_rate);
  } else {
    voice->active = false;
  }
  prg32_audio_unlock();
}

void prg32_audio_note(uint8_t channel, uint8_t instrument, uint8_t note,
                      uint8_t volume, uint32_t duration_ms) {
  uint8_t bus = cartridge_bus(channel);
  int8_t pan = channel_pan_for(channel, bus);
  /* A note refused for the other bus's reserve leaves that bus's voice on
   * the channel alone: no timer is put on it. */
  if (note_on_pan_bus(channel, instrument, note, volume, pan, bus) ==
      START_REFUSED_RESERVED) {
    return;
  }
  prg32_audio_lock();
  if (channel < g_prg32_audio.max_voices) {
    g_prg32_audio.voices[channel].duration_left_ms = (int32_t)duration_ms;
  }
  prg32_audio_unlock();
}

void prg32_audio_notes(uint8_t channel, uint8_t instrument, uint8_t volume,
                       const prg32_midi_note_t *notes, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    if (notes[i].note > 0) {
      prg32_audio_note(channel, instrument, notes[i].note, volume,
                       notes[i].duration_ms);
    } else {
      prg32_audio_note_off(channel);
    }
    prg32_audio_wait_ms(notes[i].duration_ms);
  }
}

/* ---- Voice handles (Phase D increment 14) -------------------------------- */

/* The handle of the start voice `index` plays now. Lock held. */
static int handle_of(uint8_t index) {
  return (int)((g_prg32_audio.voices[index].generation << 8) | index);
}

/* The voice a handle names while it still plays that start, else NULL. A
 * voice ends by clearing `active` and keeps its generation, so a handle of
 * an ended voice stays stale until the voice starts again, and then names
 * nothing: the new start has another generation. Lock held. */
static prg32_audio_voice_t *voice_of_handle(int handle) {
  if (handle <= 0) {
    return NULL;
  }
  uint32_t index = (uint32_t)handle & 0xffu;
  uint32_t generation = (uint32_t)handle >> 8;
  if (index >= g_prg32_audio.max_voices) {
    return NULL;
  }
  prg32_audio_voice_t *voice = &g_prg32_audio.voices[index];
  if (!voice->active || voice->generation != generation) {
    return NULL;
  }
  return voice;
}

/* As voice_of_handle, counting a stale handle. Lock held. */
static prg32_audio_voice_t *voice_for_call(int handle) {
  prg32_audio_voice_t *voice = voice_of_handle(handle);
  if (!voice && g_prg32_audio.initialized) {
    g_prg32_audio.loss[PRG32_AUDIO_LOSS_STALE]++;
  }
  return voice;
}

static int handle_result(int started) {
  if (started >= 0) {
    return handle_of((uint8_t)started);
  }
  return started == START_REFUSED_RESERVED ? PRG32_AUDIO_VOICE_ERR_RESERVED
                                           : PRG32_AUDIO_VOICE_ERR_STALE;
}

/* The start and its handle are read under one lock: between two locks the
 * tracker could restart the voice, and the handle would name its note. */
int prg32_audio_play_sample_handle(uint16_t sample_id, uint8_t volume,
                                   uint16_t pitch, int8_t pan) {
  prg32_audio_lock();
  int result = handle_result(start_voice(-1, sample_id, volume, pitch, pan,
                                         NULL, 60, PRG32_AUDIO_BUS_SFX));
  prg32_audio_unlock();
  return result;
}

int prg32_audio_note_handle(uint8_t channel, uint8_t instrument, uint8_t note,
                            uint8_t volume, uint32_t duration_ms) {
  prg32_audio_lock();
  uint8_t bus = cartridge_bus(channel);
  int started = note_start_locked(channel, instrument, note, volume,
                                  channel_pan_for(channel, bus), bus);
  if (started >= 0 && duration_ms != 0) {
    g_prg32_audio.voices[started].duration_left_ms =
        duration_ms > (uint32_t)INT32_MAX ? INT32_MAX : (int32_t)duration_ms;
  }
  int result = handle_result(started);
  prg32_audio_unlock();
  return result;
}

int prg32_audio_voice_playing(int handle) {
  prg32_audio_lock();
  int playing = voice_of_handle(handle) != NULL;
  prg32_audio_unlock();
  return playing;
}

int prg32_audio_voice_stop(int handle) {
  prg32_audio_lock();
  prg32_audio_voice_t *voice = voice_for_call(handle);
  if (voice) {
    voice->active = false;
  }
  prg32_audio_unlock();
  return voice ? 0 : PRG32_AUDIO_VOICE_ERR_STALE;
}

int prg32_audio_voice_release(int handle) {
  prg32_audio_lock();
  prg32_audio_voice_t *voice = voice_for_call(handle);
  if (voice) {
    if (voice->synth) {
      prg32_audio_synth_release(voice, g_prg32_audio.config.sample_rate);
    } else {
      voice->active = false;
    }
  }
  prg32_audio_unlock();
  return voice ? 0 : PRG32_AUDIO_VOICE_ERR_STALE;
}

int prg32_audio_voice_set_volume(int handle, uint8_t volume) {
  prg32_audio_lock();
  prg32_audio_voice_t *voice = voice_for_call(handle);
  if (voice) {
    voice->volume = volume;
  }
  prg32_audio_unlock();
  return voice ? 0 : PRG32_AUDIO_VOICE_ERR_STALE;
}

int prg32_audio_voice_set_pan(int handle, int8_t pan) {
  if (pan < PRG32_AUDIO_PAN_LEFT) {
    pan = PRG32_AUDIO_PAN_LEFT;
  }
  if (pan > PRG32_AUDIO_PAN_RIGHT) {
    pan = PRG32_AUDIO_PAN_RIGHT;
  }
  prg32_audio_lock();
  prg32_audio_voice_t *voice = voice_for_call(handle);
  if (voice) {
    voice->pan = pan;
  }
  prg32_audio_unlock();
  return voice ? 0 : PRG32_AUDIO_VOICE_ERR_STALE;
}

/* A sample voice's step, as play_sample computes it. A synth voice's pitch
 * comes from its note through the oscillator, and a MOD voice's from the
 * module at every tick: both refuse it. */
int prg32_audio_voice_set_pitch(int handle, uint16_t pitch) {
  int result = 0;
  prg32_audio_lock();
  prg32_audio_voice_t *voice = voice_for_call(handle);
  if (!voice) {
    result = PRG32_AUDIO_VOICE_ERR_STALE;
  } else if (voice->synth || voice->mod_sample) {
    result = PRG32_AUDIO_VOICE_ERR_KIND;
  } else {
    voice->step_fp = pitch_to_step(pitch);
  }
  prg32_audio_unlock();
  return result;
}

void prg32_audio_voices_step(uint32_t elapsed_ms) {
  prg32_audio_lock();
  for (uint8_t ch = 0; ch < g_prg32_audio.max_voices; ++ch) {
    prg32_audio_voice_t *voice = &g_prg32_audio.voices[ch];
    if (voice->active && voice->duration_left_ms > 0) {
      voice->duration_left_ms -= (int32_t)elapsed_ms;
      if (voice->duration_left_ms <= 0) {
        voice->duration_left_ms = -1;
        if (voice->synth) {
          prg32_audio_synth_release(voice, g_prg32_audio.config.sample_rate);
        } else {
          voice->active = false;
        }
      }
    }
  }
  prg32_audio_unlock();
}

/* Sample `index` of a PCM sample on the signed 16-bit scale: an unsigned
 * 8-bit byte becomes (s - 128) x 256 (a multiply, not `<< 8`, which is
 * undefined in C for negative values); PCM16 data is read as two
 * little-endian bytes, so neither alignment nor the host's byte order
 * matters. */
static int32_t sample_value(const prg32_audio_sample_slot_t *sample, uint32_t index) {
  if ((sample->desc.flags & PRG32_AUDIO_SAMPLE_PCM16) != 0u) {
    const uint8_t *bytes = &sample->data[index * 2u];
    uint16_t raw = (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8));
    return (int32_t)(int16_t)raw;
  }
  if (sample->signed8) {
    /* A MOD sample: EFx may have inverted this byte (increment 19). */
    uint8_t byte = (uint8_t)(sample->data[index] ^ prg32_audio_mod_funk_mask(sample, index));
    return (int32_t)(int8_t)byte * 256;
  }
  return ((int32_t)sample->data[index] - 128) * 256;
}

/* Linear interpolation (PRG32_AUDIO_SAMPLE_INTERPOLATE): between sample
 * `index` (a) and the one that plays next (b), at the Q16 fraction of the
 * position. The weight is that fraction halved, w = frac >> 1 (Q15), so
 * (b - a) x w stays below 2^31 for any two 16-bit values:
 *   y = a + ((b - a) x w >> 15), the shift rounding toward minus infinity.
 * The next sample is index + 1, or loop_start when index + 1 reaches the end
 * of a valid loop; at the end of a one-shot sample b = a (no extrapolation). */
static int32_t interpolated_value(const prg32_audio_voice_t *voice,
                                  const prg32_audio_sample_slot_t *sample,
                                  uint32_t index) {
  int32_t a = sample_value(sample, index);
  uint32_t next = index + 1u;
  bool valid_loop = voice->loop && voice->loop_end > voice->loop_start &&
                    voice->loop_end <= sample->desc.length;
  if (valid_loop && next >= voice->loop_end) {
    next = voice->loop_start;
  } else if (next >= sample->desc.length) {
    next = index;
  }
  int32_t b = sample_value(sample, next);
  int32_t w = (int32_t)((voice->position_fp & 0xffffu) >> 1);
  return a + (((b - a) * w) >> 15);
}

static int32_t mix_voice_sample(prg32_audio_voice_t *voice, uint8_t channel) {
  if (voice->synth) {
    int32_t pcm = prg32_audio_synth_next(
        voice, g_prg32_audio.config.sample_rate);
    pcm = (pcm * voice->volume) >> 8;
    pcm = (pcm * prg32_audio_mix_volume(voice->bus)[channel]) >> 8;
    pcm = (pcm * bus_gain(voice->bus)) >> 8;
    return (pcm * g_prg32_audio.master_volume) >> 9;
  }
  /* A MOD voice reads the module's sample slot (increment 9). */
  const prg32_audio_sample_slot_t *sample =
      voice->mod_sample ? voice->mod_sample
                        : &g_prg32_audio.samples[voice->sample_id];
  /* The index is compared in 64 bits: a sample can hold 65536 frames and
   * more (increment 10, finding 10). Below the length it fits in 32 bits. */
  uint64_t index64 = voice->position_fp >> PRG32_AUDIO_FP_SHIFT;
  if (index64 >= sample->desc.length) {
    if (!voice->loop || voice->loop_end <= voice->loop_start ||
        voice->loop_end > sample->desc.length) {
      voice->active = false;
      return 0;
    }
    index64 = voice->loop_start;
    voice->position_fp = index64 << PRG32_AUDIO_FP_SHIFT;
  }
  uint32_t index = (uint32_t)index64;

  /* The `>>` below are arithmetic shifts on every supported compiler;
   * docs/software/audio_engine.md specifies them as division rounded toward
   * minus infinity. Without either new flag this is the legacy nearest
   * sample, unchanged (golden vectors). */
  int32_t pcm = (sample->desc.flags & PRG32_AUDIO_SAMPLE_INTERPOLATE) != 0u
                    ? interpolated_value(voice, sample, index)
                    : sample_value(sample, index);
  /* The MOD's E0x filter (increment 12): a one-pole low-pass at 3275 Hz on
   * the module's voices, y += (x - y) x 19881 / 32768 at the 22050 Hz engine
   * rate. While it is off the state follows the sample, so turning it on
   * starts without a step; voices of a module that never turns it on
   * produce the samples of increment 9 exactly. */
  if (voice->mod_sample) {
    if (g_prg32_audio.mod.filter) {
      voice->mod_lowpass += ((pcm - voice->mod_lowpass) * PRG32_AUDIO_MOD_FILTER_Q15) >> 15;
      pcm = voice->mod_lowpass;
    } else {
      voice->mod_lowpass = pcm;
    }
  }
  // Apply volumes sequentially. We use bit-shifts (>> 8, effectively dividing by 256)
  // instead of division to maximize performance on the microcontroller.
  // Doing this in steps prevents the 32-bit overflow that happens if we multiply all gains first.
  pcm = (pcm * voice->volume) >> 8;
  /* The channel volume of the voice's mix: shared, or its bus's own in the
   * per-bus mode (increment 13). */
  pcm = (pcm * prg32_audio_mix_volume(voice->bus)[channel]) >> 8;
  // The voice's bus (increment 6): a gain of 256, an exact identity, at the
  // default bus volume 255.
  pcm = (pcm * bus_gain(voice->bus)) >> 8;
  // Shift by 9 instead of 8 to add 50% headroom (6dB).
  // This prevents harsh clipping/grating when multiple voices play together.
  pcm = (pcm * g_prg32_audio.master_volume) >> 9;
  voice->position_fp += voice->step_fp;

  if (voice->loop && voice->loop_end > voice->loop_start) {
    uint64_t loop_end_fp = (uint64_t)voice->loop_end << PRG32_AUDIO_FP_SHIFT;
    uint64_t loop_len_fp = (uint64_t)(voice->loop_end - voice->loop_start)
                           << PRG32_AUDIO_FP_SHIFT;
    while (voice->position_fp >= loop_end_fp) {
      voice->position_fp -= loop_len_fp;
    }
  }
  return pcm;
}

void prg32_audio_mix_mono(int16_t *buffer, size_t frames) {
  if (!buffer || frames == 0) {
    return;
  }
  memset(buffer, 0, frames * sizeof(int16_t));
  prg32_audio_lock();
  for (size_t frame = 0; frame < frames; ++frame) {
    int32_t accum = 0;
    for (uint8_t ch = 0; ch < g_prg32_audio.max_voices; ++ch) {
      prg32_audio_voice_t *voice = &g_prg32_audio.voices[ch];
      if (voice->active) {
        accum += mix_voice_sample(voice, ch);
      }
    }
    buffer[frame] = clamp16(accum);
  }
  prg32_audio_unlock();
}

void prg32_audio_mix_stereo(int16_t *buffer, size_t frames) {
  if (!buffer || frames == 0) {
    return;
  }
  memset(buffer, 0, frames * 2u * sizeof(int16_t));
  prg32_audio_lock();
  for (size_t frame = 0; frame < frames; ++frame) {
    int32_t left = 0;
    int32_t right = 0;
    for (uint8_t ch = 0; ch < g_prg32_audio.max_voices; ++ch) {
      prg32_audio_voice_t *voice = &g_prg32_audio.voices[ch];
      if (!voice->active) {
        continue;
      }
      int32_t pcm = mix_voice_sample(voice, ch);
      left += (pcm * prg32_audio_pan_left_gain(voice->pan)) / 255;
      right += (pcm * prg32_audio_pan_right_gain(voice->pan)) / 255;
    }
    buffer[frame * 2u] = clamp16(left);
    buffer[frame * 2u + 1u] = clamp16(right);
  }
  prg32_audio_unlock();
}

/* The logical audio clock. Only the audio task calls it (through
 * prg32_audio_render), so it needs no lock. 64-bit intermediate: frames x 1000
 * cannot overflow for any buffer size. */
uint32_t prg32_audio_clock_advance(size_t frames) {
  uint32_t rate = g_prg32_audio.config.sample_rate;
  if (rate == 0) {
    return 0;
  }
  uint64_t scaled = (uint64_t)frames * 1000u + g_prg32_audio.clock_remainder;
  g_prg32_audio.clock_remainder = (uint32_t)(scaled % rate);
  return (uint32_t)(scaled / rate);
}

/* True while something in the engine waits for a millisecond to pass: a
 * playing track or MOD, a timed note (prg32_audio_note), or a scheduled call
 * (increment 7). Read under the lock, since a cartridge call can start any of
 * them between two segments of a buffer. */
static bool timed_work_pending(void) {
  bool pending = false;
  prg32_audio_lock();
  if (g_prg32_audio.tracker.active || g_prg32_audio.mod.active ||
      g_prg32_audio.scheduled_count != 0) {
    pending = true;
  }
  for (uint8_t ch = 0; !pending && ch < g_prg32_audio.max_voices; ++ch) {
    const prg32_audio_voice_t *voice = &g_prg32_audio.voices[ch];
    if (voice->active && voice->duration_left_ms > 0) {
      pending = true;
    }
  }
  prg32_audio_unlock();
  return pending;
}

/* Frames from the current clock position to the frame at which the next whole
 * millisecond is complete: the smallest k with k x 1000 + remainder >= rate,
 * that is ceil((rate - remainder) / 1000). Between 1 and 23 at 22050 Hz. */
static size_t frames_to_next_ms(void) {
  uint32_t rate = g_prg32_audio.config.sample_rate;
  uint32_t missing = rate - g_prg32_audio.clock_remainder;
  return (size_t)((missing + 999u) / 1000u);
}

/* Sample-accurate events (Phase D increment 4): sound first, then time. The
 * frames up to the next millisecond boundary are mixed, the clock advances
 * over them, and only then do the tracker and the timed notes step, so an
 * event due at engine millisecond m takes effect from frame ceil(m x rate /
 * 1000), the first frame of that millisecond, whatever the buffer size. While
 * nothing waits for time the buffer is mixed in one piece. Every split mixes
 * the same frames in the same order, so any sequence of buffer sizes renders
 * the same PCM. */
void prg32_audio_render(int16_t *buffer, size_t frames) {
  size_t channels =
      g_prg32_audio.config.mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
  size_t done = 0;
  while (done < frames) {
    size_t run = frames - done;
    if (g_prg32_audio.config.sample_rate != 0 && timed_work_pending()) {
      size_t boundary = frames_to_next_ms();
      if (boundary < run) {
        run = boundary;
      }
    }
    if (channels == 2u) {
      prg32_audio_mix_stereo(&buffer[done * 2u], run);
    } else {
      prg32_audio_mix_mono(&buffer[done], run);
    }
    uint32_t elapsed_ms = prg32_audio_clock_advance(run);
    g_prg32_audio.rendered_frames += run;
    if (elapsed_ms != 0) {
      prg32_audio_lock();
      g_prg32_audio.clock_ms += elapsed_ms;
      prg32_audio_unlock();
      /* Same order at every boundary: tracker events, MOD ticks, note
       * timers, then the cartridge's scheduled calls due by the millisecond
       * just reached. */
      prg32_audio_tracker_step(elapsed_ms);
      prg32_audio_mod_step(elapsed_ms);
      prg32_audio_voices_step(elapsed_ms);
      prg32_audio_schedule_run();
    }
    done += run;
  }
}

/* ---- Output stage (Phase D increment 2) ---------------------------------- */

/* Next engine frame for the resampler: the engine renders a whole block of
 * PRG32_AUDIO_ENGINE_BLOCK_FRAMES frames when the last one is used up, so the
 * engine sees the same buffers, and the same event timing, at every output
 * rate and output buffer size. */
static void resampler_pull(int16_t frame[2], uint8_t channels) {
  if (g_prg32_audio.resampler.block_pos >= g_prg32_audio.resampler.block_len) {
    prg32_audio_render(g_prg32_audio.resampler.block,
                       PRG32_AUDIO_ENGINE_BLOCK_FRAMES);
    g_prg32_audio.resampler.block_pos = 0;
    g_prg32_audio.resampler.block_len = PRG32_AUDIO_ENGINE_BLOCK_FRAMES;
  }
  const int16_t *src =
      &g_prg32_audio.resampler.block[g_prg32_audio.resampler.block_pos * channels];
  frame[0] = src[0];
  frame[1] = channels == 2u ? src[1] : src[0];
  g_prg32_audio.resampler.block_pos++;

  const int16_t *fir = g_prg32_audio.resampler.fir;
  if (!fir) {
    return;
  }
  /* Anti-aliasing: y[n] = sum of h[i] x[n - i] over the taps, in 64 bits
   * (the 16 kHz filter's taps add up to more than 2 x 32768 in magnitude, so
   * 32 bits could overflow), then (sum + 2^14) >> 15: Q15 rounded half up,
   * clamped to 16 bits. The ring starts from silence. */
  uint32_t taps = PRG32_AUDIO_OUTPUT_FIR_TAPS;
  uint32_t pos = g_prg32_audio.resampler.history_pos + 1u;
  if (pos >= taps) {
    pos = 0;
  }
  g_prg32_audio.resampler.history_pos = (uint8_t)pos;
  for (uint8_t c = 0; c < channels; ++c) {
    int16_t *ring = g_prg32_audio.resampler.history[c];
    ring[pos] = frame[c];
    int64_t sum = 0;
    uint32_t index = pos;
    for (uint32_t i = 0; i < taps; ++i) {
      sum += (int64_t)fir[i] * ring[index];
      index = index == 0 ? taps - 1u : index - 1u;
    }
    int64_t rounded = (sum + 16384) >> 15;
    if (rounded > INT16_MAX) {
      rounded = INT16_MAX;
    } else if (rounded < INT16_MIN) {
      rounded = INT16_MIN;
    }
    frame[c] = (int16_t)rounded;
  }
  if (channels == 1u) {
    frame[1] = frame[0];
  }
}

/* Linear interpolation with exact rational positions: output frame k lies at
 * engine position k x in / out. `phase` is that position's fraction in
 * 1/out units, so no error accumulates; the weight is phase x 65536 / out
 * (Q16, rounded down), and the result is current + ((next - current) x
 * weight >> 16), the shift rounding toward minus infinity. Below the
 * engine rate, resampler_pull() first low-pass filters the engine frames
 * (increment 3), so that little engine content above half the output rate is
 * left to fold back. */
void prg32_audio_render_output(int16_t *buffer, size_t frames) {
  uint32_t in_rate = g_prg32_audio.config.sample_rate;
  uint32_t out_rate = g_prg32_audio.output_rate;
  if (!buffer || frames == 0) {
    return;
  }
  if (out_rate == 0 || out_rate == in_rate) {
    prg32_audio_render(buffer, frames);
    return;
  }
  uint8_t channels =
      g_prg32_audio.config.mode == PRG32_AUDIO_MODE_STEREO ? 2u : 1u;
  if (g_prg32_audio.resampler.channels != channels) {
    /* First buffer, or the mode changed: start again from a fresh block (the
     * frames left in the old block were laid out for the other mode). */
    g_prg32_audio.resampler.channels = channels;
    g_prg32_audio.resampler.phase = 0;
    g_prg32_audio.resampler.block_pos = 0;
    g_prg32_audio.resampler.block_len = 0;
    g_prg32_audio.resampler.history_pos = 0;
    memset(g_prg32_audio.resampler.history, 0,
           sizeof(g_prg32_audio.resampler.history));
    resampler_pull(g_prg32_audio.resampler.current, channels);
    resampler_pull(g_prg32_audio.resampler.next, channels);
  }
  for (size_t k = 0; k < frames; ++k) {
    int64_t weight =
        ((int64_t)g_prg32_audio.resampler.phase << 16) / out_rate;
    for (uint8_t c = 0; c < channels; ++c) {
      int64_t a = g_prg32_audio.resampler.current[c];
      int64_t b = g_prg32_audio.resampler.next[c];
      /* |b - a| < 2^16 and weight < 2^16: the product fits easily in 64 bits,
       * and the result lies between a and b, so it needs no clamp. */
      buffer[k * channels + c] = (int16_t)(a + (((b - a) * weight) >> 16));
    }
    g_prg32_audio.resampler.phase += in_rate;
    while (g_prg32_audio.resampler.phase >= out_rate) {
      g_prg32_audio.resampler.phase -= out_rate;
      g_prg32_audio.resampler.current[0] = g_prg32_audio.resampler.next[0];
      g_prg32_audio.resampler.current[1] = g_prg32_audio.resampler.next[1];
      resampler_pull(g_prg32_audio.resampler.next, channels);
    }
  }
}
