#include "prg32_audio_selftest_report.h"

#include "prg32.h"
#include "prg32_audio_selftest.h"
#include "prg32_audio_stats.h"
#include "prg32_audio_stress.h"

#include "cJSON.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Let the idle task run every this many PRG32_AUDIO_SELFTEST_FRAMES buffers,
 * so that the task watchdog does not fire during a run of several seconds.
 * The engine waits meanwhile; nothing else can touch it. */
#define SELFTEST_YIELD_BUFFERS 16u

typedef struct {
    char file[48];      /* golden file name: audio_<name>_<mode>.pcm */
    char sha256[65];    /* lowercase hex */
    uint32_t bytes;
    uint32_t render_us;
} selftest_output_t;

/* One run: what the sink collects, then what the pages list. */
typedef struct {
    selftest_output_t outputs[PRG32_AUDIO_SELFTEST_OUTPUTS];
    unsigned count;
    uint32_t run;           /* 1 for the first run since boot, then 2, ... */
    uint32_t render_us;     /* the whole run */
    uint32_t stack_free;    /* least stack the calling task had left */
    mbedtls_sha256_context sha;
    int64_t started_us;
    unsigned buffers;
} selftest_result_t;

/* The kept result, and the lock that keeps a run and a page apart (the HTTP
 * server and the device protocol run in different tasks). */
static selftest_result_t *s_result;
static uint32_t s_runs;
static SemaphoreHandle_t s_report_lock;

static void report_begin(void *ctx, const char *name, prg32_audio_mode_t mode) {
    selftest_result_t *r = ctx;
    if (r->count >= PRG32_AUDIO_SELFTEST_OUTPUTS) {
        return;
    }
    selftest_output_t *out = &r->outputs[r->count];
    snprintf(out->file, sizeof(out->file), "audio_%s_%s.pcm", name,
             mode == PRG32_AUDIO_MODE_STEREO ? "stereo" : "mono");
    out->bytes = 0;
    mbedtls_sha256_init(&r->sha);
    mbedtls_sha256_starts(&r->sha, 0);
    r->started_us = esp_timer_get_time();
}

/* The golden files store each sample as little-endian int16, the byte order
 * of every PRG32 target (RISC-V), so the buffer is hashed as it is. */
static void report_pcm(void *ctx, const int16_t *samples, size_t count) {
    selftest_result_t *r = ctx;
    if (r->count >= PRG32_AUDIO_SELFTEST_OUTPUTS) {
        return;
    }
    size_t bytes = count * sizeof(int16_t);
    mbedtls_sha256_update(&r->sha, (const unsigned char *)samples, bytes);
    r->outputs[r->count].bytes += (uint32_t)bytes;
    if (++r->buffers % SELFTEST_YIELD_BUFFERS == 0u) {
        vTaskDelay(1);
    }
}

static void report_end(void *ctx) {
    selftest_result_t *r = ctx;
    if (r->count >= PRG32_AUDIO_SELFTEST_OUTPUTS) {
        return;
    }
    selftest_output_t *out = &r->outputs[r->count];
    unsigned char digest[32];
    mbedtls_sha256_finish(&r->sha, digest);
    mbedtls_sha256_free(&r->sha);
    for (unsigned i = 0; i < sizeof(digest); ++i) {
        snprintf(&out->sha256[i * 2u], 3, "%02x", digest[i]);
    }
    out->render_us = (uint32_t)(esp_timer_get_time() - r->started_us);
    r->count++;
}

static bool report_lock(void) {
    if (!s_report_lock) {
        /* Created by the first caller; the HTTP server and the protocol task
         * start long after boot, one at a time. */
        s_report_lock = xSemaphoreCreateMutex();
    }
    return s_report_lock && xSemaphoreTake(s_report_lock, portMAX_DELAY) == pdTRUE;
}

static void report_unlock(void) {
    xSemaphoreGive(s_report_lock);
}

char *prg32_audio_selftest_report_error(const char *message) {
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        return NULL;
    }
    cJSON_AddBoolToObject(root, "ok", false);
    cJSON_AddStringToObject(root, "error", message);
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json;
}

static const char *run_error(int rc) {
    switch (rc) {
    case PRG32_AUDIO_SELFTEST_ERR_NOT_READY:
        return "audio is not initialized";
    case PRG32_AUDIO_SELFTEST_ERR_MEMORY:
        return "out of memory";
    case PRG32_AUDIO_SELFTEST_ERR_BUSY:
        return "the audio task did not pause";
    case PRG32_AUDIO_SELFTEST_ERR_DATA:
        return "the self-test data is missing";
    case PRG32_AUDIO_SELFTEST_ERR_CHECK:
        return "an engine call in the self-test returned an unexpected result";
    default:
        return "the self-test did not render every output";
    }
}

