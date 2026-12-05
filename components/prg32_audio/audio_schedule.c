/* Scheduled cartridge calls (Phase D increment 7).
 *
 * A cartridge call such as prg32_audio_note() acts at the next piece of audio
 * the audio task mixes, so its timing depends on when the cartridge's frame
 * runs relative to the audio buffers (up to one buffer: 20 ms on QEMU, 5.8 ms
 * on the boards). The _at calls below put the call in a queue with an engine
 * millisecond instead. prg32_audio_render() stops at every millisecond
 * boundary while the queue is not empty, and runs the calls due there, so a
 * call for millisecond m acts from frame ceil(m x rate / 1000), the first frame
 * of that millisecond, on every target and at every buffer size: the same rule
 * as the tracker's events. Increment 13 adds channel volume and pan, bus
 * volume, and tempo calls. docs/software/audio_engine.md#scheduled-commands */
#include "audio_internal.h"

/* True when `due` is at or before `now`, on a clock that wraps: differences
 * of up to 2^31 ms (24.8 days) are read correctly. */
static bool due_by(uint32_t due, uint32_t now) {
  return (int32_t)(due - now) <= 0;
}

uint32_t prg32_audio_clock_ms(void) {
  prg32_audio_lock();
  uint32_t now = g_prg32_audio.clock_ms;
  prg32_audio_unlock();
  return now;
}

/* Queue one call. A call whose millisecond has already begun (at_ms at or
 * before prg32_audio_clock_ms()) is queued anyway and counted as late: it acts
 * at the next millisecond boundary. A full queue refuses the call. */
static int schedule(const prg32_audio_scheduled_t *call) {
  int result = -1;
  prg32_audio_lock();
  if (!g_prg32_audio.initialized) {
    prg32_audio_unlock();
    return -1;
  }
  if (g_prg32_audio.scheduled_count >= PRG32_AUDIO_SCHEDULE_SLOTS) {
    g_prg32_audio.loss[PRG32_AUDIO_LOSS_QUEUE_FULL]++;
  } else {
    for (uint32_t i = 0; i < PRG32_AUDIO_SCHEDULE_SLOTS; ++i) {
      prg32_audio_scheduled_t *slot = &g_prg32_audio.scheduled[i];
      if (!slot->used) {
        *slot = *call;
        slot->used = true;
        slot->order = g_prg32_audio.schedule_order++;
        g_prg32_audio.scheduled_count++;
        if (due_by(call->due_ms, g_prg32_audio.clock_ms)) {
          g_prg32_audio.loss[PRG32_AUDIO_LOSS_LATE]++;
        }
        result = 0;
        break;
      }
    }
  }
  prg32_audio_unlock();
  return result;
}

int prg32_audio_note_at(uint32_t at_ms, uint8_t channel, uint8_t instrument,
                        uint8_t note, uint8_t volume, uint32_t duration_ms) {
  prg32_audio_scheduled_t call = {
      .kind = PRG32_AUDIO_SCHEDULED_NOTE,
      .channel = channel,
      .instrument = instrument,
      .note = note,
      .volume = volume,
      .due_ms = at_ms,
      .duration_ms = duration_ms,
  };
  return schedule(&call);
}

int prg32_audio_note_off_at(uint32_t at_ms, uint8_t channel) {
  prg32_audio_scheduled_t call = {
      .kind = PRG32_AUDIO_SCHEDULED_NOTE_OFF,
      .channel = channel,
      .due_ms = at_ms,
  };
  return schedule(&call);
}

int prg32_audio_play_sample_at(uint32_t at_ms, uint16_t sample_id, uint8_t volume,
                               uint16_t pitch, int8_t pan) {
  prg32_audio_scheduled_t call = {
      .kind = PRG32_AUDIO_SCHEDULED_SAMPLE,
      .sample_id = sample_id,
      .volume = volume,
      .pitch = pitch,
      .pan = pan,
      .due_ms = at_ms,
  };
  return schedule(&call);
}

/* The mix and tempo calls (increment 13): the immediate calls, queued. */
int prg32_audio_set_channel_volume_at(uint32_t at_ms, uint8_t channel, uint8_t volume) {
  prg32_audio_scheduled_t call = {
      .kind = PRG32_AUDIO_SCHEDULED_CHANNEL_VOLUME,
      .channel = channel,
      .volume = volume,
      .due_ms = at_ms,
  };
  return schedule(&call);
}

