#include "audio_internal.h"
#include <string.h>

_Static_assert(sizeof(prg32_sample_desc_t) == 20, "sample ABI changed");
_Static_assert(sizeof(prg32_instrument_desc_t) == 8, "instrument ABI changed");
_Static_assert(sizeof(prg32_audio_event_t) == 4, "event ABI changed");
_Static_assert(sizeof(prg32_audio_track_desc_t) == 8, "track ABI changed");
_Static_assert(sizeof(prg32_audio_block_header_t) == 40, "audio block ABI changed");

static int range_ok(size_t size, uint32_t offset, size_t bytes) {
    return offset <= size && bytes <= size - offset;
}

/* Bytes of sample data a descriptor needs: two per sample for PCM16. The
 * check against SIZE_MAX keeps a huge length from wrapping to a small size. */
static int sample_bytes_ok(size_t size, const prg32_sample_desc_t *desc) {
    size_t bytes = desc->length;
    if ((desc->flags & PRG32_AUDIO_SAMPLE_PCM16) != 0u) {
        if (bytes > SIZE_MAX / 2u) {
            return 0;
        }
        bytes *= 2u;
    }
    return range_ok(size, desc->offset, bytes);
}

/* The default instrument every cartridge starts with: sample 62, a 30-byte
 * looped sine-like wave, played by instruments 0 (PRG32_DEFAULT_INSTRUMENT_ID)
 * and 31. Moved here unchanged from audio.c so that the host golden vectors
 * (tests/golden/) exercise it.
 * TODO: This could be turned into a dynamically generated
 * PRG32_AUDIO_SYNTH_PULSE instead of being hard-saved. */
void prg32_audio_restore_defaults(void) {
    static const uint8_t default_wave[] = {
        128, 166, 202, 231, 250, 255, 246, 224, 192, 154, 114, 76,  44,  20,  6,
        0,   6,   20,  44,  76,  114, 154, 192, 224, 246, 255, 250, 231, 202, 166,
    };

    prg32_audio_register_sample(62, default_wave, sizeof(default_wave), 60,
                                PRG32_AUDIO_SAMPLE_LOOP, 0, sizeof(default_wave));

    prg32_instrument_desc_t default_inst = {
        .sample_id = 62,
        .default_volume = 150,
        .default_pan = PRG32_AUDIO_PAN_CENTER,
        .sustain = 255,
    };
    prg32_audio_register_instrument(PRG32_DEFAULT_INSTRUMENT_ID, &default_inst);
    prg32_audio_register_instrument(31, &default_inst);
}

/* `samples` holds `length` samples: `length` bytes, or 2 x `length` bytes
 * with PRG32_AUDIO_SAMPLE_PCM16 in `flags`. */
int prg32_audio_register_sample(uint16_t sample_id,
                                const uint8_t *samples,
                                uint32_t length,
                                uint16_t base_note,
                                uint8_t flags,
                                uint32_t loop_start,
                                uint32_t loop_end) {
    if (sample_id >= PRG32_AUDIO_MAX_SAMPLES || !samples || length == 0) {
        return -1;
    }
    if ((flags & PRG32_AUDIO_SAMPLE_LOOP) != 0u) {
        if (loop_end <= loop_start || loop_end > length) {
            return -1;
        }
    }
    prg32_audio_lock();
    prg32_audio_sample_slot_t *slot = &g_prg32_audio.samples[sample_id];
    memset(slot, 0, sizeof(*slot));
    slot->data = samples;
    slot->desc.offset = 0;
    slot->desc.length = length;
    slot->desc.loop_start = loop_start;
    slot->desc.loop_end = loop_end;
    slot->desc.base_note = base_note ? base_note : 60;
    slot->desc.flags = flags;
    slot->present = true;
    prg32_audio_unlock();
    return 0;
}

/* Sample lifetime (increment 14). The mixer reads a sample's slot at every
 * frame, under the lock, so once this returns no voice plays the sample and
 * no later frame reads its memory: the cartridge may reuse it. A MOD voice
 * plays the module's own samples, never the table's, and a synth voice none,
 * so neither is stopped. Notes of instruments that use the sample, and
 * scheduled calls that play it, are dropped from now on and counted. */
