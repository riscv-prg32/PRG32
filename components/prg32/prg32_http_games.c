#include "prg32_heap.h"
#include "prg32.h"
#include "prg32_config.h"
#include "prg32_audio_stats.h"
#include "prg32_audio_selftest_report.h"
#include "prg32_audio_stress_report.h"
#include "prg32_key_request.h"
#include "prg32_port.h"
#include "prg32_save_host.h"
#include "prg32_sd.h"

#if PRG32_WIFI_ENABLE

#include "cJSON.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_vfs.h"

#ifdef CONFIG_HEAP_TASK_TRACKING
typedef struct {
    const char *name;
    int32_t diff_bytes;
} prg32_boot_checkpoint_t;
extern size_t prg32_system_get_boot_checkpoints(prg32_boot_checkpoint_t **out_checkpoints);
#include "esp_heap_task_info.h"
#endif
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void prg32_http_register_score_handlers(httpd_handle_t server);

static const char *TAG = "prg32_wifi";
static httpd_handle_t server;

/* POST /api/games streams the cartridge to flash through this buffer. */
#define PRG32_HTTP_UPLOAD_CHUNK_BYTES 4096u
enum {
    BMP_HEADER_SIZE = 54,
    BMP_DIB_SIZE = 40,
    BMP_BPP = 24,
    BMP_ROW_SIZE = ((PRG32_LCD_W * 3 + 3) & ~3),
    BMP_IMAGE_SIZE = BMP_ROW_SIZE * PRG32_LCD_H,
    BMP_FILE_SIZE = BMP_HEADER_SIZE + BMP_IMAGE_SIZE,
    SCREENSHOT_ROWS = 1,
};
/* Row buffers of one screenshot, on the heap only while it is sent: a game
 * has their 1,600 bytes the rest of the time. */
typedef struct {
    uint16_t rgb[PRG32_LCD_W * SCREENSHOT_ROWS];
    uint8_t band[BMP_ROW_SIZE * SCREENSHOT_ROWS];
} screenshot_rows_t;

static void add_json_u32(cJSON *obj, const char *name, uint32_t value) {
    cJSON_AddNumberToObject(obj, name, (double)value);
}

static esp_err_t send_api_index(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req,
                       "{\"ok\":true,"
                       "\"service\":\"PRG32\","
                       "\"endpoints\":["
                       "{\"method\":\"GET\",\"path\":\"/api\",\"available\":true},"
                       "{\"method\":\"GET\",\"path\":\"/api/\",\"available\":true},"
                       "{\"method\":\"GET\",\"path\":\"/api/runtime\",\"available\":true},"
                       "{\"method\":\"GET\",\"path\":\"/api/games\",\"available\":true},"
                       "{\"method\":\"POST\",\"path\":\"/api/games\",\"available\":"
#if PRG32_GAME_UPLOAD_ENABLE
                       "true"
#else
                       "false"
#endif
                       "},"
                       "{\"method\":\"POST\",\"path\":\"/api/games/select\",\"available\":true},"
                       "{\"method\":\"GET\",\"path\":\"/api/screenshot.bmp\",\"available\":true},"
                       "{\"method\":\"GET\",\"path\":\"/api/performance.json\",\"available\":true},"
                       "{\"method\":\"GET\",\"path\":\"/api/scores\",\"available\":"
#if PRG32_WIFI_SCORES_ENABLE
                       "true"
#else
                       "false"
#endif
                       "},"
                       "{\"method\":\"POST\",\"path\":\"/api/scores\",\"available\":"
#if PRG32_WIFI_SCORES_ENABLE
                       "true"
#else
                       "false"
#endif
                       "},"
                       "{\"method\":\"GET\",\"path\":\"/api/memory\",\"available\":true},"
                       "{\"method\":\"POST\",\"path\":\"/api/audio/selftest\",\"available\":true},"
                       "{\"method\":\"POST\",\"path\":\"/api/audio/stress\",\"available\":true},"
                       "{\"method\":\"GET\",\"path\":\"/api/audio/stress\",\"available\":true},"
                       "{\"method\":\"POST\",\"path\":\"/api/key\",\"available\":true},"
                       "{\"method\":\"POST\",\"path\":\"/api/type\",\"available\":true},"
                       "{\"method\":\"GET\",\"path\":\"/api/saves\",\"available\":true},"
                       "{\"method\":\"GET\",\"path\":\"/api/saves/export\",\"available\":true},"
                       "{\"method\":\"POST\",\"path\":\"/api/saves/import\",\"available\":true},"
                       "{\"method\":\"POST\",\"path\":\"/api/saves/delete\",\"available\":true},"
                       "{\"method\":\"GET\",\"path\":\"/api/input/latency\",\"available\":true},"
                       "{\"method\":\"GET\",\"path\":\"/api/sd\",\"available\":"
#if CONFIG_PRG32_SD_CARD
                       "true"
#else
                       "false"
#endif
                       "},"
                       "{\"method\":\"POST\",\"path\":\"/api/sd\",\"available\":"
#if CONFIG_PRG32_SD_CARD
                       "true"
#else
                       "false"
#endif
                       "}"
                       "]}");
    return ESP_OK;
}

