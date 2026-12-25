/* Web requests of cartridges (ABI 1.21): one HTTP or HTTPS GET at a time, and
 * the installation of a Cartridge Store game. See prg32.h and
 * docs/software/abi.md#web-requests.
 *
 * A request runs in its own task, so the cartridge keeps drawing while it
 * waits. The task owns the job until it sets `finished`; from then on the job
 * belongs to the cartridge side. A job closed before that is only marked
 * `closed`, and the task frees it when the network lets it go. The cartridge
 * side is one task at a time: the calls run with the cartridge lock held, and
 * so does the loader when it calls prg32_web_cancel(). */

#include "prg32_web.h"

#include "prg32.h"
#include "prg32_config.h"
#include "prg32_heap.h"
#include "prg32_port.h"
#include "prg32_sd.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define WEB_TASK_STACK 8192
#define WEB_TASK_PRIORITY 3
#define WEB_TIMEOUT_MS 8000
#define WEB_MAX_REDIRECTS 5
#define WEB_FIRST_BUFFER 8192u
#define WEB_HEAP_RESERVE 12288u /* internal heap a body leaves to everything else */
#define WEB_STORE_PREFIX "store:"
#define WEB_VERSION_MAX 32u
#define WEB_ID_MAX 128u

typedef struct {
    char url[PRG32_WEB_URL_MAX];     /* the address, after redirects the last one */
    char query[PRG32_WEB_URL_MAX];   /* "?..." of the last redirect */
    char version[WEB_VERSION_MAX];
    int slot;
    bool install;                    /* url holds a Store game id instead */
    uint8_t *body;
    uint32_t size;
    uint32_t capacity;
    int status;                      /* HTTP status, or PRG32_WEB_ERR_* */
    bool closed;                     /* guarded by g_web_mux */
    bool finished;                   /* guarded by g_web_mux */
} web_job_t;

static const char *TAG = "prg32_web";
static prg32_port_lock_t g_web_mux = PRG32_PORT_LOCK_INITIALIZER;
static web_job_t *g_job;             /* the cartridge's request, or NULL */
static bool g_task_running;          /* also while a closed job winds down */

static void job_free(web_job_t *job) {
    if (job) {
        free(job->body);
        free(job);
    }
}

static bool job_closed(web_job_t *job) {
    prg32_port_lock(&g_web_mux);
    bool closed = job->closed;
    prg32_port_unlock(&g_web_mux);
    return closed;
}

/* Make room for `capacity` bytes in all. Not realloc(): the body is in PSRAM
 * where there is any (prg32_port_malloc_large). Without PSRAM the body shares
 * the heap with the game and the network, which must keep some of it. */
static int body_grow(web_job_t *job, uint32_t capacity) {
    if (capacity <= job->capacity) {
        return 0;
    }
    if (capacity > PRG32_WEB_BODY_MAX) {
        return PRG32_WEB_ERR_TOO_LARGE;
    }
    uint8_t *body = prg32_port_malloc_large(capacity);
    if (!body) {
        return PRG32_WEB_ERR_MEMORY;
    }
    if (prg32_heap_free() < WEB_HEAP_RESERVE) {
        free(body);
        return PRG32_WEB_ERR_MEMORY;
    }
    if (job->size) {
        memcpy(body, job->body, job->size);
    }
    free(job->body);
    job->body = body;
    job->capacity = capacity;
    return 0;
}

