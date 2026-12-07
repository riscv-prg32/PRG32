/* MOD playback (Phase D increment 9; every E command but EFx, 8xx panning
 * and 1 to 32 channels since increment 12; EFx since increment 19).
 *
 * A ProTracker module, played from the cartridge's own memory, channel c on
 * voice c and the music bus. Written for PRG32 from the published MOD
 * format; no third-party player code. docs/software/audio_engine.md#mod-playback
 * specifies every rule below, and the golden harness checks them.
 *
 * Bounds: the header and pattern data are checked once in
 * prg32_audio_mod_play(); afterwards every read is of a pattern cell whose
 * pattern number was checked, and every sample of a slot whose length was
 * clamped to the bytes the file holds. A tick does constant work, and every
 * row takes at least one tick, so no module can stall the audio task.
 *
 * Time: a tick is 2500 / bpm ms (20 ms at the default 125 BPM). The engine
 * calls prg32_audio_mod_step() at every millisecond boundary while a module
 * plays, with ticks counted in units of ms x bpm, so the average tick length
 * is exact and every tick starts on the first frame of a millisecond: the same
 * PCM at every buffer size, as for the tracker.
 *
 * EFx (increment 19) inverts sample bytes, as ProTracker does, without
 * writing the module: the inverted bytes are bits in M.funk_bits, which the
 * mixer applies to every byte it reads (prg32_audio_mod_funk_mask). */
#include "audio_internal.h"
#include <string.h>

#define MOD_HEADER_SIZE 1084u
#define MOD_ROWS 64u
#define MOD_CELL_SIZE 4u
#define MOD_PERIOD_MIN 113u      /* B-3: the limit of the slides */
#define MOD_PERIOD_MAX 856u      /* C-1 */
#define MOD_PERIOD_FLOOR 28u     /* lowest period sent to a voice */
#define MOD_TICK_UNITS 2500u     /* ms x bpm in one tick */
/* Amiga PAL Paula clock / 2: a period p plays 3546895 / p samples a second. */
#define MOD_PAULA_HZ 3546895u

/* ProTracker's periods for finetune 0, C-1 to B-3. */
static const uint16_t k_periods[36] = {
    856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453,
    428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
    214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113,
};

/* Finetune -8..7 as Q16 factors 2^(-finetune / 96) (an eighth of a semitone
 * each). ProTracker keeps a table per finetune; PRG32 computes those rows from
 * the finetune-0 row, so a finetuned period can differ from ProTracker's by
 * one unit. */
static const uint32_t k_finetune_q16[16] = {
    69433, 68933, 68438, 67945, 67456, 66971, 66489, 66011,
    65536, 65065, 64596, 64132, 63670, 63212, 62757, 62306,
};

/* ProTracker's vibrato and tremolo sine, half a period. */
static const uint8_t k_sine[32] = {
    0,   24,  49,  74,  97,  120, 141, 161, 180, 197, 212, 224, 235, 244, 250, 253,
    255, 253, 250, 244, 235, 224, 212, 197, 180, 161, 141, 120, 97,  74,  49,  24,
};

/* EFx: what x adds to a channel's counter each tick, ProTracker's FunkTable.
 * A byte is inverted each time the counter reaches 128. */
static const uint8_t k_funk[16] = {
    0, 5, 6, 7, 8, 10, 11, 13, 16, 19, 22, 26, 32, 43, 64, 128,
};

/* Stereo placement of channel c: left, right, right, left, repeated every
 * four channels, at half the Amiga's full separation. */
static int8_t default_pan(uint8_t c) {
  uint8_t lane = c & 3u;
  return (int8_t)(lane == 0u || lane == 3u ? -32 : 32);
}

/* A signed nibble: 0..7 as is, 8..15 as -8..-1 (finetune, E5x). */
static int8_t signed_nibble(uint8_t value) {
  value &= 0x0fu;
  return (int8_t)(value >= 8u ? (int)value - 16 : (int)value);
}

/* 8xx: 00 full left (-64) to FF full right (63), 80 the centre. */
static int8_t pan_from_byte(uint8_t value) {
  return (int8_t)((int)(value >> 1) - 64);
}

