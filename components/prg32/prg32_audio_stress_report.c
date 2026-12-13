#include "prg32_heap.h"
#include "prg32_audio_stress_report.h"

#include "prg32.h"
#include "prg32_audio_stats.h"
#include "prg32_audio_stress.h"

#include "cJSON.h"
#include "esp_system.h"
#include "sdkconfig.h"

#include <stdbool.h>

const char *prg32_audio_stress_report_start(uint32_t seconds) {
    if (seconds == 0u) {
        seconds = PRG32_AUDIO_STRESS_DEFAULT_SECONDS;
    }
    if (prg32_cart_is_loaded()) {
        return "a cartridge is running: stop it before the audio stress test";
    }
    switch (prg32_audio_stress_start(seconds)) {
    case PRG32_AUDIO_STRESS_OK:
        return NULL;
    case PRG32_AUDIO_STRESS_ERR_NOT_READY:
        return "audio is not initialized";
    case PRG32_AUDIO_STRESS_ERR_BUSY:
        return "an audio stress run or the audio self-test is active";
    case PRG32_AUDIO_STRESS_ERR_SECONDS:
        return "seconds must be 1 to 600";
    default:
        return "out of memory";
    }
}

void prg32_audio_stress_report_stop(void) {
    prg32_audio_stress_stop();
}

static const char *state_name(prg32_audio_stress_state_t state) {
    switch (state) {
    case PRG32_AUDIO_STRESS_RUNNING:
        return "running";
    case PRG32_AUDIO_STRESS_DONE:
        return "done";
    case PRG32_AUDIO_STRESS_STOPPED:
        return "stopped";
    case PRG32_AUDIO_STRESS_ABORTED:
        return "aborted";
    case PRG32_AUDIO_STRESS_FAILED:
        return "failed";
    default:
        return "idle";
    }
}

/* Counters are differences over the run, modulo 2^32 like the engine's own. */
static void add_delta(cJSON *root, const char *name, uint32_t now, uint32_t before) {
    cJSON_AddNumberToObject(root, name, (double)(uint32_t)(now - before));
}

char *prg32_audio_stress_report_json(void) {
    prg32_audio_stress_status_t s;
    prg32_audio_stress_get(&s);
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        return NULL;
    }
    const prg32_audio_stats_t *b = &s.before;
    const prg32_audio_stats_t *n = &s.now;
    const uint32_t output_rate = n->output_rate ? n->output_rate : 1u;
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddStringToObject(root, "state", state_name(s.state));
    cJSON_AddNumberToObject(root, "run", s.run);
    cJSON_AddNumberToObject(root, "seconds", s.seconds);
    cJSON_AddNumberToObject(root, "elapsed_us", s.elapsed_us);
    cJSON_AddStringToObject(root, "target", CONFIG_IDF_TARGET);
#if CONFIG_PRG32_DISPLAY_QEMU_RGB
    /* No I2S on QEMU: no underrun counter, no buffer timing, no DMA queue. */
    cJSON_AddBoolToObject(root, "qemu", true);
#else
    cJSON_AddBoolToObject(root, "qemu", false);
#endif
    cJSON_AddNumberToObject(root, "voices", n->voices);
    cJSON_AddNumberToObject(root, "engine_rate", PRG32_AUDIO_ENGINE_RATE);
    cJSON_AddNumberToObject(root, "output_rate", n->output_rate);
    cJSON_AddNumberToObject(root, "buffer_us",
                            (double)((uint64_t)s.buffer_frames * 1000000u / output_rate));
    cJSON_AddNumberToObject(root, "queue_us",
                            (double)((uint64_t)s.buffer_frames * s.queue_buffers *
                                     1000000u / output_rate));
    cJSON_AddNumberToObject(root, "tick_ms", PRG32_AUDIO_STRESS_TICK_MS);
    cJSON_AddNumberToObject(root, "ticks", s.ticks);
    cJSON_AddNumberToObject(root, "calls", s.calls);
    cJSON_AddNumberToObject(root, "frames", (double)(n->engine_frames - b->engine_frames));
    add_delta(root, "underruns", n->underruns, b->underruns);
    add_delta(root, "render_us", n->render_us, b->render_us);
    cJSON_AddNumberToObject(root, "render_max_us", s.render_window_max_us);
    cJSON_AddNumberToObject(root, "stack_free", s.audio_stack_free);
    cJSON_AddNumberToObject(root, "driver_stack_free", s.driver_stack_free);
    cJSON_AddNumberToObject(root, "heap_before", s.heap_before);
    cJSON_AddNumberToObject(root, "heap_after", s.heap_after);
    cJSON_AddNumberToObject(root, "heap_min", s.heap_min);
    /* Free heap as this reply is made: a host that loaded the board reads it
     * again once its own requests have ended, so that a request still in
     * flight at the end of the run does not look like a leak. */
    cJSON_AddNumberToObject(root, "heap_now", (double)prg32_heap_free());
    cJSON_AddNumberToObject(root, "mod_restarts", s.mod_restarts);
    add_delta(root, "stolen", n->voices_stolen, b->voices_stolen);
    add_delta(root, "overridden", n->voices_overridden, b->voices_overridden);
    add_delta(root, "dropped", n->notes_dropped, b->notes_dropped);
    add_delta(root, "sched_late", n->scheduled_late, b->scheduled_late);
    add_delta(root, "sched_refused", n->scheduled_refused, b->scheduled_refused);
    add_delta(root, "reserve_refused", n->reserve_refused, b->reserve_refused);
    add_delta(root, "stale", n->stale_handles, b->stale_handles);
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json;
}