static esp_err_t send_runtime(httpd_req_t *req) {
    /* 1536 since increment 11's CPU fields: with every number at its widest
     * the reply exceeded 1280 bytes (the HTTP task has an 8 KB stack). */
    char json[1536];
    prg32_cart_info_t info;
    prg32_audio_stats_t audio;
    prg32_audio_get_stats(&audio);
    bool have_cart = prg32_cart_get_info(&info) == 0;
    bool qemu =
#if CONFIG_PRG32_DISPLAY_QEMU_RGB
        true;
#else
        false;
#endif

    int written = snprintf(json,
                           sizeof(json),
                           "{"
                           "\"name\":\"PRG32\","
                           "\"firmware_version\":\"%s\","
                           "\"cart_magic\":\"%s\","
                           "\"cart_abi_major\":%u,"
                           "\"cart_abi_minor\":%u,"
                           "\"cart_abi_hash\":%lu,"
                           "\"cart_abi_features\":%lu,"
                           "\"cart_load_addr\":%lu,"
                           "\"cart_max_size\":%lu,"
                           "\"cart_ram_size\":%lu,"
                           "\"cart_loaded\":%s,"
                           "\"qemu\":%s,"
                           "\"uptime_ms\":%lu,"
                           "\"reset_reason\":\"%s\","
                           "\"heap_free\":%lu,"
                           "\"heap_min\":%lu,"
                           "\"psram_size\":%lu,"
                           "\"psram_free\":%lu,"
                           "\"cart\":{"
                           "\"name\":\"%s\","
                           "\"loaded\":%s,"
                           "\"stored\":%s,"
                           "\"code_size\":%lu,"
                           "\"mem_size\":%lu,"
                           "\"audio_size\":%lu,"
                           "\"audio\":%s,"
                           "\"generation\":%lu"
                           "},"
                           "\"diag\":{"
                           "\"frame_count\":%lu,"
                           "\"input_state\":%lu"
                           "},"
                           "\"audio\":{"
                           "\"running\":%s,"
                           "\"engine_rate\":%lu,"
                           "\"output_rate\":%lu,"
                           "\"engine_frames\":%llu,"
                           "\"output_buffers\":%lu,"
                           "\"underruns\":%lu,"
                           "\"voices_stolen\":%lu,"
                           "\"voices_overridden\":%lu,"
                           "\"notes_dropped\":%lu,"
                           "\"scheduled_late\":%lu,"
                           "\"scheduled_refused\":%lu,"
                           "\"voices\":%lu,"
                           "\"reserve_refused\":%lu,"
                           "\"mod_position\":%ld,"
                           "\"render_us\":%lu,"
                           "\"render_max_us\":%lu,"
                           "\"task_core\":%ld,"
                           "\"mix_mode\":%lu,"
                           "\"stale_handles\":%lu,"
                           "\"output_gap_max_us\":%lu,"
                           "\"output_starved\":%lu,"
                           "\"output_starved_us\":%lu"
                           "}"
                           "}",
                           PRG32_FIRMWARE_VERSION,
                           PRG32_CART_MAGIC,
                           (unsigned)PRG32_CART_ABI_MAJOR,
                           (unsigned)PRG32_CART_ABI_MINOR,
                           (unsigned long)PRG32_ABI_HASH,
                           (unsigned long)prg32_abi_table.provided_features,
                           (unsigned long)(uint32_t)prg32_cart_load_addr(),
                           (unsigned long)(uint32_t)PRG32_CART_MAX_SIZE,
                           (unsigned long)(uint32_t)prg32_cart_ram_size(),
                           have_cart && info.loaded ? "true" : "false",
                           qemu ? "true" : "false",
                           (unsigned long)(esp_timer_get_time() / 1000),
                           prg32_port_reset_reason(),
                           (unsigned long)prg32_heap_free(),
                           (unsigned long)prg32_heap_min_free(),
                           (unsigned long)prg32_port_psram_size(),
                           (unsigned long)prg32_port_psram_free(),
                           have_cart ? info.name : "",
                           have_cart && info.loaded ? "true" : "false",
                           have_cart && info.stored ? "true" : "false",
                           (unsigned long)(have_cart ? info.code_size : 0),
                           (unsigned long)(have_cart ? info.mem_size : 0),
                           (unsigned long)(have_cart ? info.audio_size : 0),
                           have_cart && info.audio ? "true" : "false",
                           (unsigned long)(have_cart ? info.generation : 0),
                           (unsigned long)prg32_diag_frame_count(),
                           (unsigned long)prg32_diag_input_state(),
                           audio.running ? "true" : "false",
                           (unsigned long)audio.engine_rate,
                           (unsigned long)audio.output_rate,
                           (unsigned long long)audio.engine_frames,
                           (unsigned long)audio.output_buffers,
                           (unsigned long)audio.underruns,
                           (unsigned long)audio.voices_stolen,
                           (unsigned long)audio.voices_overridden,
                           (unsigned long)audio.notes_dropped,
                           (unsigned long)audio.scheduled_late,
                           (unsigned long)audio.scheduled_refused,
                           (unsigned long)audio.voices,
                           (unsigned long)audio.reserve_refused,
                           (long)audio.mod_position,
                           (unsigned long)audio.render_us,
                           (unsigned long)audio.render_max_us,
                           (long)audio.task_core,
                           (unsigned long)audio.mix_mode,
                           (unsigned long)audio.stale_handles,
                           (unsigned long)audio.output_gap_max_us,
                           (unsigned long)audio.output_starved,
                           (unsigned long)audio.output_starved_us);
    if (written < 0 || (size_t)written >= sizeof(json)) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "runtime json too large");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json);
}

/* POST /api/audio/selftest (Phase D increment 15): the engine renders the
 * golden self-test scenarios and the reply lists each output's SHA-256, for
 * `prg32 ... audio-selftest` to compare with tests/golden/vectors.json
 * (docs/software/audio_engine.md#board-pcm-self-test). Refused while a
 * cartridge runs; takes seconds, with the console silent meanwhile. */
static esp_err_t post_audio_selftest(httpd_req_t *req) {
    const char *error = prg32_audio_selftest_report_run();
    char *json = error ? prg32_audio_selftest_report_error(error)
                       : prg32_audio_selftest_report_page(0, 0);
    if (!json) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_ERR_NO_MEM;
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json);
    free(json);
    return ESP_OK;
}

static esp_err_t send_json_reply(httpd_req_t *req, char *json) {
    if (!json) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_ERR_NO_MEM;
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json);
    free(json);
    return ESP_OK;
}

/* GET /api/input/latency (Phase E increment 4): USB HID input timing since
 * boot, histograms with their non-empty buckets; `prg32 esp32p4
 * input-latency` subtracts two readings
 * (docs/hardware/usb_keyboard_mouse.md#input-latency). {"usb_hid":false}
 * on targets without USB HID. */
static esp_err_t get_input_latency(httpd_req_t *req) {
    return send_json_reply(req, prg32_usb_hid_latency_json());
}

/* POST /api/audio/stress (Phase D increment 17): {"seconds":n} starts the
 * audio stress test for n seconds (1 to 600; an empty body: 60) and returns
 * at once, {"stop":true} stops it early. GET /api/audio/stress reports the
 * current or last run; `prg32 ... audio-stress` polls it and checks the
 * numbers against its limits (docs/software/audio_engine.md#board-stress-test).
 * Refused while a cartridge runs. */
static esp_err_t post_audio_stress(httpd_req_t *req) {
    char body[96];
    int length = 0;
    if (req->content_len >= sizeof(body)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "audio stress request too long");
        return ESP_FAIL;
    }
    while (length < (int)req->content_len) {
        int n = httpd_req_recv(req, body + length, req->content_len - (size_t)length);
        if (n <= 0) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "audio stress request not received");
            return ESP_FAIL;
        }
        length += n;
    }
    body[length] = '\0';
    uint32_t seconds = 0;
    bool stop = false;
    if (length > 0) {
        cJSON *request = cJSON_Parse(body);
        if (!request) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid audio stress request");
            return ESP_FAIL;
        }
        const cJSON *value = cJSON_GetObjectItemCaseSensitive(request, "seconds");
        if (cJSON_IsNumber(value) && value->valuedouble >= 1.0 &&
            value->valuedouble <= 4294967295.0) {
            seconds = (uint32_t)value->valuedouble;
        } else if (value) {
            cJSON_Delete(request);
            return send_json_reply(req, prg32_audio_selftest_report_error(
                                            "seconds must be 1 to 600"));
        }
        stop = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(request, "stop"));
        cJSON_Delete(request);
    }
    if (stop) {
        prg32_audio_stress_report_stop();
    } else {
        const char *error = prg32_audio_stress_report_start(seconds);
        if (error) {
            return send_json_reply(req, prg32_audio_selftest_report_error(error));
        }
    }
    return send_json_reply(req, prg32_audio_stress_report_json());
}