#define M (g_prg32_audio.mod)

static uint16_t be16(const uint8_t *p) {
  return (uint16_t)((p[0] << 8) | p[1]);
}

static uint16_t finetuned(uint16_t period, int8_t finetune) {
  uint32_t value = ((uint32_t)period * k_finetune_q16[finetune + 8] + 32768u) >> 16;
  return (uint16_t)value;
}

/* Index of the finetune-0 period nearest to `period`. */
static uint8_t note_index(uint16_t period) {
  uint8_t best = 0;
  uint32_t best_distance = 0xffffffffu;
  for (uint8_t i = 0; i < 36; ++i) {
    uint32_t d = period > k_periods[i] ? period - k_periods[i] : k_periods[i] - period;
    if (d < best_distance) {
      best_distance = d;
      best = i;
    }
  }
  return best;
}

/* A pattern period with the channel's finetune: the period itself at
 * finetune 0, else the finetuned period of the nearest note. */
static uint16_t note_period(uint16_t period, int8_t finetune) {
  if (finetune == 0) {
    return period;
  }
  return finetuned(k_periods[note_index(period)], finetune);
}

/* Engine sample step (16.16) for an Amiga period. */
static uint32_t period_step(uint16_t period) {
  if (period < MOD_PERIOD_FLOOR) {
    period = MOD_PERIOD_FLOOR;
  }
  uint64_t step = ((uint64_t)MOD_PAULA_HZ << PRG32_AUDIO_FP_SHIFT) /
                  ((uint64_t)period * g_prg32_audio.config.sample_rate);
  return (uint32_t)step;
}

/* MOD volume 0..64 as a voice volume 0..255. */
static uint8_t voice_volume(uint8_t volume) {
  return (uint8_t)(((uint32_t)volume * 255u + 32u) / 64u);
}

/* The voice of channel `c` while it still plays this MOD's sample; NULL once
 * another start has taken it. */
static prg32_audio_voice_t *own_voice(uint8_t c) {
  prg32_audio_voice_t *voice = &g_prg32_audio.voices[c];
  if (!voice->active || !voice->mod_sample ||
      voice->mod_sample < &M.samples[0] ||
      voice->mod_sample >= &M.samples[PRG32_AUDIO_MOD_SAMPLES]) {
    return NULL;
  }
  return voice;
}

/* E3x glissando: the highest note (at the channel's finetune) whose period
 * is at most `period`, as ProTracker's search from C-1 upwards; B-3 below. */
static uint16_t semitone_at_or_below(uint16_t period, int8_t finetune) {
  for (uint8_t i = 0; i < 36; ++i) {
    uint16_t p = finetuned(k_periods[i], finetune);
    if (period >= p) {
      return p;
    }
  }
  return finetuned(k_periods[35], finetune);
}

/* The period a tone portamento sends: in semitones with E3x on. */
static uint16_t porta_out(const prg32_audio_mod_channel_t *ch) {
  return ch->glissando ? semitone_at_or_below(ch->period, ch->finetune) : ch->period;
}

static void trigger(uint8_t c, uint16_t period, uint32_t offset) {
  prg32_audio_mod_channel_t *ch = &M.ch[c];
  const prg32_audio_sample_slot_t *slot =
      ch->sample ? &M.samples[ch->sample - 1u] : NULL;
  if (!slot || !slot->present) {
    if (own_voice(c)) {
      g_prg32_audio.voices[c].active = false;
    }
    return;
  }
  prg32_audio_mod_voice_start_locked(c, slot, offset, period_step(period),
                                     voice_volume(ch->volume), ch->pan);
}

static void slide_volume(prg32_audio_mod_channel_t *ch, uint8_t param) {
  uint8_t up = param >> 4;
  uint8_t down = param & 0x0f;
  if (up) {
    ch->volume = (uint8_t)(ch->volume + up > 64 ? 64 : ch->volume + up);
  } else {
    ch->volume = (uint8_t)(ch->volume < down ? 0 : ch->volume - down);
  }
}

