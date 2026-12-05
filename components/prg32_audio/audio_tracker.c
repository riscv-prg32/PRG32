#include "audio_internal.h"

/* Upper bound on events executed by one tracker step without waiting. */
#define PRG32_AUDIO_TRACKER_MAX_EVENTS_PER_STEP 256u

/* Set to 1 to print every tracker event and every 60th step, for debugging a
 * track. Leave it at 0: the steps run in the audio task with the audio lock
 * held, and a console write waits up to 50 ms whenever the USB host is slow to
 * read. On ESP32-C6 that starves the 23 ms I2S DMA queue (the speaker buzzes)
 * and makes the cartridge's audio calls wait for the lock (frames slow down). */
#ifndef PRG32_AUDIO_TRACKER_TRACE
#define PRG32_AUDIO_TRACKER_TRACE 0
#endif

static uint32_t tick_ms(void) {
  uint16_t bpm = g_prg32_audio.tracker.tempo_bpm;
  if (bpm == 0) {
    bpm = 120;
  }
  return 60000u / ((uint32_t)bpm * 4u);
}

static void execute_event(const prg32_audio_event_t *event) {
  switch (event->command) {
  case PRG32_AUDIO_CMD_NOTE_ON: {
    uint8_t channel = event->arg0 % PRG32_AUDIO_TRACKER_CHANNELS;
    // printf("TRACKER NOTE ON: channel=%u, instrument=%u, note=%u\n", channel,
    // event->arg0, event->arg1);
    prg32_audio_note_on_bus(channel, channel, event->arg1,
                            prg32_audio_mix_volume(PRG32_AUDIO_BUS_MUSIC)[channel],
                            PRG32_AUDIO_BUS_MUSIC);
    break;
  }
  case PRG32_AUDIO_CMD_NOTE_OFF:
    if (event->arg0 < PRG32_AUDIO_TRACKER_CHANNELS) {
      prg32_audio_note_off_bus(event->arg0, PRG32_AUDIO_BUS_MUSIC);
    }
    break;
  case PRG32_AUDIO_CMD_SET_VOLUME:
    if (event->arg0 < PRG32_AUDIO_TRACKER_CHANNELS) {
      /* The music bus's mix (increment 13): the same as the cartridge's in
       * the shared mix mode, its own in the per-bus mode. */
      prg32_audio_set_channel_volume_bus(event->arg0, event->arg1,
                                         PRG32_AUDIO_BUS_MUSIC);
    }
    break;
  case PRG32_AUDIO_CMD_SET_PAN:
    if (event->arg0 < PRG32_AUDIO_TRACKER_CHANNELS) {
      prg32_audio_set_channel_pan_bus(event->arg0, (int8_t)event->arg1,
                                      PRG32_AUDIO_BUS_MUSIC);
    }
    break;
  case PRG32_AUDIO_CMD_SET_TEMPO:
    prg32_audio_set_tempo(event->arg0 ? event->arg0 : 120);
    break;
  case PRG32_AUDIO_CMD_PLAY_SAMPLE:
    prg32_audio_play_sample_bus(event->arg0, event->arg1, PRG32_AUDIO_PITCH_BASE,
                                PRG32_AUDIO_PAN_CENTER, PRG32_AUDIO_BUS_MUSIC);
    break;
  default:
    break;
  }
}

void prg32_audio_play_track(uint16_t track_id) {
  if (track_id >= PRG32_AUDIO_MAX_TRACKS) {
    printf("PLAY_TRACK FAILED: track_id %u out of bounds\n", track_id);
    return;
  }
  if (!g_prg32_audio.tracks[track_id].present) {
    printf("PLAY_TRACK FAILED: track_id %u not present!\n", track_id);
    return;
  }
  printf("PLAY_TRACK SUCCESS: Starting track %u\n", track_id);
  prg32_audio_lock();
  /* One song at a time: a track replaces a playing MOD (increment 9). */
  prg32_audio_mod_stop_locked();
  g_prg32_audio.tracker.active = true;
  g_prg32_audio.tracker.track_id = track_id;
  g_prg32_audio.tracker.event_index = 0;
  g_prg32_audio.tracker.tick_accum = 0;
  g_prg32_audio.tracker.next_delta = 0;
  prg32_audio_unlock();
}