int prg32_audio_set_channel_pan_at(uint32_t at_ms, uint8_t channel, int8_t pan) {
  prg32_audio_scheduled_t call = {
      .kind = PRG32_AUDIO_SCHEDULED_CHANNEL_PAN,
      .channel = channel,
      .pan = pan,
      .due_ms = at_ms,
  };
  return schedule(&call);
}

int prg32_audio_set_bus_volume_at(uint32_t at_ms, uint8_t bus, uint8_t volume) {
  prg32_audio_scheduled_t call = {
      .kind = PRG32_AUDIO_SCHEDULED_BUS_VOLUME,
      .bus = bus,
      .volume = volume,
      .due_ms = at_ms,
  };
  return schedule(&call);
}

int prg32_audio_set_tempo_at(uint32_t at_ms, uint16_t bpm) {
  prg32_audio_scheduled_t call = {
      .kind = PRG32_AUDIO_SCHEDULED_TEMPO,
      .bpm = bpm,
      .due_ms = at_ms,
  };
  return schedule(&call);
}

/* Take the earliest due call out of the queue: the smallest due time, then
 * the smallest queue order. Returns false when no call is due. */
static bool take_due(prg32_audio_scheduled_t *out) {
  bool found = false;
  prg32_audio_lock();
  uint32_t now = g_prg32_audio.clock_ms;
  prg32_audio_scheduled_t *best = NULL;
  for (uint32_t i = 0; i < PRG32_AUDIO_SCHEDULE_SLOTS; ++i) {
    prg32_audio_scheduled_t *slot = &g_prg32_audio.scheduled[i];
    if (!slot->used || !due_by(slot->due_ms, now)) {
      continue;
    }
    if (!best || (int32_t)(slot->due_ms - best->due_ms) < 0 ||
        (slot->due_ms == best->due_ms && (int32_t)(slot->order - best->order) < 0)) {
      best = slot;
    }
  }
  if (best) {
    *out = *best;
    best->used = false;
    g_prg32_audio.scheduled_count--;
    found = true;
  }
  prg32_audio_unlock();
  return found;
}

/* Each call runs as the immediate call would, outside the lock (those calls
 * take it themselves): a note plays on its channel's bus, a sample on the SFX
 * bus, and a missing instrument or sample counts as dropped; a volume, pan, or
 * tempo call does what the immediate call does, an out-of-range channel or bus
 * included (ignored). At most one
 * queue's worth of calls runs per boundary. */
void prg32_audio_schedule_run(void) {
  prg32_audio_scheduled_t call;
  for (uint32_t n = 0; n < PRG32_AUDIO_SCHEDULE_SLOTS && take_due(&call); ++n) {
    switch (call.kind) {
    case PRG32_AUDIO_SCHEDULED_NOTE:
      prg32_audio_note(call.channel, call.instrument, call.note, call.volume,
                       call.duration_ms);
      break;
    case PRG32_AUDIO_SCHEDULED_NOTE_OFF:
      prg32_audio_note_off(call.channel);
      break;
    case PRG32_AUDIO_SCHEDULED_SAMPLE:
      prg32_audio_play_sample_pan(call.sample_id, call.volume, call.pitch, call.pan);
      break;
    case PRG32_AUDIO_SCHEDULED_CHANNEL_VOLUME:
      prg32_audio_set_channel_volume(call.channel, call.volume);
      break;
    case PRG32_AUDIO_SCHEDULED_CHANNEL_PAN:
      prg32_audio_set_channel_pan(call.channel, call.pan);
      break;
    case PRG32_AUDIO_SCHEDULED_BUS_VOLUME:
      prg32_audio_set_bus_volume(call.bus, call.volume);
      break;
    case PRG32_AUDIO_SCHEDULED_TEMPO:
      /* The tracker stepped at this boundary before the queue ran, so the
       * new tempo times the ticks from the next millisecond on. */
      prg32_audio_set_tempo(call.bpm);
      break;
    default:
      break;
    }
  }
}