static void tone_porta(prg32_audio_mod_channel_t *ch) {
  if (ch->target == 0 || ch->period == ch->target) {
    return;
  }
  if (ch->period < ch->target) {
    uint32_t p = (uint32_t)ch->period + ch->porta_speed;
    ch->period = (uint16_t)(p > ch->target ? ch->target : p);
  } else {
    ch->period = (uint16_t)(ch->period < ch->target + ch->porta_speed
                                ? ch->target
                                : ch->period - ch->porta_speed);
  }
}

/* The bitmap of a sample's EFx region, handed out the first time EFx inverts
 * one of its bytes: false when the region did not fit in what was left of
 * M.funk_bits, then and ever after for this module (counted once). */
static bool funk_bitmap(prg32_audio_mod_funk_region_t *region) {
  if (region->bitmap >= 0) {
    return true;
  }
  if (region->bitmap == PRG32_AUDIO_MOD_FUNK_REFUSED) {
    return false;
  }
  uint32_t need = (region->length + 7u) / 8u;
  if (need > PRG32_AUDIO_MOD_FUNK_BITMAP_BYTES - M.funk_used) {
    region->bitmap = PRG32_AUDIO_MOD_FUNK_REFUSED;
    M.funk_refused++;
    return false;
  }
  region->bitmap = (int16_t)M.funk_used;
  M.funk_used = (uint16_t)(M.funk_used + need);
  return true;
}

/* EFx, once a tick (ProTracker's UpdateFunk): the counter grows by the
 * speed's step; when it reaches 128 it starts again from 0, the channel moves
 * to the next byte of its sample's region (back to the region's first byte
 * after its last) and inverts it. A sample number puts the channel back on
 * the region's first byte, so the first byte inverted is the second. */
static void funk_update(prg32_audio_mod_channel_t *ch) {
  if (ch->funk_speed == 0) {
    return;
  }
  ch->funk_count = (uint8_t)(ch->funk_count + k_funk[ch->funk_speed]);
  if (ch->funk_count < 128u) {
    return;
  }
  ch->funk_count = 0;
  if (ch->funk_sample == 0) {
    return;
  }
  prg32_audio_mod_funk_region_t *region = &M.funk[ch->funk_sample - 1u];
  if (region->length == 0) {
    return;
  }
  if (++ch->funk_pos >= region->length) {
    ch->funk_pos = 0;
  }
  if (funk_bitmap(region)) {
    M.funk_bits[(uint32_t)region->bitmap + (ch->funk_pos >> 3)] ^=
        (uint8_t)(1u << (ch->funk_pos & 7u));
  }
}

/* The magnitude 0..255 of a vibrato or tremolo waveform (E4x, E7x) at a
 * position 0..255, as ProTracker 2: 0 sine, 1 ramp down, 2 and 3 square (3 is
 * random in some other trackers). The sign is + in the first half of the
 * cycle, - in the second. */
static uint8_t wave_value(uint8_t wave, uint8_t pos) {
  uint8_t index = (uint8_t)((pos >> 2) & 31u);
  switch (wave & 3u) {
  case 0:
    return k_sine[index];
  case 1:
    return (uint8_t)(pos < 128 ? index * 8u : 255u - index * 8u);
  default:
    return 255;
  }
}

/* Vibrato: the period plus or minus wave x depth / 128 (positive for the
 * first half of the cycle); the position moves 4 x speed per tick (of 256). */
static uint16_t vibrato(prg32_audio_mod_channel_t *ch) {
  uint16_t delta = (uint16_t)((wave_value(ch->vib_wave, ch->vib_pos) * ch->vib_depth) >> 7);
  uint16_t out = ch->vib_pos < 128 ? (uint16_t)(ch->period + delta)
                                   : (uint16_t)(ch->period > delta ? ch->period - delta : 0);
  ch->vib_pos = (uint8_t)(ch->vib_pos + ch->vib_speed * 4u);
  return out;
}