void prg32_audio_stop_track(void) {
  prg32_audio_lock();
  g_prg32_audio.tracker.active = false;
  prg32_audio_unlock();
}

void prg32_audio_set_tempo(uint16_t bpm) {
  if (bpm < 30) {
    bpm = 30;
  }
  if (bpm > 300) {
    bpm = 300;
  }
  prg32_audio_lock();
  g_prg32_audio.tracker.tempo_bpm = bpm;
  prg32_audio_unlock();
}

void prg32_audio_tracker_step(uint32_t elapsed_ms) {
  if (!g_prg32_audio.tracker.active || elapsed_ms == 0) {
    return;
  }

  prg32_audio_lock();
  prg32_audio_tracker_state_t *tracker = &g_prg32_audio.tracker;
  if (tracker->track_id >= PRG32_AUDIO_MAX_TRACKS ||
      !g_prg32_audio.tracks[tracker->track_id].present) {
    tracker->active = false;
    prg32_audio_unlock();
    return;
  }
  prg32_audio_track_slot_t *track = &g_prg32_audio.tracks[tracker->track_id];
  tracker->tick_accum += elapsed_ms;

#if PRG32_AUDIO_TRACKER_TRACE
  static int log_div = 0;
  if (++log_div % 60 == 0) {
    printf("TRACKER TICK: active=%d accum=%lu next_delta=%lu index=%lu\n",
           tracker->active, (unsigned long)tracker->tick_accum,
           (unsigned long)tracker->next_delta,
           (unsigned long)tracker->event_index);
  }
#endif

  /* Only waiting consumes ticks.  While next_delta is zero, events are
   * fetched and executed in the same tick, so delta-0 NOTE_ONs form a chord.
   * The per-step cap stops a malformed track (for example a delta-0 JUMP to
   * itself) from spinning forever; remaining events resume on the next step. */
  uint32_t events_this_step = 0;
  while (tracker->active) {
    if (tracker->next_delta > 0) {
      /* Recomputed per tick so SET_TEMPO takes effect immediately. */
      uint32_t ms_per_tick = tick_ms();
      if (tracker->tick_accum < ms_per_tick) {
        break;
      }
      tracker->tick_accum -= ms_per_tick;
      tracker->next_delta--;
      continue;
    }
    if (events_this_step >= PRG32_AUDIO_TRACKER_MAX_EVENTS_PER_STEP) {
      break;
    }
    events_this_step++;
    if (tracker->event_index >= track->event_count) {
      tracker->active = false;
      printf("TRACKER STOPPED: END OF TRACK\n");
      break;
    }

    prg32_audio_event_t event = track->events[tracker->event_index++];
    tracker->next_delta = event.delta_ticks;

#if PRG32_AUDIO_TRACKER_TRACE
    printf("TRACKER EVENT: idx=%lu delta=%u cmd=%u arg0=%u arg1=%u\n",
           (unsigned long)(tracker->event_index - 1), event.delta_ticks,
           event.command, event.arg0, event.arg1);
#endif
    if (event.command == PRG32_AUDIO_CMD_JUMP) {
      uint32_t target = ((uint32_t)event.arg1 << 8) | event.arg0;
      if (target < track->event_count) {
        tracker->event_index = target;
      } else {
        tracker->active = false;
      }
    } else if (event.command == PRG32_AUDIO_CMD_END) {
      tracker->active = false;
    } else {
      prg32_audio_unlock();
      execute_event(&event);
      prg32_audio_lock();
    }
  }
  prg32_audio_unlock();
}