static esp_err_t get_audio_stress(httpd_req_t *req) {
    return send_json_reply(req, prg32_audio_stress_report_json());
}

/* POST /api/key (Phase D increment 18): press or release controller keys, as
 * the device protocol's KEY message does, for a host that reaches the device
 * only over the network (the soak test, `prg32 ... soak`). The same JSON and
 * the same errors (prg32_key_request.c):
 * {"action":"press","keys":["UP","A"],"hold_ms":200}. The reply lists the
 * remote keys still down; a refused request is HTTP 400 with its error text
 * (docs/software/api.md#controller-keys). The httpd_err_code_t names give
 * the real status: a bare number such as 400 is not one of them, and the
 * server then answers 500, as the older handlers here still do. */
static esp_err_t post_key(httpd_req_t *req) {
    char body[192];
    int length = 0;
    if (req->content_len >= sizeof(body)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "key request too long");
        return ESP_FAIL;
    }
    while (length < (int)req->content_len) {
        int n = httpd_req_recv(req, body + length, req->content_len - (size_t)length);
        if (n <= 0) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "key request not received");
            return ESP_FAIL;
        }
        length += n;
    }
    body[length] = '\0';
    char reason[32];
    const char *error = prg32_key_request_apply(body, (size_t)length, reason, sizeof(reason));
    if (error) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, error);
        return ESP_FAIL;
    }
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddBoolToObject(root, "ok", true);
    prg32_key_request_add_active(root);
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_ERR_NO_MEM;
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json);
    cJSON_free(json);
    return ESP_OK;
}

/* POST /api/type (Phase E increment 9): text for prg32_read_key(), as the
 * device protocol's TYPE message types it, for a host that reaches the device
 * only over the network (the browser client, the Cartridge Store,
 * `prg32 ... type --url`). The same JSON, rules, and errors
 * (prg32_key_request.c): {"text":"hello\n"}, 1 to 32 characters, typed whole
 * or refused with no key added. The reply is {"ok":true,"typed":n,
 * "pending":m}; a refused request is HTTP 400 with its error text, so a host
 * that reads "typed keys not read yet" can send it again later
 * (docs/software/api.md#typed-text). Every character may arrive as a six-byte
 * \u escape, so the body holds 32 of them and the braces. */
#define TYPE_BODY_MAX (PRG32_TYPE_MAX_CHARS * 6u + 32u)

static esp_err_t post_type(httpd_req_t *req) {
    char body[TYPE_BODY_MAX];
    int length = 0;
    if (req->content_len >= sizeof(body)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "type request too long");
        return ESP_FAIL;
    }
    while (length < (int)req->content_len) {
        int n = httpd_req_recv(req, body + length, req->content_len - (size_t)length);
        if (n <= 0) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "type request not received");
            return ESP_FAIL;
        }
        length += n;
    }
    body[length] = '\0';
    char reason[32];
    unsigned typed = 0;
    unsigned pending = 0;
    const char *error = prg32_type_request_apply(body, (size_t)length, reason, sizeof(reason),
                                                 &typed, &pending);
    if (error) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, error);
        return ESP_FAIL;
    }
    char json[64];
    snprintf(json, sizeof(json), "{\"ok\":true,\"typed\":%u,\"pending\":%u}", typed, pending);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json);
    return ESP_OK;
}

/* Saves over HTTP (Phase E increment 10), for a host that reaches the device
 * only over the network: the input trace (`prg32 ... input-trace --url`)
 * reads its cartridge's save with them. The query names one save as the
 * device protocol's save messages do: ?app=<application identity>&slot=<0-8>,
 * the identity percent-encoded (name:Pong, org.example.game). See
 * docs/software/api.md#saves. */

/* Decode %XX escapes and '+' in place; false on a malformed escape. */
static bool percent_decode(char *text) {
    char *out = text;
    for (const char *in = text; *in; ++in) {
        if (*in == '+') {
            *out++ = ' ';
        } else if (*in == '%') {
            int value = 0;
            for (int i = 1; i <= 2; ++i) {
                char c = in[i];
                int digit = (c >= '0' && c <= '9') ? c - '0'
                          : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                          : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
                if (digit < 0) {
                    return false;
                }
                value = value * 16 + digit;
            }
            if (value == 0) {
                return false;
            }
            *out++ = (char)value;
            in += 2;
        } else {
            *out++ = *in;
        }
    }
    *out = '\0';
    return true;
}

/* The save a request names: app (decoded, at most PRG32_SAVE_APP_ID_SIZE - 1
 * characters) and slot. False when either is missing or malformed. */
static bool save_query(httpd_req_t *req, char *app, size_t app_size, uint32_t *slot) {
    char query[3u * PRG32_SAVE_APP_ID_SIZE + 32u];
    char value[12];
    char encoded[3u * PRG32_SAVE_APP_ID_SIZE];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "app", encoded, sizeof(encoded)) != ESP_OK ||
        httpd_query_key_value(query, "slot", value, sizeof(value)) != ESP_OK ||
        !percent_decode(encoded) || encoded[0] == '\0' || strlen(encoded) >= app_size) {
        return false;
    }
    char *end = NULL;
    unsigned long number = strtoul(value, &end, 10);
    if (value[0] == '\0' || *end != '\0' || number >= PRG32_SAVE_SLOT_COUNT) {
        return false;
    }
    strcpy(app, encoded);
    *slot = (uint32_t)number;
    return true;
}

static esp_err_t send_save_error(httpd_req_t *req, int rc) {
    if (rc == PRG32_SAVE_ERR_NOT_FOUND) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "save not found");
    } else if (rc == PRG32_SAVE_ERR_INVALID) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid save request");
    } else {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "save storage error");
    }
    return ESP_FAIL;
}

/* Read a whole container into a new buffer; *changed when the save was
 * rewritten while it was read. */
static uint8_t *read_save(const char *app, uint32_t slot, uint32_t *size, bool *changed, int *rc) {
    prg32_save_entry_t first;
    uint8_t header[PRG32_SAVE_HEADER_SIZE];
    *changed = false;
    *rc = prg32_save_host_export(app, slot, 0, header, sizeof(header), &first);
    if (*rc < 0) {
        return NULL;
    }
    uint32_t total = PRG32_SAVE_HEADER_SIZE + first.size;
    uint8_t *data = prg32_port_malloc_large(total);
    if (!data) {
        *rc = PRG32_SAVE_ERR_IO;
        return NULL;
    }
    uint32_t offset = 0;
    while (offset < total) {
        prg32_save_entry_t entry;
        *rc = prg32_save_host_export(app, slot, offset, data + offset, total - offset, &entry);
        if (*rc <= 0 || entry.sequence != first.sequence || entry.size != first.size) {
            *changed = *rc >= 0;
            free(data);
            return NULL;
        }
        offset += (uint32_t)*rc;
    }
    *size = total;
    return data;
}