/* Tremolo: the volume plus or minus wave x depth / 64, clamped to 0..64. */
static uint8_t tremolo(prg32_audio_mod_channel_t *ch) {
  int32_t delta = (wave_value(ch->trem_wave, ch->trem_pos) * ch->trem_depth) >> 6;
  int32_t out = ch->trem_pos < 128 ? ch->volume + delta : ch->volume - delta;
  ch->trem_pos = (uint8_t)(ch->trem_pos + ch->trem_speed * 4u);
  return (uint8_t)(out < 0 ? 0 : out > 64 ? 64 : out);
}

/* Arpeggio: the base note, then x, then y semitones up, by tick mod 3. */
static uint16_t arpeggio(const prg32_audio_mod_channel_t *ch) {
  uint8_t step = (uint8_t)(M.tick % 3u);
  if (step == 0) {
    return ch->period;
  }
  uint8_t semitones = step == 1 ? (uint8_t)(ch->param >> 4) : (uint8_t)(ch->param & 0x0f);
  int8_t finetune = ch->finetune;
  uint8_t base = 0;
  uint32_t best = 0xffffffffu;
  for (uint8_t i = 0; i < 36; ++i) {
    uint16_t p = finetuned(k_periods[i], finetune);
    uint32_t d = ch->period > p ? ch->period - p : p - ch->period;
    if (d < best) {
      best = d;
      base = i;
    }
  }
  uint8_t index = (uint8_t)(base + semitones > 35 ? 35 : base + semitones);
  return finetuned(k_periods[index], finetune);
}

/* Read row `M.row` of the current pattern: notes, samples, and the effects of
 * tick 0. Returns false, with the module stopped, when the order table names
 * a pattern past those parse() found (increment 14): the cartridge's memory
 * changed under a playing module, and that pattern would be read past the
 * module's end. A module that stays as it was never stops here. */