int prg32_audio_release_sample(uint16_t sample_id) {
    if (sample_id >= PRG32_AUDIO_MAX_SAMPLES) {
        return -1;
    }
    int stopped = 0;
    prg32_audio_lock();
    for (uint8_t i = 0; i < CONFIG_PRG32_AUDIO_MAX_VOICES; ++i) {
        prg32_audio_voice_t *voice = &g_prg32_audio.voices[i];
        if (voice->active && !voice->synth && !voice->mod_sample &&
            voice->sample_id == sample_id) {
            voice->active = false;
            stopped++;
        }
    }
    memset(&g_prg32_audio.samples[sample_id], 0, sizeof(g_prg32_audio.samples[sample_id]));
    prg32_audio_unlock();
    return stopped;
}

int prg32_audio_register_instrument(uint16_t instrument_id,
                                    const prg32_instrument_desc_t *instrument) {
    if (instrument_id >= PRG32_AUDIO_MAX_INSTRUMENTS || !instrument ||
        (!PRG32_AUDIO_IS_SYNTH_ID(instrument->sample_id) &&
         instrument->sample_id >= PRG32_AUDIO_MAX_SAMPLES)) {
        return -1;
    }
    prg32_audio_lock();
    g_prg32_audio.instruments[instrument_id].desc = *instrument;
    g_prg32_audio.instruments[instrument_id].present = true;
    prg32_audio_unlock();
    return 0;
}

int prg32_audio_register_track(uint16_t track_id,
                               const prg32_audio_event_t *events,
                               uint32_t event_count) {
    if (track_id >= PRG32_AUDIO_MAX_TRACKS || !events || event_count == 0) {
        return -1;
    }
    prg32_audio_lock();
    g_prg32_audio.tracks[track_id].events = events;
    g_prg32_audio.tracks[track_id].event_count = event_count;
    g_prg32_audio.tracks[track_id].present = true;
    prg32_audio_unlock();
    return 0;
}

/* Power-on bus settings (Phase D increment 6): every bus at unity, every
 * channel on the SFX bus, no lost voices, no voice reserves (increment 8). Here, beside the per-cartridge reset
 * that calls it, so that this file still builds on its own
 * (tests/test_prg32_audio_block.py); prg32_audio_engine_reset calls it too. */
void prg32_audio_reset_buses_locked(void) {
    for (uint8_t b = 0; b < PRG32_AUDIO_BUS_COUNT; ++b) {
        g_prg32_audio.bus_volume[b] = 255;
    }
    for (uint8_t i = 0; i < CONFIG_PRG32_AUDIO_MAX_VOICES; ++i) {
        g_prg32_audio.channel_bus[i] = PRG32_AUDIO_BUS_SFX;
    }
    for (uint8_t k = 0; k < PRG32_AUDIO_LOSS_KINDS; ++k) {
        g_prg32_audio.loss[k] = 0;
    }
    for (uint8_t b = 0; b < PRG32_AUDIO_BUS_COUNT; ++b) {
        g_prg32_audio.reserve[b] = 0;
    }
    /* The shared channel mix (increment 13), and an SFX mix at its power-on
     * values for when a cartridge chooses the per-bus mode. */
    g_prg32_audio.mix_mode = PRG32_AUDIO_MIX_SHARED;
    for (uint8_t i = 0; i < CONFIG_PRG32_AUDIO_MAX_VOICES; ++i) {
        g_prg32_audio.sfx_channel_volume[i] = 255;
        g_prg32_audio.sfx_channel_pan[i] = PRG32_AUDIO_PAN_CENTER;
    }
}

/* A cartridge starts with a silent mixer at full channel volume and centre pan,
 * as after power-on: whatever played before (the setup menu, another cartridge)
 * must not change how its notes sound. A started voice records its volume as the
 * channel volume, and tracker notes use the channel volume. Bus volumes,
 * channel buses, and loss counters start again too, so the counters a
 * cartridge reads are its own, and the channel mix is shared again
 * (increment 13). Calls a cartridge scheduled are forgotten
 * (increment 7), and a playing MOD stops (increment 9). */
static void reset_playback_locked(void) {
    for (uint8_t i = 0; i < CONFIG_PRG32_AUDIO_MAX_VOICES; ++i) {
        g_prg32_audio.voices[i].active = false;
        g_prg32_audio.channel_volume[i] = 255;
        g_prg32_audio.channel_pan[i] = PRG32_AUDIO_PAN_CENTER;
    }
    g_prg32_audio.tracker.active = false;
    prg32_audio_mod_stop_locked();
    prg32_audio_reset_buses_locked();
    prg32_audio_schedule_clear_locked();
}

