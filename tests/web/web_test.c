/* Host test of the cartridge web requests (components/prg32/prg32_web.c)
 * against a scripted HTTP client. A created task is kept and run by
 * run_task(), so that a test decides what happens before it finishes. Built
 * with the address sanitizer by tests/test_web.py, which finds a job freed
 * twice or never. */
#include "prg32.h"
#include "prg32_sd.h"
#include "prg32_web.h"
#include "esp_http_client.h"
#include "freertos/task.h"
#include "prg32_port.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); failures++; } } while (0)

struct client { char url[512]; uint32_t sent; esp_http_client_config_t config; };
static const char *location_query = "";   /* what the last redirect's Location ends with */
static struct client g_client;
static int redirects, http_status = 200, open_error, lock_depth, clients, slot_stored, mounted, download_rc;
static uint32_t body_size = 5, cut_at = UINT32_MAX, heap_free = 1000000;
static int announce;                     /* the server sends Content-Length */
static const char *download_text = "OK";
static char asked[256];
static void (*close_during_read)(void);
static void (*task_fn)(void *);
static void *task_arg;
static int no_task;

int xTaskCreate(void (*fn)(void *), const char *n, uint32_t s, void *arg, int p, TaskHandle_t *out) {
    (void)n; (void)s; (void)p; (void)out;
    if (no_task) return 0;
    task_fn = fn; task_arg = arg;
    return pdPASS;
}
void vTaskDelete(TaskHandle_t t) { (void)t; }
static void run_task(void) { void (*fn)(void *) = task_fn; task_fn = NULL; if (fn) fn(task_arg); }
void test_lock(portMUX_TYPE *l) { (void)l; CHECK(lock_depth++ == 0); }
void test_unlock(portMUX_TYPE *l) { (void)l; CHECK(--lock_depth == 0); }
static int allocations;
void *prg32_port_malloc_large(size_t n) { allocations++; return malloc(n); }
size_t test_heap_free(void) { return heap_free; }
int esp_crt_bundle_attach(void *c) { (void)c; return 0; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c) {
    CHECK(c->crt_bundle_attach == esp_crt_bundle_attach);
    snprintf(g_client.url, sizeof(g_client.url), "%s", c->url); g_client.sent = 0; clients++;
    g_client.config = *c;
    return &g_client;
}
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int n) { (void)c; (void)n; return open_error; }
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) {
    char value[600];
    snprintf(value, sizeof(value), "%s/r%s", c->url, redirects == 1 ? location_query : "?old");
    esp_http_client_event_t e = {HTTP_EVENT_ON_HEADER, c->config.user_data, "location", value};
    if (redirects) c->config.event_handler(&e);
    return announce && !redirects ? (int64_t)body_size : 0;
}
int esp_http_client_get_status_code(esp_http_client_handle_t c) { (void)c; return redirects ? 302 : http_status; }
esp_err_t esp_http_client_set_redirection(esp_http_client_handle_t c) { redirects--; strcat(c->url, "/r"); return 0; }
int esp_http_client_read(esp_http_client_handle_t c, char *b, int len) {
    if (close_during_read) { close_during_read(); close_during_read = NULL; }
    uint32_t left = body_size - c->sent, n = left < (uint32_t)len ? left : (uint32_t)len;
    if (c->sent + n > cut_at) return -1;
    if (n > 3000) n = 3000;
    for (uint32_t i = 0; i < n; ++i) b[i] = (char)('a' + (c->sent + i) % 26);
    c->sent += n;
    return (int)n;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c) { return c->sent == body_size; }