static bool read_row(void) {
  if (M.orders[M.order] >= M.pattern_count) {
    prg32_audio_mod_stop_locked();
    return false;
  }
  uint32_t row_size = (uint32_t)M.channels * MOD_CELL_SIZE;
  const uint8_t *row = M.patterns +
                       (uint32_t)M.orders[M.order] * row_size * MOD_ROWS +
                       (uint32_t)M.row * row_size;
  bool order_seen = false; /* a Bxx in this row */
  bool break_seen = false; /* a Dxx in this row */
  for (uint8_t c = 0; c < M.channels; ++c) {
    const uint8_t *cell = row + (uint32_t)c * MOD_CELL_SIZE;
    prg32_audio_mod_channel_t *ch = &M.ch[c];
    uint8_t sample = (uint8_t)((cell[0] & 0xf0) | (cell[2] >> 4));
    uint16_t period = (uint16_t)(((cell[0] & 0x0f) << 8) | cell[1]);
    uint8_t effect = cell[2] & 0x0f;
    uint8_t param = cell[3];
    uint8_t ex = param >> 4;
    uint8_t ey = param & 0x0f;
    ch->effect = effect;
    ch->param = param;
    ch->delayed_period = 0;

    if (sample >= 1 && sample <= PRG32_AUDIO_MOD_SAMPLES) {
      ch->sample = sample;
      ch->volume = M.sample_volume[sample - 1u];
      ch->finetune = M.finetune[sample - 1u];
      ch->funk_sample = sample; /* EFx walks this sample's loop from its start */
      ch->funk_pos = 0;
    }
    if (effect == 0x9 && param) {
      ch->offset = param;
    }
    /* E5x before the note, so the cell's own note takes the new finetune. */
    if (effect == 0xe && ex == 0x5) {
      ch->finetune = signed_nibble(ey);
    }
    if (period) {
      uint16_t p = note_period(period, ch->finetune);
      if (effect == 0x3 || effect == 0x5) {
        ch->target = p;
      } else if (effect == 0xe && ex == 0xd && ey) {
        ch->delayed_period = p;
        ch->delayed_sample = ch->sample;
      } else {
        ch->period = p;
        if (!(ch->vib_wave & 4u)) {
          ch->vib_pos = 0;
        }
        if (!(ch->trem_wave & 4u)) {
          ch->trem_pos = 0;
        }
        trigger(c, p, effect == 0x9 ? (uint32_t)ch->offset * 256u : 0u);
      }
    }

    switch (effect) {
    case 0x3:
      if (param) {
        ch->porta_speed = param;
      }
      break;
    case 0x4:
      if (ex) ch->vib_speed = ex;
      if (ey) ch->vib_depth = ey;
      break;
    case 0x7:
      if (ex) ch->trem_speed = ex;
      if (ey) ch->trem_depth = ey;
      break;
    case 0x8: /* panning, as FastTracker and multichannel trackers */
      ch->pan = pan_from_byte(param);
      break;
    case 0xb: /* with a Dxx in the same row: this order, that row */
      M.jump = true;
      M.jump_order = param;
      if (!break_seen) {
        M.jump_row = 0;
      }
      order_seen = true;
      break;
    case 0xc:
      ch->volume = param > 64 ? 64 : param;
      break;
    case 0xd: {
      uint8_t target_row = (uint8_t)(ex * 10u + ey);
      M.jump_row = target_row >= MOD_ROWS ? 0 : target_row;
      if (!order_seen) {
        M.jump_order = (uint8_t)(M.order + 1u);
      }
      break_seen = true;
      M.jump = true;
      break;
    }
    case 0xe:
      switch (ex) {
      case 0x0: /* the Amiga LED filter: 0 on, 1 off (ProTracker's bit 0) */
        M.filter = (ey & 1u) == 0u;
        break;
      case 0x1:
        /* Unsigned throughout: the test keeps the difference >= 0. */
        ch->period = (uint16_t)(ch->period < MOD_PERIOD_MIN + ey ? MOD_PERIOD_MIN
                                                                 : (uint32_t)ch->period - ey);
        break;
      case 0x2:
        ch->period = (uint16_t)(ch->period + ey > MOD_PERIOD_MAX ? MOD_PERIOD_MAX
                                                                 : (uint32_t)ch->period + ey);
        break;
      case 0x3:
        ch->glissando = ey != 0;
        break;
      case 0x4:
        ch->vib_wave = (uint8_t)(ey & 7u);
        break;
      case 0x5:
        break; /* read before the note above */
      case 0x6:
        if (ey == 0) {
          ch->loop_row = M.row;
        } else if (ch->loop_count == 0) {
          ch->loop_count = ey;
          M.jump = true;
          M.jump_order = M.order;
          M.jump_row = ch->loop_row;
        } else if (--ch->loop_count != 0) {
          M.jump = true;
          M.jump_order = M.order;
          M.jump_row = ch->loop_row;
        }
        break;
      case 0x7:
        ch->trem_wave = (uint8_t)(ey & 7u);
        break;
      case 0x8: /* coarse panning in 16 steps, as 8xx with xx = x x 17 */
        ch->pan = pan_from_byte((uint8_t)(ey * 17u));
        break;
      case 0xa:
        ch->volume = (uint8_t)(ch->volume + ey > 64 ? 64 : ch->volume + ey);
        break;
      case 0xb:
        ch->volume = (uint8_t)(ch->volume < ey ? 0 : ch->volume - ey);
        break;
      case 0xc:
        if (ey == 0) {
          ch->volume = 0;
        }
        break;
      case 0xe:
        if (M.pattern_delay == 0) {
          M.pattern_delay = ey;
        }
        break;
      case 0xf:
        /* EFx (ProTracker's "invert loop", increment 19): the speed, kept
         * until the next EFx (EF0 stops it), and on this tick a first step. */
        ch->funk_speed = ey;
        funk_update(ch);
        break;
      default:
        break; /* E9x and EDx act on the ticks after the first */
      }
      break;
    case 0xf:
      if (param == 0) {
        break; /* ProTracker stops the song here; PRG32 ignores F00 */
      }
      if (param < 32) {
        M.speed = param;
      } else {
        M.bpm = param;
      }
      break;
    default:
      break;
    }
    ch->out_period = ch->effect == 0x0 && ch->param ? arpeggio(ch) : ch->period;
    ch->out_volume = ch->volume;
  }
  return true;
}