/* GET /api/saves/export?app=&slot=: the save as one .prg32sav container,
 * as `prg32 ... save-export` writes it. */
static esp_err_t get_save_export(httpd_req_t *req) {
    char app[PRG32_SAVE_APP_ID_SIZE];
    uint32_t slot = 0;
    if (!save_query(req, app, sizeof(app), &slot)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid save request");
        return ESP_FAIL;
    }
    uint32_t size = 0;
    bool changed = false;
    int rc = 0;
    uint8_t *data = NULL;
    /* A save rewritten during the read (a cartridge saving every frame) is
     * read once more; a second change is reported. */
    for (int attempt = 0; attempt < 2 && !data; ++attempt) {
        data = read_save(app, slot, &size, &changed, &rc);
        if (!data && !changed) {
            break;
        }
    }
    if (!data) {
        if (changed) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "save changed during export");
            return ESP_FAIL;
        }
        return send_save_error(req, rc);
    }
    httpd_resp_set_type(req, "application/octet-stream");
    esp_err_t err = httpd_resp_send(req, (const char *)data, (ssize_t)size);
    free(data);
    return err;
}

/* One save as JSON, the fields of the device protocol's SAVE_LIST entries.
 * The identity is printable ASCII (the store refuses anything else); '"' and
 * '\\' are escaped. */
static void save_entry_json(char *out, size_t size, const prg32_save_entry_t *e) {
    char app[2u * PRG32_SAVE_APP_ID_SIZE];
    size_t n = 0;
    for (const char *p = e->app_id; *p && n + 2u < sizeof(app); ++p) {
        if (*p == '"' || *p == '\\') {
            app[n++] = '\\';
        }
        app[n++] = *p;
    }
    app[n] = '\0';
    snprintf(out, size,
             "{\"app\":\"%s\",\"slot\":%lu,\"size\":%lu,\"schema\":%lu,"
             "\"sequence\":%lu,\"timestamp\":%lu}",
             app, (unsigned long)e->slot, (unsigned long)e->size,
             (unsigned long)e->schema, (unsigned long)e->sequence,
             (unsigned long)e->timestamp);
}

/* GET /api/saves (Phase F increment 3): every save, the usage, the limits,
 * and the store counters, as the device protocol's SAVE_LIST reports them
 * (docs/software/api.md#saves). Sent in chunks: up to 64 saves. */
static esp_err_t get_saves(httpd_req_t *req) {
    prg32_save_usage_t usage;
    prg32_save_stats_t st;
    int rc = prg32_save_host_usage(&usage);
    if (rc == 0) {
        rc = prg32_save_host_stats(&st);
    }
    if (rc != 0) {
        return send_save_error(req, rc);
    }
    char line[768];   /* the first chunk, every number at its widest */
    httpd_resp_set_type(req, "application/json");
    snprintf(line, sizeof(line),
             "{\"ok\":true,\"count\":%lu,\"capacity\":%lu,\"used\":%lu,\"slots\":%u,"
             "\"max_size\":%u,\"app_quota\":%u,"
             "\"store\":{\"bank\":%lu,\"generation\":%lu,\"bank_size\":%lu,\"bank_end\":%lu,"
             "\"dirty\":%s,\"mounts\":%lu,\"mount_us\":%lu,\"formats\":%lu,"
             "\"appends\":%lu,\"append_last_us\":%lu,\"append_max_us\":%lu,"
             "\"compactions\":%lu,\"compact_last_us\":%lu,\"compact_max_us\":%lu,"
             "\"erase_last_us\":%lu,\"erase_max_us\":%lu,\"copied_last\":%lu,"
             "\"failures\":%lu,\"skipped\":%lu,\"busy\":%lu,\"full_deletes\":%lu},\"saves\":[",
             (unsigned long)usage.count, (unsigned long)usage.capacity,
             (unsigned long)usage.used, (unsigned)PRG32_SAVE_SLOT_COUNT,
             (unsigned)PRG32_SAVE_MAX_SIZE, (unsigned)PRG32_SAVE_APP_QUOTA,
             (unsigned long)st.bank, (unsigned long)st.generation,
             (unsigned long)st.bank_size, (unsigned long)st.bank_end,
             st.dirty ? "true" : "false", (unsigned long)st.mounts,
             (unsigned long)st.mount_us, (unsigned long)st.formats,
             (unsigned long)st.appends, (unsigned long)st.append_last_us,
             (unsigned long)st.append_max_us, (unsigned long)st.compactions,
             (unsigned long)st.compact_last_us, (unsigned long)st.compact_max_us,
             (unsigned long)st.erase_last_us, (unsigned long)st.erase_max_us,
             (unsigned long)st.copied_last, (unsigned long)st.failures,
             (unsigned long)st.skipped, (unsigned long)st.busy,
             (unsigned long)st.full_deletes);
    if (httpd_resp_sendstr_chunk(req, line) != ESP_OK) {
        return ESP_FAIL;
    }
    for (uint32_t index = 0; index < usage.count; ++index) {
        prg32_save_entry_t entry;
        if (prg32_save_host_entry(index, &entry) != 0) {
            break;   /* a save was deleted meanwhile: the list ends here */
        }
        line[0] = index ? ',' : ' ';
        save_entry_json(line + 1, sizeof(line) - 1u, &entry);
        if (httpd_resp_sendstr_chunk(req, line) != ESP_OK) {
            return ESP_FAIL;
        }
    }
    if (httpd_resp_sendstr_chunk(req, "]}") != ESP_OK) {
        return ESP_FAIL;
    }
    return httpd_resp_sendstr_chunk(req, NULL);
}

/* POST /api/saves/import (Phase F increment 3): the body is one whole
 * .prg32sav container, stored as the device protocol's SAVE_IMPORT stores it:
 * validated whole in RAM before any flash operation, then the quota, room,
 * and magic-last commit of a cartridge's write
 * (docs/software/save_abi.md#export-and-import). The reply names the stored
 * save; a refusal says why. */