esp_err_t esp_http_client_get_url(esp_http_client_handle_t c, char *u, int n) {
    /* As ESP-IDF does: the port is always there, the query never. */
    const char *host = strstr(c->url, "://") + 3;
    int k = (int)(host - c->url) + (int)strcspn(host, "/?#");
    const char *port = memchr(host, ':', strcspn(host, "/?#")) ? "" : strncmp(c->url, "https", 5) == 0 ? ":443" : ":80";
    snprintf(u, (size_t)n, "%.*s%s%.*s", k, c->url, port, (int)strcspn(c->url + k, "?"), c->url + k);
    return 0;
}
esp_err_t esp_http_client_close(esp_http_client_handle_t c) { (void)c; return 0; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { (void)c; clients--; return 0; }
int prg32_store_url_resolve(char *u, size_t n) { snprintf(u, n, "https://store.example/"); return 0; }
int prg32_store_download(const char *base, const char *id, const char *v, int slot, char *st, size_t n) {
    snprintf(asked, sizeof(asked), "%s|%s|%s|%d", base, id, v, slot);
    snprintf(st, n, "%s", download_text);
    return download_rc;
}
bool prg32_sd_mounted(void) { return mounted; }
int prg32_cart_get_slot_info(uint8_t slot, prg32_cart_info_t *info) {
    (void)slot; memset(info, 0, sizeof(*info)); info->stored = slot_stored; return 0;
}

int main(void) {
    char buf[64], url[PRG32_WEB_URL_MAX + 8];
    /* Before any request. */
    CHECK(prg32_web_status() == PRG32_WEB_ERR_IDLE && prg32_web_size() == PRG32_WEB_ERR_IDLE);
    CHECK(prg32_web_read(0, buf, 4) == PRG32_WEB_ERR_IDLE);
    prg32_web_close();
    /* Addresses. */
    static const char *const bad[] = {"", "ftp://x", "file:///x", "http:/x", "store:x", "http://a b",
                                      "http://a\r\nHost: b", "http://\xc3\xa9"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) CHECK(prg32_web_get(bad[i]) == PRG32_WEB_ERR_URL);
    CHECK(prg32_web_get(NULL) == PRG32_WEB_ERR_URL);
    memset(url, 'a', sizeof(url)); memcpy(url, "http://", 7); url[PRG32_WEB_URL_MAX] = 0;
    CHECK(prg32_web_get(url) == PRG32_WEB_ERR_URL);
    /* A plain request, with redirects. */
    redirects = 2;
    CHECK(prg32_web_get("http://x") == 0 && prg32_web_status() == 0 && prg32_web_size() == PRG32_WEB_ERR_IDLE);
    run_task();
    CHECK(prg32_web_status() == 200 && prg32_web_size() == 5);
    CHECK(prg32_web_read(1, buf, sizeof(buf)) == 4 && memcmp(buf, "bcde", 4) == 0);
    CHECK(prg32_web_read(5, buf, 1) == 0 && prg32_web_read(UINT32_MAX, buf, 1) == 0);
    CHECK(prg32_web_url(buf, sizeof(buf)) == 12 && strcmp(buf, "http://x/r/r") == 0);
    CHECK(prg32_web_url(buf, 12) == PRG32_WEB_ERR_TOO_LARGE);
    /* The address keeps its query, a redirect brings its own; only the
     * scheme's own port is left out. */
    CHECK(prg32_web_get("https://x/p?q=100") == 0); run_task();
    CHECK(prg32_web_url(buf, sizeof(buf)) > 0 && strcmp(buf, "https://x/p?q=100") == 0);
    redirects = 2; location_query = "?new=1#part"; CHECK(prg32_web_get("https://x") == 0); run_task();
    CHECK(prg32_web_url(buf, sizeof(buf)) > 0 && strcmp(buf, "https://x/r/r?new=1") == 0);
    redirects = 1; location_query = ""; CHECK(prg32_web_get("http://x:8080") == 0); run_task();
    CHECK(prg32_web_url(buf, sizeof(buf)) > 0 && strcmp(buf, "http://x:8080/r") == 0);
    /* A Store path; a new request closes the last. An HTTP error keeps its body. */
    http_status = 404;
    CHECK(prg32_web_get("store:/api/games") == 0);
    run_task();
    CHECK(prg32_web_status() == 404 && prg32_web_size() == 5);
    CHECK(prg32_web_url(buf, sizeof(buf)) > 0 && strcmp(buf, "https://store.example/api/games") == 0);
    http_status = 200;
    /* Endless redirects, no connection, an answer that breaks off. */
    redirects = 100; CHECK(prg32_web_get("http://x") == 0); run_task();
    CHECK(prg32_web_status() == PRG32_WEB_ERR_CONNECT); redirects = 0;
    open_error = 1; CHECK(prg32_web_get("http://x") == 0); run_task();
    CHECK(prg32_web_status() == PRG32_WEB_ERR_CONNECT); open_error = 0;
    body_size = 9000; cut_at = 4000; CHECK(prg32_web_get("http://x") == 0); run_task();
    CHECK(prg32_web_status() == PRG32_WEB_ERR_IO && prg32_web_size() == 0); cut_at = UINT32_MAX;
    /* The largest body fits; one more byte does not. */
    body_size = PRG32_WEB_BODY_MAX - 1024; CHECK(prg32_web_get("http://x") == 0); run_task();
    CHECK(prg32_web_status() == 200 && prg32_web_size() == (int)body_size);
    CHECK(prg32_web_read(body_size - 1, buf, 9) == 1 && buf[0] == (char)('a' + (body_size - 1) % 26));
    for (announce = 0; announce < 2; ++announce) {
        static const uint32_t sizes[] = {0, 1, 8191, 8192, 8193, 16384, PRG32_WEB_BODY_MAX - 1, PRG32_WEB_BODY_MAX};
        for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
            body_size = sizes[i]; allocations = 0;
            CHECK(prg32_web_get("http://x") == 0); run_task();
            CHECK(prg32_web_status() == 200 && prg32_web_size() == (int)body_size);
            for (uint32_t at = 0; at < body_size; ++at) {
                if (prg32_web_read(at, buf, 1) != 1 || buf[0] != (char)('a' + at % 26)) { CHECK(!"body differs"); break; }
            }
            CHECK(!announce || allocations == (body_size != 0));
        }
        body_size = PRG32_WEB_BODY_MAX + 1; CHECK(prg32_web_get("http://x") == 0); run_task();
        CHECK(prg32_web_status() == PRG32_WEB_ERR_TOO_LARGE && prg32_web_size() == 0);
        /* A body that would take the heap everything else needs. */
        body_size = 9000; heap_free = 1000; CHECK(prg32_web_get("http://x") == 0); run_task();
        CHECK(prg32_web_status() == PRG32_WEB_ERR_MEMORY && prg32_web_size() == 0); heap_free = 1000000;
    }
    announce = 0; body_size = 5;
    /* Closed before the task ran, and while it reads: busy until it ends. */
    CHECK(prg32_web_get("http://x") == 0); prg32_web_close();
    CHECK(prg32_web_status() == PRG32_WEB_ERR_IDLE && prg32_web_get("http://y") == PRG32_WEB_ERR_BUSY);
    run_task();
    close_during_read = prg32_web_cancel; CHECK(prg32_web_get("http://x") == 0); run_task();
    CHECK(prg32_web_status() == PRG32_WEB_ERR_IDLE);
    no_task = 1; CHECK(prg32_web_get("http://x") == PRG32_WEB_ERR_MEMORY); no_task = 0;
    CHECK(prg32_web_status() == PRG32_WEB_ERR_IDLE);
    /* Installing from the Store. */
    CHECK(prg32_store_install("a/b", "1.0", 9) == PRG32_WEB_ERR_URL);
    CHECK(prg32_store_install("a&x=1", "1.0", 9) == PRG32_WEB_ERR_URL && prg32_store_install("a", "", 9) == PRG32_WEB_ERR_URL);
    CHECK(prg32_store_install("a", "1", -2) == PRG32_WEB_ERR_SLOT && prg32_store_install("a", "1", 999) == PRG32_WEB_ERR_SLOT);
    CHECK(prg32_store_install("a", "1", PRG32_STORE_TO_CARD) == PRG32_WEB_ERR_SLOT);
    slot_stored = 1; CHECK(prg32_store_install("a", "1", 3) == PRG32_WEB_ERR_SLOT); slot_stored = 0;
    CHECK(prg32_store_install("org.x.game", "1.0.0", 3) == 0); run_task();
    CHECK(prg32_web_status() == 200 && strcmp(asked, "https://store.example|org.x.game|1.0.0|3") == 0);
    mounted = 1; download_rc = -1; download_text = "ABI HASH";
    CHECK(prg32_store_install("a", "1", PRG32_STORE_TO_CARD) == 0); run_task();
    CHECK(prg32_web_status() == PRG32_WEB_ERR_CARTRIDGE && prg32_web_read(0, buf, 64) == 8 && !memcmp(buf, "ABI HASH", 8));
    download_text = "404"; CHECK(prg32_store_install("a", "1", 3) == 0); run_task();
    CHECK(prg32_web_status() == 404);
    prg32_web_close();
    CHECK(clients == 0);
    printf("%d failures\n", failures);
    return failures != 0;
}