/* The effects of a tick after the first of a row (and of every tick of a row
 * that EEx repeats). */
static void tick_effects(void) {
  for (uint8_t c = 0; c < M.channels; ++c) {
    prg32_audio_mod_channel_t *ch = &M.ch[c];
    uint8_t ex = ch->param >> 4;
    uint8_t ey = ch->param & 0x0f;
    uint16_t out = ch->period;
    funk_update(ch); /* EFx runs on every tick, whatever this row's effect */
    switch (ch->effect) {
    case 0x0:
      if (ch->param) {
        out = arpeggio(ch);
      }
      break;
    case 0x1:
      /* Unsigned throughout: the test keeps the difference >= 0. */
      ch->period = (uint16_t)(ch->period < MOD_PERIOD_MIN + ch->param
                                  ? MOD_PERIOD_MIN
                                  : (uint32_t)ch->period - ch->param);
      out = ch->period;
      break;
    case 0x2:
      ch->period = (uint16_t)(ch->period + ch->param > MOD_PERIOD_MAX
                                  ? MOD_PERIOD_MAX
                                  : (uint32_t)ch->period + ch->param);
      out = ch->period;
      break;
    case 0x3:
      tone_porta(ch);
      out = porta_out(ch);
      break;
    case 0x4:
      out = vibrato(ch);
      break;
    case 0x5:
      tone_porta(ch);
      slide_volume(ch, ch->param);
      out = porta_out(ch);
      break;
    case 0x6:
      out = vibrato(ch);
      slide_volume(ch, ch->param);
      break;
    case 0xa:
      slide_volume(ch, ch->param);
      break;
    case 0xe:
      if (ex == 0x9 && ey && M.tick % ey == 0) {
        trigger(c, ch->period, 0);
      } else if (ex == 0xc && M.tick == ey) {
        ch->volume = 0;
      } else if (ex == 0xd && M.tick == ey && ch->delayed_period) {
        ch->period = ch->delayed_period;
        ch->sample = ch->delayed_sample;
        ch->delayed_period = 0;
        if (!(ch->vib_wave & 4u)) {
          ch->vib_pos = 0;
        }
        if (!(ch->trem_wave & 4u)) {
          ch->trem_pos = 0;
        }
        trigger(c, ch->period, 0);
      }
      out = ch->period;
      break;
    default:
      break;
    }
    ch->out_period = out;
    ch->out_volume = ch->effect == 0x7 ? tremolo(ch) : ch->volume;
  }
}

/* Send each channel's period, volume and pan to its voice. */
static void update_voices(void) {
  for (uint8_t c = 0; c < M.channels; ++c) {
    prg32_audio_voice_t *voice = own_voice(c);
    if (voice) {
      voice->step_fp = period_step(M.ch[c].out_period);
      voice->volume = voice_volume(M.ch[c].out_volume);
      voice->pan = M.ch[c].pan;
      g_prg32_audio.channel_pan[c] = M.ch[c].pan;
    }
  }
}

/* The end of a row: the next row, a jump, or the end of the song. Returns
 * false when the song has ended and the module stopped. */
static bool next_row(void) {
  if (M.jump) {
    M.jump = false;
    M.order = M.jump_order;
    M.row = M.jump_row;
  } else if (++M.row >= MOD_ROWS) {
    M.row = 0;
    M.order++;
  }
  if (M.order >= M.song_length) {
    if (!M.loop) {
      prg32_audio_mod_stop_locked();
      return false;
    }
    M.order = M.restart;
  }
  return true;
}

/* One tick: the first tick of a row reads it, the others run the effects. */
static void do_tick(void) {
  if (++M.tick >= M.speed) {
    M.tick = 0;
    if (M.pattern_delay) {
      M.pattern_delay--;
      M.repeat_row = true;
    } else {
      M.repeat_row = false;
      if (!next_row()) {
        return;
      }
    }
  }
  if (M.tick == 0 && !M.repeat_row) {
    if (!read_row()) {
      return;
    }
  } else {
    tick_effects();
  }
  update_voices();
}