static bool is_redirect(int status) {
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

/* Replace "store:/path" with the address of the console's Cartridge Store. */
static int resolve_store(web_job_t *job) {
    size_t prefix = strlen(WEB_STORE_PREFIX);
    if (strncmp(job->url, WEB_STORE_PREFIX, prefix) != 0) {
        return 0;
    }
    char base[PRG32_STORE_URL_MAX_LEN];
    if (prg32_store_url_resolve(base, sizeof(base)) != 0) {
        return PRG32_WEB_ERR_CONNECT;
    }
    size_t len = strlen(base);
    while (len > 0 && base[len - 1u] == '/') {
        base[--len] = '\0';
    }
    char path[PRG32_WEB_URL_MAX];
    snprintf(path, sizeof(path), "%s", job->url + prefix);
    size_t path_len = strlen(path);
    if (len + path_len + 1u > sizeof(job->url)) {
        return PRG32_WEB_ERR_URL;
    }
    memcpy(job->url, base, len);
    memcpy(job->url + len, path, path_len + 1u);
    return 0;
}

/* esp_http_client_get_url() leaves the query out: keep a redirect's own. */
static esp_err_t on_http_event(esp_http_client_event_t *event) {
    if (event->event_id == HTTP_EVENT_ON_HEADER && strcasecmp(event->header_key, "Location") == 0) {
        web_job_t *job = event->user_data;
        const char *query = strchr(event->header_value, '?');
        snprintf(job->query, sizeof(job->query), "%s", query ? query : "");
        job->query[strcspn(job->query, "#")] = '\0';
    }
    return ESP_OK;
}

/* The HTTP client writes the port into every address it gives back
 * ("https://host:443/path"): take the scheme's own port out again. */
static void drop_default_port(char *url) {
    const char *port = strncmp(url, "https://", 8) == 0 ? ":443" : ":80";
    char *host = strstr(url, "://");
    if (!host) {
        return;
    }
    char *end = host + 3;
    end += strcspn(end, "/?#");
    size_t len = strlen(port);
    if ((size_t)(end - host) > len + 3u && strncmp(end - len, port, len) == 0) {
        memmove(end - len, end, strlen(end) + 1u);
    }
}

/* After redirects, the address is the one the client ended at. */
static void take_final_url(web_job_t *job, esp_http_client_handle_t client) {
    esp_http_client_get_url(client, job->url, sizeof(job->url));
    drop_default_port(job->url);
    size_t len = strlen(job->url);
    snprintf(job->url + len, sizeof(job->url) - len, "%s", job->query);
}

/* `length` is the Content-Length, or 0 when the server did not say: then the
 * buffer doubles as the body arrives. */
static int read_body(web_job_t *job, esp_http_client_handle_t client, int64_t length) {
    if (length > (int64_t)PRG32_WEB_BODY_MAX) {
        return PRG32_WEB_ERR_TOO_LARGE;
    }
    int rc = body_grow(job, (uint32_t)length);
    while (rc == 0 && !job_closed(job)) {
        /* With a full buffer, one byte more tells the end of the body from a
         * body that needs more room. */
        char extra;
        bool full = job->size == job->capacity;
        int got = full ? esp_http_client_read(client, &extra, 1)
                       : esp_http_client_read(client, (char *)job->body + job->size,
                                              (int)(job->capacity - job->size));
        if (got < 0) {
            return PRG32_WEB_ERR_IO;
        }
        if (got == 0) {
            return esp_http_client_is_complete_data_received(client) ? 0 : PRG32_WEB_ERR_IO;
        }
        if (full) {
            if (job->capacity == PRG32_WEB_BODY_MAX) {
                return PRG32_WEB_ERR_TOO_LARGE;
            }
            uint32_t next = job->capacity ? job->capacity * 2u : WEB_FIRST_BUFFER;
            rc = body_grow(job, next < PRG32_WEB_BODY_MAX ? next : PRG32_WEB_BODY_MAX);
            if (rc != 0) {
                return rc;
            }
            job->body[job->size] = (uint8_t)extra;
        }
        job->size += (uint32_t)got;
    }
    return rc != 0 ? rc : PRG32_WEB_ERR_IO;
}

static int run_get(web_job_t *job) {
    int rc = resolve_store(job);
    if (rc != 0) {
        return rc;
    }
    esp_http_client_config_t config = {
        .url = job->url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = WEB_TIMEOUT_MS,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .user_agent = "PRG32",
        .disable_auto_redirect = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = on_http_event,
        .user_data = job,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        return PRG32_WEB_ERR_MEMORY;
    }
    rc = PRG32_WEB_ERR_CONNECT;
    for (int hop = 0; hop <= WEB_MAX_REDIRECTS && !job_closed(job); ++hop) {
        rc = PRG32_WEB_ERR_CONNECT;
        if (esp_http_client_open(client, 0) != ESP_OK) {
            break;
        }
        int64_t length = esp_http_client_fetch_headers(client);
        if (length < 0) {
            rc = PRG32_WEB_ERR_IO;
            break;
        }
        int status = esp_http_client_get_status_code(client);
        if (is_redirect(status)) {
            esp_http_client_close(client);
            if (esp_http_client_set_redirection(client) != ESP_OK) {
                break;
            }
            continue;
        }
        rc = read_body(job, client, length);
        if (rc == 0) {
            rc = status > 0 ? status : PRG32_WEB_ERR_IO;
            if (hop > 0) {
                take_final_url(job, client);
            }
        }
        break;
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return rc;
}

/* The Store client's result text becomes the body, so that a cartridge can
 * show why a game was refused; a text that is a number is an HTTP status. */
static int run_install(web_job_t *job) {
    char base[PRG32_STORE_URL_MAX_LEN];
    char text[64] = "";
    if (prg32_store_url_resolve(base, sizeof(base)) != 0) {
        return PRG32_WEB_ERR_CONNECT;
    }
    size_t len = strlen(base);
    while (len > 0 && base[len - 1u] == '/') {
        base[--len] = '\0';
    }
    int rc = prg32_store_download(base, job->url, job->version, job->slot, text, sizeof(text));
    if (body_grow(job, sizeof(text)) == 0) {
        job->size = (uint32_t)strlen(text);
        memcpy(job->body, text, job->size);
    }
    if (rc == 0) {
        return 200;
    }
    if (isdigit((unsigned char)text[0])) {
        return atoi(text);
    }
    return strcmp(text, "TIMEOUT") == 0 ? PRG32_WEB_ERR_CONNECT : PRG32_WEB_ERR_CARTRIDGE;
}

static void web_task(void *arg) {
    web_job_t *job = arg;
    job->status = job->install ? run_install(job) : run_get(job);
    if (job->status <= 0) {
        ESP_LOGI(TAG, "request failed: %d", job->status);
        if (!job->install) {
            job->size = 0;
        }
    }
    prg32_port_lock(&g_web_mux);
    bool closed = job->closed;
    job->finished = true;
    g_task_running = false;
    prg32_port_unlock(&g_web_mux);
    if (closed) {
        job_free(job);
    }
    vTaskDelete(NULL);
}

/* Start a job; it is freed here when that fails. */
static int start_job(web_job_t *job) {
    prg32_web_cancel();
    prg32_port_lock(&g_web_mux);
    bool busy = g_task_running;
    if (!busy) {
        g_task_running = true;
        g_job = job;
    }
    prg32_port_unlock(&g_web_mux);
    if (busy) {
        job_free(job);
        return PRG32_WEB_ERR_BUSY;
    }
    if (xTaskCreate(web_task, "prg32_web", WEB_TASK_STACK, job, WEB_TASK_PRIORITY, NULL) != pdPASS) {
        prg32_port_lock(&g_web_mux);
        g_task_running = false;
        g_job = NULL;
        prg32_port_unlock(&g_web_mux);
        job_free(job);
        return PRG32_WEB_ERR_MEMORY;
    }
    return 0;
}

void prg32_web_cancel(void) {
    prg32_port_lock(&g_web_mux);
    web_job_t *job = g_job;
    bool finished = job && job->finished;
    if (job) {
        job->closed = true;
    }
    g_job = NULL;
    prg32_port_unlock(&g_web_mux);
    if (finished) {
        job_free(job);
    }
}

/* Printable ASCII without spaces or quotes: nothing that could end the
 * request line early. */
static bool url_text_valid(const char *url) {
    for (; *url; ++url) {
        if (*url <= ' ' || *url > '~' || *url == '"' || *url == '\\') {
            return false;
        }
    }
    return true;
}

int prg32_web_get(const char *url) {
    if (!url || strnlen(url, PRG32_WEB_URL_MAX) >= PRG32_WEB_URL_MAX || !url_text_valid(url) ||
        (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0 &&
         strncmp(url, WEB_STORE_PREFIX "/", strlen(WEB_STORE_PREFIX) + 1u) != 0)) {
        return PRG32_WEB_ERR_URL;
    }
    web_job_t *job = calloc(1, sizeof(*job));
    if (!job) {
        return PRG32_WEB_ERR_MEMORY;
    }
    snprintf(job->url, sizeof(job->url), "%s", url);
    return start_job(job);
}

/* An id or version as the Store writes them: no character that means
 * something in a URL. */
static bool store_word_valid(const char *text, size_t max) {
    if (!text || !text[0] || strnlen(text, max) >= max) {
        return false;
    }
    for (; *text; ++text) {
        if (!isalnum((unsigned char)*text) && *text != '.' && *text != '_' && *text != '-') {
            return false;
        }
    }
    return true;
}

int prg32_store_install(const char *id, const char *version, int slot) {
    if (!store_word_valid(id, WEB_ID_MAX) || !store_word_valid(version, WEB_VERSION_MAX)) {
        return PRG32_WEB_ERR_URL;
    }
    if (slot == PRG32_STORE_TO_CARD) {
        if (!prg32_sd_mounted()) {
            return PRG32_WEB_ERR_SLOT;
        }
    } else {
        prg32_cart_info_t info;
        if (slot < 0 || slot >= PRG32_CART_SLOT_COUNT ||
            prg32_cart_get_slot_info((uint8_t)slot, &info) != 0 || info.stored) {
            return PRG32_WEB_ERR_SLOT;
        }
    }
    web_job_t *job = calloc(1, sizeof(*job));
    if (!job) {
        return PRG32_WEB_ERR_MEMORY;
    }
    snprintf(job->url, sizeof(job->url), "%s", id);
    snprintf(job->version, sizeof(job->version), "%s", version);
    job->slot = slot;
    job->install = true;
    return start_job(job);
}

/* The cartridge's job when its task has let go of it, or NULL. */
static web_job_t *finished_job(void) {
    prg32_port_lock(&g_web_mux);
    web_job_t *job = g_job && g_job->finished ? g_job : NULL;
    prg32_port_unlock(&g_web_mux);
    return job;
}

int prg32_web_status(void) {
    if (!g_job) {
        return PRG32_WEB_ERR_IDLE;
    }
    web_job_t *job = finished_job();
    return job ? job->status : 0;
}

int prg32_web_size(void) {
    web_job_t *job = finished_job();
    return job ? (int)job->size : PRG32_WEB_ERR_IDLE;
}

int prg32_web_read(uint32_t offset, void *buffer, uint32_t size) {
    web_job_t *job = finished_job();
    if (!job || !buffer) {
        return PRG32_WEB_ERR_IDLE;
    }
    if (offset >= job->size) {
        return 0;
    }
    if (size > job->size - offset) {
        size = job->size - offset;
    }
    memcpy(buffer, job->body + offset, size);
    return (int)size;
}

int prg32_web_url(char *url, uint32_t capacity) {
    web_job_t *job = finished_job();
    if (!job || job->install || !url) {
        return PRG32_WEB_ERR_IDLE;
    }
    size_t len = strlen(job->url);
    if (len + 1u > capacity) {
        return PRG32_WEB_ERR_TOO_LARGE;
    }
    memcpy(url, job->url, len + 1u);
    return (int)len;
}

void prg32_web_close(void) {
    prg32_web_cancel();
}