static esp_err_t post_save_import(httpd_req_t *req) {
    size_t total = req->content_len;
    if (total < PRG32_SAVE_HEADER_SIZE || total > PRG32_SAVE_HEADER_SIZE + PRG32_SAVE_MAX_SIZE) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "save container size out of range");
        return ESP_FAIL;
    }
    uint8_t *data = prg32_port_malloc_large(total);
    if (!data) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_FAIL;
    }
    size_t length = 0;
    while (length < total) {
        int n = httpd_req_recv(req, (char *)data + length, total - length);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (n <= 0) {
            free(data);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "save container not received");
            return ESP_FAIL;
        }
        length += (size_t)n;
    }
    prg32_save_entry_t stored;
    const char *reason = NULL;
    int rc = prg32_save_host_import(data, (uint32_t)total, &stored, &reason);
    free(data);
    if (rc == PRG32_SAVE_ERR_INVALID) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, reason ? reason : "invalid save container");
        return ESP_FAIL;
    }
    if (rc == PRG32_SAVE_ERR_QUOTA) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "save quota exceeded");
        return ESP_FAIL;
    }
    if (rc == PRG32_SAVE_ERR_FULL) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "save storage full");
        return ESP_FAIL;
    }
    if (rc != 0) {
        return send_save_error(req, rc);
    }
    char json[320];
    char entry[288];
    save_entry_json(entry, sizeof(entry), &stored);
    snprintf(json, sizeof(json), "{\"ok\":true,\"saved\":%s}", entry);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json);
    return ESP_OK;
}

/* POST /api/saves/delete?app=&slot=: {"ok":true,"deleted":true|false}. */
static esp_err_t post_save_delete(httpd_req_t *req) {
    char app[PRG32_SAVE_APP_ID_SIZE];
    uint32_t slot = 0;
    if (!save_query(req, app, sizeof(app), &slot)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid save request");
        return ESP_FAIL;
    }
    int rc = prg32_save_host_delete(app, slot);
    if (rc < 0) {
        return send_save_error(req, rc);
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, rc > 0 ? "{\"ok\":true,\"deleted\":true}" : "{\"ok\":true,\"deleted\":false}");
    return ESP_OK;
}

static esp_err_t get_memory(httpd_req_t *req) {
    prg32_memory_stats_t stats;
    prg32_memory_get_stats(&stats);
    
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_ERR_NO_MEM;
    }
    
    add_json_u32(root, "static_bss_bytes", stats.static_bss_bytes);
    add_json_u32(root, "static_data_bytes", stats.static_data_bytes);
    add_json_u32(root, "heap_total_bytes", stats.heap_total_bytes);
    add_json_u32(root, "heap_free_bytes", stats.heap_free_bytes);
    add_json_u32(root, "heap_allocated_bytes", stats.heap_allocated_bytes);
    add_json_u32(root, "heap_largest_free_block", stats.heap_largest_free_block);

#ifdef CONFIG_HEAP_TASK_TRACKING
    heap_task_info_params_t info_params = {0};
    info_params.caps[0] = MALLOC_CAP_8BIT;
    info_params.mask[0] = MALLOC_CAP_8BIT;
    
    size_t num_totals = 0;
    size_t max_totals = 32; // Limit to 32 tasks
    heap_task_totals_t *totals = heap_caps_malloc(sizeof(heap_task_totals_t) * max_totals, MALLOC_CAP_8BIT);
    
    if (totals) {
        info_params.totals = totals;
        info_params.num_totals = &num_totals;
        info_params.max_totals = max_totals;
        
        heap_caps_get_per_task_info(&info_params);
        
        cJSON *tasks = cJSON_CreateArray();
        if (tasks) {
            for (size_t i = 0; i < num_totals; i++) {
                cJSON *task_obj = cJSON_CreateObject();
                if (task_obj) {
                    const char *task_name = totals[i].task ? pcTaskGetName(totals[i].task) : "Unknown";
                    cJSON_AddStringToObject(task_obj, "name", task_name);
                    add_json_u32(task_obj, "allocated_bytes", totals[i].size[0]);
                    cJSON_AddItemToArray(tasks, task_obj);
                }
            }
            cJSON_AddItemToObject(root, "tasks", tasks);
        }
        heap_caps_free(totals);

        prg32_boot_checkpoint_t *checkpoints = NULL;
        size_t count = prg32_system_get_boot_checkpoints(&checkpoints);
        if (count > 0 && checkpoints != NULL) {
            cJSON *cps = cJSON_CreateArray();
            if (cps) {
                for (size_t i = 0; i < count; i++) {
                    cJSON *cp_obj = cJSON_CreateObject();
                    if (cp_obj) {
                        cJSON_AddStringToObject(cp_obj, "name", checkpoints[i].name);
                        cJSON_AddNumberToObject(cp_obj, "bytes", checkpoints[i].diff_bytes);
                        cJSON_AddItemToArray(cps, cp_obj);
                    }
                }
                cJSON_AddItemToObject(root, "checkpoints", cps);
            }
        }
    }
#endif



    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    if (!json) {
        httpd_resp_sendstr(req, "{}");
        return ESP_OK;
    }
    httpd_resp_sendstr(req, json);
    cJSON_free(json);
    return ESP_OK;
}

static esp_err_t get_games(httpd_req_t *req) {
    cJSON *root = cJSON_CreateArray();
    if (!root) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_ERR_NO_MEM;
    }
    for (uint8_t slot = 0; slot < PRG32_CART_SLOT_COUNT; ++slot) {
        prg32_cart_info_t info;
        prg32_cart_get_slot_info(slot, &info);
        cJSON *cart = cJSON_CreateObject();
        if (!cart) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
            return ESP_ERR_NO_MEM;
        }
        cJSON_AddStringToObject(cart, "slot", info.slot_name);
        cJSON_AddStringToObject(cart, "name", info.name);
        cJSON_AddBoolToObject(cart, "loaded", info.loaded != 0);
        cJSON_AddBoolToObject(cart, "stored", info.stored != 0);
        add_json_u32(cart, "code_size", info.code_size);
        add_json_u32(cart, "mem_size", info.mem_size);
        add_json_u32(cart, "audio_size", info.audio_size);
        cJSON_AddBoolToObject(cart, "audio", info.audio != 0);
        add_json_u32(cart, "generation", info.generation);
        cJSON_AddItemToArray(root, cart);
    }

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    if (!json) {
        httpd_resp_sendstr(req, "[]");
        return ESP_OK;
    }
    httpd_resp_sendstr(req, json);
    cJSON_free(json);
    return ESP_OK;
}

static int request_slot(httpd_req_t *req, uint8_t *slot_out) {
    if (!slot_out) {
        return -1;
    }
    *slot_out = 0;
    char query[48];
    char value[12];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "slot", value, sizeof(value)) == ESP_OK) {
        for (uint8_t slot = 0; slot < PRG32_CART_SLOT_COUNT; ++slot) {
            prg32_cart_info_t info;
            prg32_cart_get_slot_info(slot, &info);
            if (strcmp(value, info.slot_name) == 0) {
                *slot_out = slot;
                return 0;
            }
        }
        return -1;
    }
    return 0;
}

static void put_le16(uint8_t *dst, uint16_t value) {
    dst[0] = (uint8_t)value;
    dst[1] = (uint8_t)(value >> 8);
}

static void put_le32(uint8_t *dst, uint32_t value) {
    dst[0] = (uint8_t)value;
    dst[1] = (uint8_t)(value >> 8);
    dst[2] = (uint8_t)(value >> 16);
    dst[3] = (uint8_t)(value >> 24);
}