void prg32_audio_mod_step(uint32_t elapsed_ms) {
  prg32_audio_lock();
  if (M.active) {
    M.tick_units += elapsed_ms * M.bpm;
    while (M.active && M.tick_units >= MOD_TICK_UNITS) {
      M.tick_units -= MOD_TICK_UNITS;
      do_tick();
    }
  }
  prg32_audio_unlock();
}

static bool is_digit(uint8_t c) {
  return c >= '0' && c <= '9';
}

/* The channel count a tag at byte 1080 announces, or 0 for an unknown tag:
 * 4 for M.K., M!K!, 4CHN and FLT4; n for nCHN (1..9); nn for nnCH and nnCN
 * (10..32); 8 for CD81, OKTA and OCTA; n for TDZn (1..3). FLT8, whose
 * patterns are split in two 4-channel halves, is not accepted. */
static uint8_t tag_channels(const uint8_t *tag) {
  if (memcmp(tag, "M.K.", 4) == 0 || memcmp(tag, "M!K!", 4) == 0 ||
      memcmp(tag, "FLT4", 4) == 0) {
    return 4;
  }
  if (memcmp(tag, "CD81", 4) == 0 || memcmp(tag, "OKTA", 4) == 0 ||
      memcmp(tag, "OCTA", 4) == 0) {
    return 8;
  }
  if (memcmp(tag + 1, "CHN", 3) == 0 && is_digit(tag[0]) && tag[0] != '0') {
    return (uint8_t)(tag[0] - '0');
  }
  if (memcmp(tag, "TDZ", 3) == 0 && tag[3] >= '1' && tag[3] <= '3') {
    return (uint8_t)(tag[3] - '0');
  }
  if ((memcmp(tag + 2, "CH", 2) == 0 || memcmp(tag + 2, "CN", 2) == 0) &&
      is_digit(tag[0]) && is_digit(tag[1])) {
    uint8_t n = (uint8_t)((tag[0] - '0') * 10 + (tag[1] - '0'));
    return n >= 10 && n <= 32 ? n : 0;
  }
  return 0;
}