const char *prg32_audio_selftest_report_run(void) {
    if (prg32_cart_is_loaded()) {
        return "a cartridge is running: stop it before the audio self-test";
    }
    if (prg32_audio_stress_running()) {
        return "an audio stress run is active: stop it before the audio self-test";
    }
    selftest_result_t *r = calloc(1, sizeof(*r));
    if (!r) {
        return "out of memory";
    }
    if (!report_lock()) {
        free(r);
        return "out of memory";
    }
    const prg32_audio_selftest_sink_t sink = {
        r, report_begin, report_pcm, report_end, NULL,
    };
    int64_t started = esp_timer_get_time();
    int rc = prg32_audio_selftest_run(&sink);
    r->render_us = (uint32_t)(esp_timer_get_time() - started);
    /* The run happens on the caller's stack (HTTP server or device protocol
     * task): the least it had left since it started, in bytes. */
    r->stack_free = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
    const char *error = NULL;
    if (rc != PRG32_AUDIO_SELFTEST_OK || r->count != PRG32_AUDIO_SELFTEST_OUTPUTS) {
        error = run_error(rc);
        free(r);
    } else {
        r->run = ++s_runs;
        free(s_result);
        s_result = r;
    }
    report_unlock();
    return error;
}

static cJSON *output_json(const selftest_output_t *out) {
    cJSON *item = cJSON_CreateObject();
    if (item) {
        cJSON_AddStringToObject(item, "file", out->file);
        cJSON_AddNumberToObject(item, "bytes", out->bytes);
        cJSON_AddStringToObject(item, "sha256", out->sha256);
        cJSON_AddNumberToObject(item, "render_us", out->render_us);
    }
    return item;
}

/* The reply's length, as cJSON_PrintUnformatted() would write it. */
static size_t json_length(const cJSON *root) {
    char *text = cJSON_PrintUnformatted(root);
    size_t size = text ? strlen(text) : SIZE_MAX;
    cJSON_free(text);
    return size;
}

char *prg32_audio_selftest_report_page(unsigned start, size_t max_bytes) {
    if (!report_lock()) {
        return NULL;
    }
    const selftest_result_t *r = s_result;
    char *json = NULL;
    if (!r) {
        json = prg32_audio_selftest_report_error("no audio self-test result");
    } else if (start >= r->count) {
        json = prg32_audio_selftest_report_error("invalid audio self-test request");
    } else {
        cJSON *root = cJSON_CreateObject();
        cJSON *outputs = root ? cJSON_AddArrayToObject(root, "outputs") : NULL;
        if (outputs) {
            cJSON_AddBoolToObject(root, "ok", true);
            cJSON_AddNumberToObject(root, "run", r->run);
            cJSON_AddStringToObject(root, "target", CONFIG_IDF_TARGET);
            cJSON_AddNumberToObject(root, "engine_rate", PRG32_AUDIO_ENGINE_RATE);
            cJSON_AddNumberToObject(root, "voices", PRG32_AUDIO_SELFTEST_VOICES);
            cJSON_AddNumberToObject(root, "master_volume", PRG32_AUDIO_SELFTEST_MASTER_VOLUME);
            cJSON_AddNumberToObject(root, "buffer_frames", PRG32_AUDIO_SELFTEST_FRAMES);
            cJSON_AddNumberToObject(root, "count", r->count);
            cJSON_AddNumberToObject(root, "render_us", r->render_us);
            cJSON_AddNumberToObject(root, "stack_free", r->stack_free);
            /* Add outputs while the reply, with room for "next", stays within
             * max_bytes; at least one, so that every page moves on. */
            unsigned next = start;
            while (next < r->count) {
                cJSON *item = output_json(&r->outputs[next]);
                if (!item) {
                    break;
                }
                cJSON_AddItemToArray(outputs, item);
                if (max_bytes != 0u && next > start &&
                    json_length(root) + sizeof(",\"next\":12") > max_bytes) {
                    cJSON_Delete(cJSON_DetachItemFromArray(outputs, cJSON_GetArraySize(outputs) - 1));
                    break;
                }
                ++next;
            }
            if (next < r->count) {
                cJSON_AddNumberToObject(root, "next", next);
            }
            json = cJSON_PrintUnformatted(root);
        }
        cJSON_Delete(root);
        if (!json) {
            json = prg32_audio_selftest_report_error("out of memory");
        }
    }
    report_unlock();
    return json;
}