static void rgb565_to_bgr888(uint16_t color, uint8_t *bgr) {
    uint8_t r5 = (uint8_t)((color >> 11) & 0x1f);
    uint8_t g6 = (uint8_t)((color >> 5) & 0x3f);
    uint8_t b5 = (uint8_t)(color & 0x1f);
    bgr[0] = (uint8_t)((b5 << 3) | (b5 >> 2));
    bgr[1] = (uint8_t)((g6 << 2) | (g6 >> 4));
    bgr[2] = (uint8_t)((r5 << 3) | (r5 >> 2));
}

/* Send a whole buffer: one call per screenshot row, which the network stack
 * splits into segments itself. Until 2026-12-13 this sent 64 bytes per call,
 * about 3,600 calls per screenshot, each one a hand-off to the lwIP task; on
 * the single-core ESP32-C6 that cost left the main loop about 2 frames/s
 * under back-to-back screenshots (docs/software/audio_engine.md#screenshot-load-on-the-esp32-c6). */
static esp_err_t screenshot_send_all(httpd_req_t *req, int sock, const void *data, size_t length) {
    const uint8_t *bytes = (const uint8_t *)data;
    while (length > 0) {
        int sent = httpd_socket_send(req->handle, sock, (const char *)bytes, length, 0);
        if (sent <= 0) {
            return ESP_FAIL;
        }
        bytes += sent;
        length -= (size_t)sent;
    }
    return ESP_OK;
}

static esp_err_t get_screenshot_bmp(httpd_req_t *req) {
    uint8_t header[BMP_HEADER_SIZE] = {0};
    esp_err_t err;

    header[0] = 'B';
    header[1] = 'M';
    put_le32(&header[2], BMP_FILE_SIZE);
    put_le32(&header[10], BMP_HEADER_SIZE);
    put_le32(&header[14], BMP_DIB_SIZE);
    put_le32(&header[18], PRG32_LCD_W);
    put_le32(&header[22], PRG32_LCD_H);
    put_le16(&header[26], 1);
    put_le16(&header[28], BMP_BPP);
    put_le32(&header[34], BMP_IMAGE_SIZE);
    put_le32(&header[38], 2835);
    put_le32(&header[42], 2835);

    int sock = httpd_req_to_sockfd(req);
    if (sock < 0) {
        return ESP_FAIL;
    }

    uint8_t first_packet[256];
    int http_header_len = snprintf((char *)first_packet,
                                   sizeof(first_packet) - BMP_HEADER_SIZE,
                                   "HTTP/1.1 200 OK\r\n"
                                   "Content-Type: image/bmp\r\n"
                                   "Content-Length: %u\r\n"
                                   "Content-Disposition: inline; filename=\"screenshot.bmp\"\r\n"
                                   "Cache-Control: no-store\r\n"
                                   "Connection: close\r\n"
                                   "\r\n",
                                   (unsigned)BMP_FILE_SIZE);
    if (http_header_len < 0 ||
        (size_t)http_header_len >= sizeof(first_packet) - BMP_HEADER_SIZE) {
        return ESP_FAIL;
    }
    memcpy(&first_packet[http_header_len], header, BMP_HEADER_SIZE);

    screenshot_rows_t *row_buffers = malloc(sizeof(*row_buffers));
    if (!row_buffers) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    }
    uint16_t *rgb = row_buffers->rgb;
    uint8_t *band = row_buffers->band;

    err = screenshot_send_all(req, sock, first_packet, (size_t)http_header_len + BMP_HEADER_SIZE);
    if (err != ESP_OK) {
        goto out;
    }
    for (int y = PRG32_LCD_H - 1; y >= 0;) {
        int first_y = y - SCREENSHOT_ROWS + 1;
        if (first_y < 0) {
            first_y = 0;
        }
        int rows = y - first_y + 1;

        for (int snap_y = first_y; snap_y <= y; ++snap_y) {
            uint16_t *dst = &rgb[(snap_y - first_y) * PRG32_LCD_W];
            if (prg32_gfx_snapshot_row_rgb565(snap_y, dst, PRG32_LCD_W) < 0) {
                err = ESP_FAIL;
                goto out;
            }
        }

        for (int row_index = rows - 1; row_index >= 0; --row_index) {
            const uint16_t *src = &rgb[row_index * PRG32_LCD_W];
            uint8_t *dst = &band[(rows - 1 - row_index) * BMP_ROW_SIZE];
            for (int x = 0; x < PRG32_LCD_W; ++x) {
                rgb565_to_bgr888(src[x], &dst[x * 3]);
            }
        }
        err = screenshot_send_all(req, sock, band, (size_t)rows * BMP_ROW_SIZE);
        if (err != ESP_OK) {
            goto out;
        }
        y = first_y - 1;
    }

out:
    free(row_buffers);
    return err;
}

typedef struct {
    httpd_req_t *req;
    char data[1024];
    size_t used;
} performance_http_stream_t;

static int performance_http_flush(performance_http_stream_t *stream) {
    if (!stream || !stream->req || stream->used == 0) {
        return 0;
    }
    esp_err_t err = httpd_resp_send_chunk(stream->req, stream->data, stream->used);
    stream->used = 0;
    return err == ESP_OK ? 0 : -1;
}

static int performance_http_writer(const char *chunk, void *ctx) {
    performance_http_stream_t *stream = (performance_http_stream_t *)ctx;
    if (!stream || !chunk) {
        return -1;
    }

    const char *p = chunk;
    size_t remaining = strlen(chunk);
    while (remaining > 0) {
        size_t space = sizeof(stream->data) - stream->used;
        if (space == 0 && performance_http_flush(stream) != 0) {
            return -1;
        }
        space = sizeof(stream->data) - stream->used;
        size_t n = remaining < space ? remaining : space;
        memcpy(&stream->data[stream->used], p, n);
        stream->used += n;
        p += n;
        remaining -= n;
    }
    return 0;
}

static esp_err_t get_performance_json(httpd_req_t *req) {
    performance_http_stream_t stream = {
        .req = req,
        .used = 0,
    };
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req,
                       "Content-Disposition",
                       "attachment; filename=\"prg32_performance.json\"");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    int rc = prg32_performance_json_write(performance_http_writer, &stream);
    if (rc != 0 || performance_http_flush(&stream) != 0) {
        httpd_resp_sendstr_chunk(req, NULL);
        return ESP_FAIL;
    }
    return httpd_resp_sendstr_chunk(req, NULL);
}