/* Check the module and fill the sample slots. Returns 0 or an error. */
static int parse(const uint8_t *mod, uint32_t size) {
  uint8_t channels = size < MOD_HEADER_SIZE ? 0 : tag_channels(mod + 1080);
  if (channels == 0) {
    return PRG32_AUDIO_MOD_ERR_FORMAT;
  }
  uint8_t song_length = mod[950];
  if (song_length == 0 || song_length > 128) {
    return PRG32_AUDIO_MOD_ERR_FORMAT;
  }
  uint8_t highest = 0;
  for (uint32_t i = 0; i < 128; ++i) {
    if (mod[952 + i] > 127) {
      return PRG32_AUDIO_MOD_ERR_FORMAT;
    }
    if (mod[952 + i] > highest) {
      highest = mod[952 + i];
    }
  }
  /* More channels than voices: the format is fine, this engine is too small
   * (checked after the header, before the pattern data). */
  if (channels > g_prg32_audio.max_voices || channels > PRG32_AUDIO_MOD_MAX_CHANNELS) {
    return PRG32_AUDIO_MOD_ERR_CHANNELS;
  }
  uint32_t pattern_size = (uint32_t)channels * MOD_CELL_SIZE * MOD_ROWS;
  uint32_t patterns_end = MOD_HEADER_SIZE + ((uint32_t)highest + 1u) * pattern_size;
  if (patterns_end > size) {
    return PRG32_AUDIO_MOD_ERR_TRUNCATED;
  }

  /* Samples follow the patterns in order. A sample cut short by the end of
   * the file plays the bytes that are there. */
  uint32_t offset = patterns_end;
  for (uint32_t s = 0; s < PRG32_AUDIO_MOD_SAMPLES; ++s) {
    const uint8_t *h = mod + 20 + s * 30;
    uint32_t length = (uint32_t)be16(h + 22) * 2u;
    uint8_t finetune = h[24] & 0x0f;
    uint8_t volume = h[25] > 64 ? 64 : h[25];
    uint32_t loop_start = (uint32_t)be16(h + 26) * 2u;
    uint32_t loop_length = (uint32_t)be16(h + 28) * 2u;
    /* Up to 131070 bytes (a 16-bit word count x 2). Since increment 10 the
     * engine plays samples over 65535 frames, so no sample is refused and
     * PRG32_AUDIO_MOD_ERR_SAMPLE is no longer returned (finding 10). */
    uint32_t available = offset < size ? size - offset : 0;
    uint32_t played = length < available ? length : available;
    prg32_audio_sample_slot_t *slot = &M.samples[s];
    memset(slot, 0, sizeof(*slot));
    slot->data = mod + (offset < size ? offset : size);
    slot->signed8 = true;
    slot->desc.base_note = 60;
    if (loop_length > 2 && loop_start < played) {
      uint32_t loop_end = loop_start + loop_length;
      if (loop_end > played) {
        loop_end = played;
      }
      if (loop_end > loop_start) {
        slot->desc.flags = PRG32_AUDIO_SAMPLE_LOOP;
        slot->desc.loop_start = loop_start;
        slot->desc.loop_end = loop_end;
        played = loop_end; /* nothing after the loop is ever heard */
      }
    }
    slot->desc.length = played;
    slot->present = played > 0;
    /* EFx's region (increment 19): ProTracker's loop, one word without one,
     * cut at the bytes played. */
    prg32_audio_mod_funk_region_t *funk = &M.funk[s];
    funk->start = loop_start;
    funk->length = 0;
    funk->bitmap = PRG32_AUDIO_MOD_FUNK_NONE;
    if (loop_start < played) {
      uint32_t span = loop_length > 2u ? loop_length : 2u;
      funk->length = span < played - loop_start ? span : played - loop_start;
    }
    M.sample_volume[s] = volume;
    M.finetune[s] = signed_nibble(finetune);
    offset += length;
  }
  M.song_length = song_length;
  M.restart = mod[951] < song_length ? mod[951] : 0;
  M.pattern_count = (uint8_t)(highest + 1u);
  M.orders = mod + 952;
  M.patterns = mod + MOD_HEADER_SIZE;
  M.channels = channels;
  return 0;
}

int prg32_audio_mod_play(const uint8_t *mod, uint32_t size, uint8_t flags) {
  prg32_audio_lock();
  if (!mod || !g_prg32_audio.initialized || g_prg32_audio.max_voices < 4u) {
    prg32_audio_unlock();
    return PRG32_AUDIO_MOD_ERR_ARGS;
  }
  prg32_audio_mod_stop_locked();
  g_prg32_audio.tracker.active = false;
  memset(&M, 0, sizeof(M));
  int result = parse(mod, size);
  if (result != 0) {
    memset(&M, 0, sizeof(M));
    prg32_audio_unlock();
    return result;
  }
  M.data = mod;
  M.size = size;
  M.loop = (flags & PRG32_AUDIO_MOD_LOOP) != 0u;
  M.speed = 6;
  M.bpm = 125;
  for (uint8_t c = 0; c < M.channels; ++c) {
    M.ch[c].pan = default_pan(c);
  }
  M.active = true;
  /* Row 0 is read now: the song starts with the next frame the engine mixes,
   * as an immediate call does. */
  if (!read_row()) {
    /* The module changed between parse() and here: nothing plays. */
    memset(&M, 0, sizeof(M));
    prg32_audio_unlock();
    return PRG32_AUDIO_MOD_ERR_FORMAT;
  }
  update_voices();
  prg32_audio_unlock();
  return 0;
}

void prg32_audio_mod_stop(void) {
  prg32_audio_lock();
  prg32_audio_mod_stop_locked();
  prg32_audio_unlock();
}

uint32_t prg32_audio_mod_position(void) {
  prg32_audio_lock();
  uint32_t position = M.active ? ((uint32_t)M.order << 8) | M.row : PRG32_AUDIO_MOD_STOPPED;
  prg32_audio_unlock();
  return position;
}