void prg32_audio_clear_assets(void) {
    prg32_audio_lock();
    reset_playback_locked();
    memset(g_prg32_audio.samples, 0, sizeof(g_prg32_audio.samples));
    memset(g_prg32_audio.instruments, 0, sizeof(g_prg32_audio.instruments));
    memset(g_prg32_audio.tracks, 0, sizeof(g_prg32_audio.tracks));
    g_prg32_audio.tracker.active = false;
    prg32_audio_unlock();
    prg32_audio_restore_defaults();
}

int prg32_audio_load_block(const void *block, size_t block_size) {
    if (!block || block_size < sizeof(prg32_audio_block_header_t)) {
        return -1;
    }
    const uint8_t *base = (const uint8_t *)block;
    const prg32_audio_block_header_t *header =
        (const prg32_audio_block_header_t *)block;

    if (memcmp(header->magic, PRG32_AUDIO_BLOCK_MAGIC, 4) != 0 ||
        header->version != PRG32_AUDIO_BLOCK_VERSION ||
        header->header_size < sizeof(*header) ||
        header->block_size > block_size ||
        header->sample_count > PRG32_AUDIO_MAX_SAMPLES ||
        header->instrument_count > PRG32_AUDIO_MAX_INSTRUMENTS ||
        header->track_count > PRG32_AUDIO_MAX_TRACKS) {
        return -1;
    }

    size_t sample_bytes = (size_t)header->sample_count * sizeof(prg32_sample_desc_t);
    size_t instrument_bytes =
        (size_t)header->instrument_count * sizeof(prg32_instrument_desc_t);
    size_t track_bytes =
        (size_t)header->track_count * sizeof(prg32_audio_track_desc_t);

    if (!range_ok(header->block_size, header->samples_offset, sample_bytes) ||
        !range_ok(header->block_size, header->instruments_offset, instrument_bytes) ||
        !range_ok(header->block_size, header->tracks_offset, track_bytes) ||
        header->data_offset > header->block_size ||
        header->events_offset > header->block_size ||
        header->events_offset > header->data_offset) {
        /* The event section ends where the sample data starts, so its
         * capacity below is data_offset - events_offset. Requiring
         * events_offset <= data_offset keeps that unsigned subtraction from
         * wrapping into a huge capacity that lets a track's event_offset
         * point outside the block. */
        return -1;
    }

    const prg32_sample_desc_t *samples =
        (const prg32_sample_desc_t *)(base + header->samples_offset);
    const prg32_instrument_desc_t *instruments =
        (const prg32_instrument_desc_t *)(base + header->instruments_offset);
    const prg32_audio_track_desc_t *tracks =
        (const prg32_audio_track_desc_t *)(base + header->tracks_offset);
    const prg32_audio_event_t *events =
        (const prg32_audio_event_t *)(base + header->events_offset);
    const uint8_t *sample_data = base + header->data_offset;
    size_t sample_data_size = header->block_size - header->data_offset;

    prg32_audio_lock();
    reset_playback_locked();
    memset(g_prg32_audio.samples, 0, sizeof(g_prg32_audio.samples));
    memset(g_prg32_audio.instruments, 0, sizeof(g_prg32_audio.instruments));
    memset(g_prg32_audio.tracks, 0, sizeof(g_prg32_audio.tracks));
    prg32_audio_unlock();
    prg32_audio_restore_defaults();
    prg32_audio_lock();

    for (uint16_t i = 0; i < header->sample_count; ++i) {
        const prg32_sample_desc_t *desc = &samples[i];
        if (!sample_bytes_ok(sample_data_size, desc)) {
            prg32_audio_unlock();
            prg32_audio_clear_assets();
            return -1;
        }
        g_prg32_audio.samples[i].desc = *desc;
        g_prg32_audio.samples[i].data = sample_data + desc->offset;
        g_prg32_audio.samples[i].present = desc->length > 0;
    }

    for (uint16_t i = 0; i < header->instrument_count; ++i) {
        g_prg32_audio.instruments[i].desc = instruments[i];
        g_prg32_audio.instruments[i].present = true;
    }

    size_t event_capacity =
        (header->data_offset - header->events_offset) / sizeof(prg32_audio_event_t);
    for (uint16_t i = 0; i < header->track_count; ++i) {
        if (tracks[i].event_offset > event_capacity ||
            tracks[i].event_count > event_capacity - tracks[i].event_offset) {
            prg32_audio_unlock();
            prg32_audio_clear_assets();
            return -1;
        }
        g_prg32_audio.tracks[i].events = events + tracks[i].event_offset;
        g_prg32_audio.tracks[i].event_count = tracks[i].event_count;
        g_prg32_audio.tracks[i].present = tracks[i].event_count > 0;
    }
    prg32_audio_unlock();
    return 0;
}