static esp_err_t post_game(httpd_req_t *req) {
#if PRG32_GAME_UPLOAD_ENABLE
    ESP_LOGI(TAG, "POST /api/games content_len=%u", (unsigned)req->content_len);
    if (req->content_len == 0 ||
        (size_t)req->content_len > PRG32_CART_MAX_SIZE) {
        char msg[96];
        snprintf(msg,
                 sizeof(msg),
                 "invalid cartridge size %u (max %lu)",
                 (unsigned)req->content_len,
                 (unsigned long)PRG32_CART_MAX_SIZE);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, msg);
        return ESP_FAIL;
    }
    uint8_t slot = 0;
    if (request_slot(req, &slot) != 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid cartridge slot");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "POST /api/games slot=%u", (unsigned)slot);

    /* Stream the body to flash through one small buffer instead of holding
     * the whole image in RAM: a 128 KiB cartridge could not be buffered next
     * to a 128 KiB execution window. */
    uint8_t *chunk = heap_caps_malloc(PRG32_HTTP_UPLOAD_CHUNK_BYTES,
                                      MALLOC_CAP_8BIT);
    if (!chunk) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_ERR_NO_MEM;
    }
    size_t image_size = (size_t)req->content_len;
    size_t header_len = 0;
    while (header_len < sizeof(prg32_cart_header_t) && header_len < image_size) {
        int n = httpd_req_recv(req, (char *)chunk + header_len,
                               PRG32_HTTP_UPLOAD_CHUNK_BYTES - header_len);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (n <= 0) {
            heap_caps_free(chunk);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "failed to read cartridge");
            return ESP_FAIL;
        }
        header_len += (size_t)n;
    }
    /* Reject obviously wrong images before the slot is erased. The complete
     * header, size, and payload CRC check runs in prg32_cart_stream_end(). */
    const prg32_cart_header_t *h = (const prg32_cart_header_t *)chunk;
    if (header_len < sizeof(prg32_cart_header_t) ||
        memcmp(h->magic, PRG32_CART_MAGIC, sizeof(h->magic)) != 0 ||
        h->abi_major != PRG32_CART_ABI_MAJOR ||
        h->mem_size > prg32_cart_ram_size()) {
        heap_caps_free(chunk);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid cartridge header");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "POST /api/games storing slot=%u", (unsigned)slot);
    if (prg32_cart_stream_begin(slot, image_size) != 0 ||
        prg32_cart_stream_write(slot, 0, chunk, header_len) != 0) {
        heap_caps_free(chunk);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, prg32_cart_last_error());
        return ESP_FAIL;
    }
    size_t received = header_len;
    while (received < image_size) {
        size_t want = image_size - received;
        if (want > PRG32_HTTP_UPLOAD_CHUNK_BYTES) {
            want = PRG32_HTTP_UPLOAD_CHUNK_BYTES;
        }
        int n = httpd_req_recv(req, (char *)chunk, want);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (n <= 0 ||
            prg32_cart_stream_write(slot, received, chunk, (size_t)n) != 0) {
            heap_caps_free(chunk);
            /* Never leave a partially written slot behind. */
            prg32_cart_erase_slot(slot);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "failed to read cartridge");
            return ESP_FAIL;
        }
        received += (size_t)n;
    }
    heap_caps_free(chunk);
    ESP_LOGI(TAG, "POST /api/games received=%u", (unsigned)received);
    if (prg32_cart_stream_end(slot, image_size) != 0) {
        char msg[96];
        snprintf(msg, sizeof(msg), "%s", prg32_cart_last_error());
        prg32_cart_erase_slot(slot);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, msg);
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "POST /api/games stored slot=%u", (unsigned)slot);
    prg32_cart_info_t info;
    prg32_cart_get_slot_info(slot, &info);
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddStringToObject(root, "slot", info.slot_name);
    cJSON_AddBoolToObject(root, "stored", info.stored != 0);
    cJSON_AddBoolToObject(root, "loaded", info.loaded != 0);
    cJSON_AddStringToObject(root, "name", info.name);
    add_json_u32(root, "code_size", info.code_size);
    add_json_u32(root, "mem_size", info.mem_size);
    add_json_u32(root, "audio_size", info.audio_size);
    cJSON_AddBoolToObject(root, "audio", info.audio != 0);
    add_json_u32(root, "generation", info.generation);
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    ESP_LOGI(TAG, "POST /api/games sending response");
    httpd_resp_set_type(req, "application/json");
    if (!json) {
        httpd_resp_sendstr(req, "{}");
        return ESP_OK;
    }
    httpd_resp_sendstr(req, json);
    cJSON_free(json);
    return ESP_OK;
#else
    httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "game upload disabled");
    return ESP_FAIL;
#endif
}

static esp_err_t select_game(httpd_req_t *req) {
    uint8_t slot = 0;
    if (request_slot(req, &slot) != 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid cartridge slot");
        return ESP_FAIL;
    }
    if (prg32_cart_select_slot(slot) != 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, prg32_cart_last_error());
        return ESP_FAIL;
    }
    prg32_cart_info_t info;
    prg32_cart_get_info(&info);
    char response[64];
    snprintf(response, sizeof(response), "{\"ok\":true,\"slot\":\"%s\"}", info.slot_name);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, response);
    return ESP_OK;
}

/* ---- The microSD card (docs/software/api.md#microsd-card) ---- */

/* GET /api/sd: the card's state and the cartridges of PRG32/CARTS. */
static esp_err_t get_sd(httpd_req_t *req) {
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_FAIL;
    }
    cJSON_AddBoolToObject(root, "built", prg32_sd_built());
    cJSON_AddBoolToObject(root, "mounted", prg32_sd_mounted());
    cJSON_AddStringToObject(root, "status", prg32_sd_status());
    cJSON_AddStringToObject(root, "error", prg32_sd_last_error());
    uint64_t total = 0, free_bytes = 0;
    prg32_sd_space(&total, &free_bytes);
    cJSON_AddNumberToObject(root, "total_bytes", (double)total);
    cJSON_AddNumberToObject(root, "free_bytes", (double)free_bytes);
    cJSON *carts = cJSON_AddArrayToObject(root, "carts");
    prg32_sd_cart_entry_t *entries =
        prg32_port_malloc_large(sizeof(*entries) * PRG32_SD_CART_LIST_MAX);
    int count = entries && prg32_sd_mounted()
                    ? prg32_sd_cart_list(entries, PRG32_SD_CART_LIST_MAX) : 0;
    for (int i = 0; carts && i < count; ++i) {
        cJSON *cart = cJSON_CreateObject();
        if (!cart) {
            break;
        }
        cJSON_AddStringToObject(cart, "file", entries[i].file);
        add_json_u32(cart, "size", entries[i].size);
        cJSON_AddItemToArray(carts, cart);
    }
    free(entries);
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json ? json : "{}");
    cJSON_free(json);
    return ESP_OK;
}

/* Receive a cartridge image for action=upload into RAM (PSRAM on the
 * ESP32-P4): the card gets it only whole and checked. */
static uint8_t *receive_sd_image(httpd_req_t *req, size_t *size) {
    if (req->content_len == 0 || req->content_len > PRG32_CART_MAX_SIZE) {
        return NULL;
    }
    uint8_t *image = prg32_port_malloc_large(req->content_len);
    size_t received = 0;
    while (image && received < req->content_len) {
        int n = httpd_req_recv(req, (char *)image + received, req->content_len - received);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (n <= 0) {
            free(image);
            return NULL;
        }
        received += (size_t)n;
    }
    *size = received;
    return image;
}

/* POST /api/sd?action=ACTION[&file=NAME][&slot=N]: run, copy, delete and
 * upload a cartridge file of PRG32/CARTS, or mount and unmount the card. */
static esp_err_t post_sd(httpd_req_t *req) {
    char query[256];
    char action[12] = "";
    char file[3u * PRG32_SD_CART_NAME_MAX + 4u] = "";
    char value[8] = "";
    if (!prg32_sd_built()) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no microSD card slot on this target");
        return ESP_FAIL;
    }
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "action", action, sizeof(action)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "action missing");
        return ESP_FAIL;
    }
    bool needs_file = strcmp(action, "run") == 0 || strcmp(action, "copy") == 0 ||
                      strcmp(action, "delete") == 0 || strcmp(action, "upload") == 0;
    if (needs_file &&
        (httpd_query_key_value(query, "file", file, sizeof(file)) != ESP_OK ||
         !percent_decode(file) || file[0] == '\0' ||
         strlen(file) > PRG32_SD_CART_NAME_MAX)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "file missing or too long");
        return ESP_FAIL;
    }
    int rc;
    if (strcmp(action, "mount") == 0) {
        rc = prg32_sd_mount();
    } else if (strcmp(action, "unmount") == 0) {
        prg32_sd_unmount();
        rc = prg32_sd_mounted() ? -1 : 0;
    } else if (strcmp(action, "run") == 0) {
        rc = prg32_sd_cart_run(file);
    } else if (strcmp(action, "delete") == 0) {
        rc = prg32_sd_cart_delete(file);
    } else if (strcmp(action, "copy") == 0) {
        char *end = NULL;
        unsigned long slot = 0;
        if (httpd_query_key_value(query, "slot", value, sizeof(value)) == ESP_OK) {
            slot = strtoul(value, &end, 10);
        }
        if (!end || value[0] == '\0' || *end != '\0' || slot >= PRG32_CART_SLOT_COUNT) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid cartridge slot");
            return ESP_FAIL;
        }
        rc = prg32_sd_cart_copy(file, (uint8_t)slot);
    } else if (strcmp(action, "upload") == 0) {
        size_t size = 0;
        uint8_t *image = receive_sd_image(req, &size);
        if (!image) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                "cartridge missing, too large, or not received");
            return ESP_FAIL;
        }
        rc = prg32_sd_cart_save(file, image, size);
        free(image);
    } else {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "unknown action");
        return ESP_FAIL;
    }
    if (rc != 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, prg32_sd_last_error());
        return ESP_FAIL;
    }
    char response[160];
    snprintf(response, sizeof(response), "{\"ok\":true,\"action\":\"%s\",\"status\":\"%s\"}",
             action, prg32_sd_status());
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, response);
    return ESP_OK;
}

void prg32_scores_api_start(void) {
    if (server) {
        return;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    /* 23 handlers are registered (with the two of prg32_http_scores.c); 24
     * leaves room for one more. */
    cfg.max_uri_handlers = 24;
    cfg.recv_wait_timeout = 10;
    cfg.send_wait_timeout = 60;
    /* 6,144 bytes (8,192 before 2026-12-07): the deepest handler measured on
     * a pcb1 board used 3,744 (docs/hardware/memory.md#free-heap-while-playing). */
    cfg.stack_size = 6144;
    esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "HTTP server start failed: %s", esp_err_to_name(err));
        server = NULL;
        return;
    }
    httpd_uri_t rt = {
        .uri = "/api/runtime",
        .method = HTTP_GET,
        .handler = send_runtime
    };
    httpd_uri_t api_root = {
        .uri = "/api/",
        .method = HTTP_GET,
        .handler = send_api_index
    };
    httpd_uri_t api = {
        .uri = "/api",
        .method = HTTP_GET,
        .handler = send_api_index
    };
    httpd_uri_t games_get = {
        .uri = "/api/games",
        .method = HTTP_GET,
        .handler = get_games
    };
    httpd_uri_t games_post = {
        .uri = "/api/games",
        .method = HTTP_POST,
        .handler = post_game
    };
    httpd_uri_t games_select = {
        .uri = "/api/games/select",
        .method = HTTP_POST,
        .handler = select_game
    };
    httpd_uri_t screenshot = {
        .uri = "/api/screenshot.bmp",
        .method = HTTP_GET,
        .handler = get_screenshot_bmp
    };
    httpd_uri_t performance = {
        .uri = "/api/performance.json",
        .method = HTTP_GET,
        .handler = get_performance_json
    };
    httpd_uri_t memory_json = {
        .uri = "/api/memory",
        .method = HTTP_GET,
        .handler = get_memory
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &api_root));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &api));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &rt));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &games_get));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &games_post));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &games_select));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &screenshot));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &performance));
    httpd_uri_t audio_selftest = {
        .uri = "/api/audio/selftest",
        .method = HTTP_POST,
        .handler = post_audio_selftest
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &memory_json));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &audio_selftest));
    httpd_uri_t audio_stress_post = {
        .uri = "/api/audio/stress",
        .method = HTTP_POST,
        .handler = post_audio_stress
    };
    httpd_uri_t audio_stress_get = {
        .uri = "/api/audio/stress",
        .method = HTTP_GET,
        .handler = get_audio_stress
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &audio_stress_post));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &audio_stress_get));
    httpd_uri_t key_post = {
        .uri = "/api/key",
        .method = HTTP_POST,
        .handler = post_key
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &key_post));
    httpd_uri_t type_post = {
        .uri = "/api/type",
        .method = HTTP_POST,
        .handler = post_type
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &type_post));
    httpd_uri_t save_export = {
        .uri = "/api/saves/export",
        .method = HTTP_GET,
        .handler = get_save_export
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &save_export));
    httpd_uri_t saves_get = {
        .uri = "/api/saves",
        .method = HTTP_GET,
        .handler = get_saves
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &saves_get));
    httpd_uri_t save_import = {
        .uri = "/api/saves/import",
        .method = HTTP_POST,
        .handler = post_save_import
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &save_import));
    httpd_uri_t save_delete = {
        .uri = "/api/saves/delete",
        .method = HTTP_POST,
        .handler = post_save_delete
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &save_delete));
    httpd_uri_t input_latency = {
        .uri = "/api/input/latency",
        .method = HTTP_GET,
        .handler = get_input_latency
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &input_latency));
    httpd_uri_t sd_get = {
        .uri = "/api/sd",
        .method = HTTP_GET,
        .handler = get_sd
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &sd_get));
    httpd_uri_t sd_post = {
        .uri = "/api/sd",
        .method = HTTP_POST,
        .handler = post_sd
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &sd_post));

    prg32_http_register_score_handlers(server);
}

#else

void prg32_scores_api_start(void) {}

#endif
