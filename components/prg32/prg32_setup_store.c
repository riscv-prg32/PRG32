#include "prg32_heap.h"
#include "esp_heap_caps.h"
#include "prg32_port.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "prg32.h"
#include "prg32_input_frame.h"
#include "prg32_config.h"
#include "prg32_sd.h"
#include "prg32_sd_names.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_crt_bundle.h"

#if CONFIG_PRG32_DISPLAY_QEMU_RGB
#define STORE_MAX_GAMES 40
#else
#define STORE_MAX_GAMES 64
#endif
#define STORE_PAGE_SIZE 8
/* The download destination after the slots (eight, or 32 on the ESP32-P4):
 * the microSD card (CONFIG_PRG32_SD_CARD builds only, docs/hardware/sd_card.md). */
#define STORE_DEST_SD PRG32_CART_SLOT_COUNT
/* GET /api/games/<id>/download, as the CartridgeStore API defines it. */
#define STORE_DOWNLOAD_URL_FORMAT "%s/api/games/%s/download?architecture=%s&version=%s"

typedef struct {
  /* Exact copies of the catalog's id and version, allocated for each entry, so
   * that a download asks the store for exactly the game it listed, however long
   * its id. A fixed buffer cut long ids short, and the store answered 400. */
  char *id;
  char *version;
  /* Shown on screen only, so a long title is cut to fit. */
  char title[48];
  char summary[96];
  char arch[32];
  char tags[48];
} store_game_t;

static const char *TAG = "prg32_setup_store";
static store_game_t *games;
static int game_count;

static int store_buffers_alloc(char *status, size_t status_len) {
  if (games) {
    return 0;
  }
  games =
      heap_caps_calloc(STORE_MAX_GAMES, sizeof(store_game_t), MALLOC_CAP_8BIT);
  if (!games) {
    snprintf(status, status_len, "NO MEM");
    return -1;
  }
  return 0;
}

/* Frees one entry's id and version. */
static void store_game_release(store_game_t *g) {
  heap_caps_free(g->id);
  heap_caps_free(g->version);
  g->id = NULL;
  g->version = NULL;
}

/* Empties the list, freeing each entry's strings. */
static void store_games_clear(void) {
  for (int i = 0; i < game_count; ++i) {
    store_game_release(&games[i]);
  }
  game_count = 0;
}

static void store_buffers_free(void) {
  if (games) {
    store_games_clear();
  }
  heap_caps_free(games);
  games = NULL;
  game_count = 0;
}

/* A progress line (CONNECTING..., DOWNLOADING...) shown while work runs. */
static void wait_and_show(const char *line, uint32_t ms) {
  prg32_gfx_clear(PRG32_COLOR_BLACK);
  prg32_gfx_text8(8, 8, "CARTRIDGE STORE", PRG32_COLOR_WHITE, 0);
  prg32_gfx_text8(8, 48, line, PRG32_COLOR_CYAN, 0);
  prg32_gfx_present();
  vTaskDelay(pdMS_TO_TICKS(ms));
}

/* A result the player reads, ended with A/B CONTINUE: a confirmation passes
 * the time it stays up, a problem passes 0 and waits for a key. */
static void store_notice(const char *line, uint32_t timeout_ms) {
  prg32_gfx_clear(PRG32_COLOR_BLACK);
  prg32_gfx_text8(8, 8, "CARTRIDGE STORE", PRG32_COLOR_WHITE, 0);
  prg32_gfx_text8(8, 48, line, PRG32_COLOR_CYAN, 0);
  prg32_setup_wait_continue(timeout_ms);
}

static void normalize_store_url(char *url, size_t cap) {
  if (!url || cap == 0 || strstr(url, "://")) {
    return;
  }
  char tmp[PRG32_STORE_URL_MAX_LEN];
  snprintf(tmp, sizeof(tmp), "http://%s:%d", url, PRG32_STORE_DEFAULT_PORT);
  snprintf(url, cap, "%s", tmp);
}

static int json_string_after(const char *start, const char *end,
                             const char *key, char *out, size_t cap) {
  char needle[24];
  snprintf(needle, sizeof(needle), "\"%s\"", key);
  const char *p = start;
  out[0] = '\0';
  while (p && p < end) {
    p = strstr(p, needle);
    if (!p || p >= end) {
      return -1;
    }
    p = strchr(p + strlen(needle), ':');
    if (!p || p >= end) {
      return -1;
    }
    p++;
    while (p < end && isspace((unsigned char)*p)) {
      p++;
    }
    if (p < end && *p == '"') {
      p++;
      size_t i = 0;
      while (p < end && *p && *p != '"' && i + 1 < cap) {
        out[i++] = *p++;
      }
      out[i] = '\0';
      return out[0] ? 0 : -1;
    }
  }
  return -1;
}

/* Finds `key` as json_string_after() does and returns a heap copy of its whole
 * string value, never cut, or NULL when it is missing or empty or memory runs
 * out. The caller frees it with heap_caps_free(). */
static char *json_string_dup(const char *start, const char *end,
                             const char *key) {
  char needle[24];
  snprintf(needle, sizeof(needle), "\"%s\"", key);
  const char *p = start;
  while (p && p < end) {
    p = strstr(p, needle);
    if (!p || p >= end) {
      return NULL;
    }
    p = strchr(p + strlen(needle), ':');
    if (!p || p >= end) {
      return NULL;
    }
    p++;
    while (p < end && isspace((unsigned char)*p)) {
      p++;
    }
    if (p < end && *p == '"') {
      const char *value = ++p;
      while (p < end && *p && *p != '"') {
        p++;
      }
      if (p >= end || *p != '"' || p == value) {
        return NULL;
      }
      size_t n = (size_t)(p - value);
      char *copy = heap_caps_malloc(n + 1, MALLOC_CAP_8BIT);
      if (!copy) {
        return NULL;
      }
      memcpy(copy, value, n);
      copy[n] = '\0';
      return copy;
    }
  }
  return NULL;
}

static int json_arches_after(const char *start, const char *end, char *out,
                             size_t cap) {
  const char *p = strstr(start, "\"architectures\"");
  if (!p || p >= end) {
    return -1;
  }
  p = strchr(p, '[');
  const char *q = p ? strchr(p, ']') : NULL;
  if (!p || !q || q >= end) {
    return -1;
  }
  size_t i = 0;
  while (p < q && i + 1 < cap) {
    if (*p == '"') {
      p++;
      if (i && i + 2 < cap) {
        out[i++] = ',';
        out[i++] = ' ';
      }
      while (p < q && *p != '"' && i + 1 < cap) {
        out[i++] = *p++;
      }
    }
    p++;
  }
  out[i] = '\0';
  return out[0] ? 0 : -1;
}

static int json_array_strings_after(const char *start, const char *end,
                                    const char *key, char *out, size_t cap) {
  char needle[24];
  snprintf(needle, sizeof(needle), "\"%s\"", key);
  const char *p = strstr(start, needle);
  if (!p || p >= end) {
    return -1;
  }
  p = strchr(p, '[');
  const char *q = p ? strchr(p, ']') : NULL;
  if (!p || !q || q >= end) {
    return -1;
  }
  size_t i = 0;
  while (p < q && i + 1 < cap) {
    if (*p == '"') {
      p++;
      if (i && i + 2 < cap) {
        out[i++] = ',';
        out[i++] = ' ';
      }
      while (p < q && *p != '"' && i + 1 < cap) {
        out[i++] = *p++;
      }
    }
    p++;
  }
  out[i] = '\0';
  return out[0] ? 0 : -1;
}

static int contains_casefold(const char *text, const char *needle);

/* Streaming JSON parser handles catalog parsing */

static int contains_casefold(const char *text, const char *needle) {
  if (!needle || !needle[0]) {
    return 1;
  }
  if (!text) {
    return 0;
  }
  for (const char *p = text; *p; ++p) {
    const char *a = p;
    const char *b = needle;
    while (*a && *b &&
           tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
      a++;
      b++;
    }
    if (!*b) {
      return 1;
    }
  }
  return 0;
}

#define PRG32_STORE_WINDOW_BYTES 8192

static int fetch_catalog_blocking(const char *base_url, const char *query,
                                  char *status, size_t status_len) {
  char url[PRG32_STORE_URL_MAX_LEN + 32];
  snprintf(url, sizeof(url), "%s/api/games?limit=%d", base_url, STORE_MAX_GAMES);
  ESP_LOGI(TAG, "fetch catalog: %s heap=%lu", url,
           (unsigned long)prg32_heap_free());

  if (!games) {
    snprintf(status, status_len, "NO MEM");
    return -1;
  }

  char *window = prg32_port_malloc_large(PRG32_STORE_WINDOW_BYTES);
  if (!window) {
    snprintf(status, status_len, "NO MEM");
    return -1;
  }

  esp_http_client_config_t config = {
      .url = url,
      .method = HTTP_METHOD_GET,
      .timeout_ms = PRG32_STORE_HTTP_TIMEOUT_MS,
      .keep_alive_enable = false,
      .crt_bundle_attach = esp_crt_bundle_attach,
  };
  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (!client) {
    ESP_LOGI(TAG, "catalog client init failed heap=%lu",
             (unsigned long)prg32_heap_free());
    snprintf(status, status_len, "NO MEM");
    heap_caps_free(window);
    return -1;
  }

  esp_err_t err = esp_http_client_open(client, 0);
  if (err != ESP_OK) {
    ESP_LOGI(TAG, "catalog open failed: %s", esp_err_to_name(err));
    snprintf(status, status_len, "%s", esp_err_to_name(err));
    esp_http_client_cleanup(client);
    heap_caps_free(window);
    return -1;
  }

  int content_len = esp_http_client_fetch_headers(client);
  int http_status = esp_http_client_get_status_code(client);
  if (http_status < 200 || http_status >= 300) {
    ESP_LOGI(TAG, "catalog fetch HTTP status=%d", http_status);
    snprintf(status, status_len, "%d", http_status);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    heap_caps_free(window);
    return -1;
  }

  store_games_clear();
  bool found_games_array = false;
  bool games_array_closed = false;
  bool invalid_catalog = false;
  size_t window_len = 0;
  bool truncated = false;

  while (game_count < STORE_MAX_GAMES) {
    int space = PRG32_STORE_WINDOW_BYTES - (int)window_len - 1;
    if (space <= 0) {
      ESP_LOGE(TAG, "catalog fetch window full");
      invalid_catalog = true;
      break;
    }

    int got = esp_http_client_read(client, window + window_len, space);
    if (got < 0) {
      ESP_LOGI(TAG, "catalog read failed");
      snprintf(status, status_len, "READ");
      esp_http_client_close(client);
      esp_http_client_cleanup(client);
      heap_caps_free(window);
      return -1;
    }
    if (got == 0) {
      break;
    }

    window_len += got;
    window[window_len] = '\0';

    const char *p = window;
    const char *last_parsed = window;

    if (!found_games_array) {
      const char *g = strstr(p, "\"games\"");
      if (!g) g = strstr(p, "\"items\"");
      if (!g) g = strstr(p, "\"cartridges\"");

      if (g) {
        const char *bracket = strchr(g, '[');
        if (bracket) {
          found_games_array = true;
          p = bracket + 1;
          last_parsed = p;
        }
      } else {
        const char *s = p;
        while (*s && isspace((unsigned char)*s)) {
          s++;
        }
        if (*s == '[') {
          found_games_array = true;
          p = s + 1;
          last_parsed = p;
        } else {
          if (window_len > 15) {
            size_t keep = 15;
            memmove(window, window + window_len - keep, keep);
            window_len = keep;
            window[window_len] = '\0';
          }
          continue;
        }
      }
    }

    if (found_games_array) {
      while ((p = strchr(p, '{')) != NULL && game_count < STORE_MAX_GAMES) {
        const char *end = p;
        int depth = 0;
        while (*end) {
          if (*end == '{') depth++;
          else if (*end == '}') {
            depth--;
            if (depth == 0) break;
          }
          end++;
        }

        if (!*end) {
          break;
        }

        store_game_t g;
        memset(&g, 0, sizeof(g));
        g.id = json_string_dup(p, end, "id");
        if (g.id &&
            json_string_after(p, end, "title", g.title, sizeof(g.title)) == 0) {
          /* The store names a game's newest version latest_version; version
           * is the older name, read only when that is missing. */
          g.version = json_string_dup(p, end, "latest_version");
          if (!g.version) {
            g.version = json_string_dup(p, end, "version");
          }
          json_string_after(p, end, "summary", g.summary, sizeof(g.summary));
          json_arches_after(p, end, g.arch, sizeof(g.arch));
          json_array_strings_after(p, end, "tags", g.tags, sizeof(g.tags));

          int matches = 1;
          if (query && query[0]) {
            matches = contains_casefold(g.title, query) ||
                      contains_casefold(g.tags, query) ||
                      contains_casefold(g.id, query);
          }
          if (matches) {
            games[game_count++] = g;
          } else {
            store_game_release(&g);
          }
        } else {
          store_game_release(&g);
        }

        last_parsed = end + 1;
        p = end + 1;
        
        const char *check = p;
        while (*check && (isspace((unsigned char)*check) || *check == ',')) {
          check++;
        }
        if (*check == ']') {
          games_array_closed = true;
          break;
        }
      }

      size_t consumed = (size_t)(last_parsed - window);
      if (consumed > 0 && consumed <= window_len) {
        size_t remaining = window_len - consumed;
        memmove(window, last_parsed, remaining);
        window_len = remaining;
        window[window_len] = '\0';
      }
      const char *tail = window;
      while (*tail && (isspace((unsigned char)*tail) || *tail == ',')) {
        ++tail;
      }
      if (*tail == ']') {
        games_array_closed = true;
      }
    }

    vTaskDelay(pdMS_TO_TICKS(1));
  }

  if (game_count == STORE_MAX_GAMES) {
    truncated = true;
  }

  esp_http_client_close(client);
  esp_http_client_cleanup(client);
  heap_caps_free(window);

  if (invalid_catalog || (!truncated && (!found_games_array || !games_array_closed))) {
    store_games_clear();
    snprintf(status, status_len, "INVALID CATALOG");
    return -1;
  }

  ESP_LOGI(TAG, "catalog fetch ok: status=%d content_len=%d games=%d",
           http_status, content_len, game_count);
  snprintf(status, status_len, truncated ? "first %d shown" : "OK",
           STORE_MAX_GAMES);
  return 0;
}

static const char *current_arch(void) {
#if CONFIG_PRG32_DISPLAY_QEMU_RGB
  return PRG32_CART_ARCH_QEMU;
#else
  return PRG32_CART_ARCH_ESP32C6;
#endif
}

static int game_is_compatible(const store_game_t *game) {
  return game && strstr(game->arch, current_arch()) != NULL;
}

static int validate_download_header(const uint8_t *data, size_t len,
                                    char *status, size_t status_len) {
  if (!data || len < sizeof(prg32_cart_header_t)) {
    snprintf(status, status_len, "SHORT HEADER");
    return -1;
  }
  const prg32_cart_header_t *h = (const prg32_cart_header_t *)data;
  if (memcmp(h->magic, PRG32_CART_MAGIC, sizeof(h->magic)) != 0) {
    snprintf(status, status_len, "BAD MAGIC");
    return -1;
  }
  if (h->abi_major != PRG32_CART_ABI_MAJOR) {
    snprintf(status, status_len, "ABI MAJOR %u!=%u", (unsigned)h->abi_major,
             (unsigned)PRG32_CART_ABI_MAJOR);
    return -1;
  }
  uint32_t import_model = PRG32_IMPORT_MODEL_LEGACY_ABSOLUTE;
  if (h->header_size >= sizeof(prg32_cart_header_v2_t)) {
    if (len < sizeof(prg32_cart_header_v2_t)) {
      snprintf(status, status_len, "SHORT ABI");
      return -1;
    }
    const prg32_cart_header_v2_t *v2 = (const prg32_cart_header_v2_t *)data;
    import_model = v2->import_model;
    if (import_model == PRG32_IMPORT_MODEL_ABI_TABLE) {
      if (!PRG32_ABI_HASH_IS_COMPATIBLE(v2->abi_hash)) {
        snprintf(status, status_len, "ABI HASH");
        return -1;
      }
      uint32_t missing =
          v2->required_features & ~prg32_abi_table.provided_features;
      if (missing != 0u) {
        snprintf(status, status_len, "ABI FEAT 0x%lx", (unsigned long)missing);
        return -1;
      }
      if ((h->flags & PRG32_CART_FLAG_ABI_TABLE) == 0u) {
        snprintf(status, status_len, "ABI FLAG");
        return -1;
      }
      return 0;
    }
  }
  if (import_model == PRG32_IMPORT_MODEL_LEGACY_ABSOLUTE &&
      h->load_addr != PRG32_CART_LOAD_ADDR) {
    snprintf(status, status_len, "LEGACY REBUILD");
    return -1;
  }
  if (import_model != PRG32_IMPORT_MODEL_LEGACY_ABSOLUTE) {
    snprintf(status, status_len, "IMPORT MODEL");
    return -1;
  }
  return 0;
}

/* ---- The Store's own task ------------------------------------------------- */

/* A TLS handshake needs more stack than the main task has (about 4 KB): it
 * overflowed there on an ESP32-P4. The main task therefore waits while a
 * short-lived task does the network work, so the larger stack takes heap only
 * during a request (docs/hardware/memory.md#store-connections). */
#define STORE_TASK_STACK 6144

typedef struct {
  int (*work)(void *arg);
  void *arg;
  int result;
} store_job_t;

/* One job at a time: only the setup screens, on the main task, start one. */
static StaticSemaphore_t s_job_done_buffer;
static SemaphoreHandle_t s_job_done;

static void store_task(void *param) {
  store_job_t *job = param;
  job->result = job->work(job->arg);
  ESP_LOGI(TAG, "store task: %u of %u bytes of stack never used",
           (unsigned)uxTaskGetStackHighWaterMark(NULL), (unsigned)STORE_TASK_STACK);
  xSemaphoreGive(s_job_done);
  vTaskDelete(NULL);
}

/* Runs work(arg) on the Store task and returns its result; -1 with "NO MEM"
 * in status when the task cannot start. */
static int run_on_store_task(int (*work)(void *arg), void *arg, char *status,
                             size_t status_len) {
  if (!s_job_done) {
    s_job_done = xSemaphoreCreateBinaryStatic(&s_job_done_buffer);
  }
  store_job_t job = {.work = work, .arg = arg, .result = -1};
  if (xTaskCreate(store_task, "prg32_store", STORE_TASK_STACK, &job,
                  uxTaskPriorityGet(NULL), NULL) != pdPASS) {
    snprintf(status, status_len, "NO MEM");
    return -1;
  }
  xSemaphoreTake(s_job_done, portMAX_DELAY);
  return job.result;
}

typedef struct {
  const char *base_url;
  const char *query;
  char *status;
  size_t status_len;
} catalog_request_t;

static int catalog_work(void *arg) {
  const catalog_request_t *r = arg;
  return fetch_catalog_blocking(r->base_url, r->query, r->status, r->status_len);
}

static int fetch_catalog(const char *base_url, const char *query, char *status,
                         size_t status_len) {
  catalog_request_t request = {base_url, query, status, status_len};
  return run_on_store_task(catalog_work, &request, status, status_len);
}

/* Download a game into a cartridge slot, or, when slot is
 * STORE_DEST_SD, onto the microSD card as PRG32/CARTS/<id>.prg32 (sd_file
 * gets that name). A slot is written as the bytes arrive
 * (prg32_cart_stream_*); the card gets the whole image at once, after it has
 * been checked, so a download that fails leaves the card as it was. */
static int stream_download_blocking(const char *base_url, const store_game_t *game,
                                    uint8_t slot, char *sd_file, size_t sd_file_len,
                                    char *status, size_t status_len) {
  const bool to_sd = slot == STORE_DEST_SD;
  /* Sized to fit, so that a long id reaches the store whole. */
  const char *version =
      game->version && game->version[0] ? game->version : "latest";
  int url_len = snprintf(NULL, 0, STORE_DOWNLOAD_URL_FORMAT, base_url, game->id, current_arch(),
                         version);
  char *url = url_len > 0 ? heap_caps_malloc((size_t)url_len + 1, MALLOC_CAP_8BIT)
                          : NULL;
  if (!url) {
    snprintf(status, status_len, "NO MEM");
    return -1;
  }
  snprintf(url, (size_t)url_len + 1, STORE_DOWNLOAD_URL_FORMAT, base_url, game->id, current_arch(),
           version);
  esp_http_client_config_t config = {
      .url = url,
      .method = HTTP_METHOD_GET,
      .timeout_ms = PRG32_STORE_HTTP_TIMEOUT_MS,
      .crt_bundle_attach = esp_crt_bundle_attach,
  };
  esp_http_client_handle_t client = esp_http_client_init(&config);
  /* The client keeps its own copy of the URL. */
  heap_caps_free(url);
  if (!client) {
    snprintf(status, status_len, "CLIENT");
    return -1;
  }
  if (to_sd && prg32_sd_cart_file_name(game->id, sd_file, sd_file_len) != 0) {
    snprintf(status, status_len, "BAD NAME");
    esp_http_client_cleanup(client);
    return -1;
  }
  if (esp_http_client_open(client, 0) != ESP_OK) {
    esp_http_client_cleanup(client);
    snprintf(status, status_len, "TIMEOUT");
    return -1;
  }
  int rc = -1;
  uint8_t *chunk = NULL;
  /* The whole image, for the microSD card: in PSRAM on the ESP32-P4. */
  uint8_t *image = NULL;
  size_t offset = 0;
  size_t header_len = 0;
  int content_len = esp_http_client_fetch_headers(client);
  int http_status = esp_http_client_get_status_code(client);
  size_t dest_size = to_sd ? PRG32_CART_MAX_SIZE : prg32_cart_slot_size(slot);
  if (http_status < 200 || http_status >= 300) {
    snprintf(status, status_len, "%d", http_status);
    goto done;
  }
  if (content_len <= 0 || (size_t)content_len > PRG32_CART_MAX_SIZE ||
      (size_t)content_len > dest_size) {
    snprintf(status, status_len, "TOO LARGE");
    goto done;
  }
  chunk = heap_caps_malloc(PRG32_STORE_CHUNK_BYTES, MALLOC_CAP_8BIT);
  if (to_sd) {
    image = prg32_port_malloc_large((size_t)content_len);
  }
  if (!chunk || (to_sd && !image)) {
    snprintf(status, status_len, "NO MEM");
    goto done;
  }
  while (header_len < sizeof(prg32_cart_header_v2_t) &&
         header_len < (size_t)content_len) {
    int read = esp_http_client_read(client, (char *)chunk + header_len,
                                    PRG32_STORE_CHUNK_BYTES - header_len);
    if (read <= 0) {
      snprintf(status, status_len, "TIMEOUT");
      goto done;
    }
    header_len += (size_t)read;
  }
  if (validate_download_header(chunk, header_len, status, status_len) != 0) {
    goto done;
  }
  if (to_sd) {
    memcpy(image, chunk, header_len);
  } else if (prg32_cart_stream_begin(slot, (size_t)content_len) != 0 ||
             prg32_cart_stream_write(slot, 0, chunk, header_len) != 0) {
    snprintf(status, status_len, "%s", prg32_cart_last_error());
    goto done;
  }
  offset = header_len;
  while (offset < (size_t)content_len) {
    int read =
        esp_http_client_read(client, (char *)chunk, PRG32_STORE_CHUNK_BYTES);
    if (read <= 0) {
      snprintf(status, status_len, "TIMEOUT");
      goto done;
    }
    if (to_sd) {
      if ((size_t)read > (size_t)content_len - offset) {
        snprintf(status, status_len, "TOO LARGE");
        goto done;
      }
      memcpy(image + offset, chunk, (size_t)read);
    } else if (prg32_cart_stream_write(slot, offset, chunk, (size_t)read) != 0) {
      snprintf(status, status_len, "%s", prg32_cart_last_error());
      goto done;
    }
    offset += (size_t)read;
    vTaskDelay(pdMS_TO_TICKS(1));
  }
  if (to_sd) {
    /* Checked as a load would check it before it is written. */
    if (prg32_sd_cart_save(sd_file, image, offset) != 0) {
      snprintf(status, status_len, "%s", prg32_sd_last_error());
      goto done;
    }
    ESP_LOGI(TAG, "downloaded %s to the microSD card as %s", game->id, sd_file);
  } else {
    if (prg32_cart_stream_end(slot, offset) != 0) {
      snprintf(status, status_len, "%s", prg32_cart_last_error());
      goto done;
    }
    ESP_LOGI(TAG, "downloaded %s to cart%u", game->id, (unsigned)slot);
  }
  snprintf(status, status_len, "OK");
  rc = 0;
done:
  heap_caps_free(chunk);
  free(image);
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
  return rc;
}

typedef struct {
  const char *base_url;
  const store_game_t *game;
  uint8_t slot;
  char *sd_file;
  size_t sd_file_len;
  char *status;
  size_t status_len;
} download_request_t;

static int download_work(void *arg) {
  const download_request_t *r = arg;
  return stream_download_blocking(r->base_url, r->game, r->slot, r->sd_file,
                                  r->sd_file_len, r->status, r->status_len);
}

static int stream_download(const char *base_url, const store_game_t *game,
                           uint8_t slot, char *sd_file, size_t sd_file_len,
                           char *status, size_t status_len) {
  download_request_t request = {base_url, game,   slot,      sd_file,
                                sd_file_len, status, status_len};
  return run_on_store_task(download_work, &request, status, status_len);
}

int prg32_store_download(const char *base_url, const char *id, const char *version,
                         int slot, char *status, size_t status_len) {
  /* On the caller's task, which has the stack for TLS (prg32_web.c): the Store
   * task serves the main task only.
   * The entry only lends its strings to the download: it is not freed. */
  store_game_t game = {.id = (char *)id, .version = (char *)version};
  char sd_file[PRG32_SD_CART_NAME_MAX + 1] = "";
  return stream_download_blocking(base_url, &game,
                                  slot < 0 ? STORE_DEST_SD : (uint8_t)slot, sd_file,
                                  sizeof(sd_file), status, status_len);
}

static void draw_store_list(int selected, int page, const char *note) {
  int pages =
      game_count > 0 ? (game_count + STORE_PAGE_SIZE - 1) / STORE_PAGE_SIZE : 1;
  char line[48];
  prg32_gfx_clear(PRG32_COLOR_BLACK);
  snprintf(line, sizeof(line), "BROWSE STORE  [page %d/%d]", page + 1, pages);
  prg32_gfx_text8(8, 8, line, PRG32_COLOR_WHITE, 0);
  /* The header row holds BACK (selected -2) and SEARCH (selected -1). */
  prg32_gfx_text8(8, 26, selected == -2 ? "> BACK" : "  BACK",
                  selected == -2 ? PRG32_COLOR_GREEN : PRG32_COLOR_CYAN, 0);
  prg32_gfx_text8(80, 26, selected == -1 ? "> SEARCH" : "  SEARCH",
                  selected == -1 ? PRG32_COLOR_GREEN : PRG32_COLOR_CYAN, 0);
  int start = page * STORE_PAGE_SIZE;
  for (int i = 0; i < STORE_PAGE_SIZE && start + i < game_count; ++i) {
    const store_game_t *g = &games[start + i];
    int idx = start + i;
    /* The row has room for 24 characters of title. */
    snprintf(line, sizeof(line), "%c %-24.24s %.8s", idx == selected ? '>' : ' ',
             g->title, g->version ? g->version : "");
    /* Eight 16-pixel rows end at y=164, above the note and the hint row. */
    prg32_gfx_text8(
        8, 44 + i * 16, line,
        game_is_compatible(g) ? PRG32_COLOR_WHITE : PRG32_COLOR_YELLOW, 0);
  }
  if (note && note[0]) {
    prg32_gfx_text8(8, 172, note, PRG32_COLOR_YELLOW, 0);
  }
  prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "U/D MOVE L/R PAGE SELECT/A OPEN B BACK",
                  PRG32_COLOR_CYAN, 0);
  prg32_gfx_present();
}

/* One game's page: choose a slot, or the microSD card after the last one, and
 * download. Returns 1 to leave the store for the PRG32 SETUP main menu (with
 * the game loaded when the player chose RUN NOW), 0 to go back to the
 * catalog list. */
static int run_detail(const char *base_url, int index) {
  uint8_t slot = 0;
  /* Every slot, and the microSD card when the firmware has one. */
  const uint8_t dest_count =
      (uint8_t)(PRG32_CART_SLOT_COUNT + (prg32_sd_built() ? 1 : 0));
  char sd_file[PRG32_SD_CART_NAME_MAX + 1] = "";
  const store_game_t *g = &games[index];
  prg32_input_wait_released(MENU_ACCEPT | MENU_CANCEL);
  while (1) {
    if (prg32_setup_interrupted()) {
      return 0;
    }
    char line[48];
    uint16_t action_color =
        game_is_compatible(g) ? PRG32_COLOR_CYAN : PRG32_COLOR_YELLOW;
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    snprintf(line, sizeof(line), "%.24s  v%.10s", g->title,
             g->version ? g->version : "?");
    prg32_gfx_text8(8, 8, line, PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, 36, g->summary, PRG32_COLOR_CYAN, 0);
    snprintf(line, sizeof(line), "Architectures: %s",
             game_is_compatible(g) ? current_arch() : "(none)");
    prg32_gfx_text8(8, 96, line, action_color, 0);
    if (slot == STORE_DEST_SD) {
      snprintf(line, sizeof(line), "To: MICROSD CARD");
    } else {
      snprintf(line, sizeof(line), "Slot: cart%u", (unsigned)slot);
    }
    prg32_gfx_text8(8, 126, line, PRG32_COLOR_WHITE, 0);
    if (!game_is_compatible(g)) {
      prg32_gfx_text8(8, 154, "NOT COMPATIBLE WITH THIS FIRMWARE",
                      PRG32_COLOR_YELLOW, 0);
    }
    prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "U/D SLOT SELECT DOWNLOAD  B BACK", action_color,
                    0);
    prg32_gfx_present();
    uint32_t input = prg32_input_menu_live();
    if (input & PRG32_BTN_UP) {
      slot = (uint8_t)((slot + dest_count - 1) % dest_count);
      prg32_input_wait_released(PRG32_BTN_UP);
    } else if (input & PRG32_BTN_DOWN) {
      slot = (uint8_t)((slot + 1) % dest_count);
      prg32_input_wait_released(PRG32_BTN_DOWN);
    } else if (input & MENU_CANCEL) {
      prg32_input_wait_released(MENU_CANCEL);
      return 0;
    } else if ((input & MENU_ACCEPT) && game_is_compatible(g)) {
      char status[48];
      if (slot == STORE_DEST_SD && !prg32_sd_mounted()) {
        wait_and_show("READING CARD...", 10);
        if (prg32_sd_mount() != 0) {
          snprintf(status, sizeof(status), "MICROSD: %s", prg32_sd_status());
          store_notice(status, 0);
          continue;
        }
      }
      wait_and_show("DOWNLOADING...", 10);
      if (stream_download(base_url, g, slot, sd_file, sizeof(sd_file), status,
                          sizeof(status)) == 0) {
        store_notice("INSTALLED", 2000);
        /* Wait for the DOWNLOAD press to end, so it cannot count as a choice
         * on this screen. */
        prg32_input_wait_released(MENU_ACCEPT | MENU_CANCEL);
        while (1) {
          if (prg32_setup_interrupted()) {
            return 0;
          }
          /* The key hints sit right under the message: rows below y=200 are
           * outside the drawn game area on some targets. */
          char where[48];
          if (slot == STORE_DEST_SD) {
            snprintf(where, sizeof(where), "on the microSD card");
          } else {
            snprintf(where, sizeof(where), "in slot cart%u", (unsigned)slot);
          }
          prg32_gfx_clear(PRG32_COLOR_BLACK);
          prg32_gfx_text8(8, 8, "INSTALLED", PRG32_COLOR_GREEN, 0);
          prg32_gfx_text8(8, 24, where, PRG32_COLOR_WHITE, 0);
          prg32_gfx_text8(8, 48, "START/SELECT  MAIN MENU", PRG32_COLOR_CYAN, 0);
          prg32_gfx_text8(8, 64, "A             RUN NOW", PRG32_COLOR_CYAN, 0);
          prg32_gfx_text8(8, 80, "B             BACK", PRG32_COLOR_CYAN, 0);
          prg32_gfx_present();
          uint32_t run_input = prg32_input_menu_live();
          if (run_input & PRG32_BTN_SELECT) {
            /* START and SELECT are the same key: leave the store for the
             * PRG32 SETUP main menu, where RUN CARTRIDGE lists the new game. */
            prg32_input_wait_released(PRG32_BTN_SELECT);
            return 1;
          }
          if (slot == STORE_DEST_SD && (run_input & PRG32_BTN_A)) {
            /* Run it from the card, as MICROSD CARD in setup does. */
            prg32_input_wait_released(PRG32_BTN_A);
            if (prg32_sd_cart_run(sd_file) != 0) {
              store_notice(prg32_sd_last_error(), 0);
            }
            return 1;
          }
          if (run_input & PRG32_BTN_A) {
            prg32_input_wait_released(PRG32_BTN_A);
            prg32_cart_select_slot(slot);
            return 1;
          }
          if (run_input & MENU_CANCEL) {
            prg32_input_wait_released(MENU_CANCEL);
            break;
          }
          vTaskDelay(pdMS_TO_TICKS(10));
        }
      } else {
        char msg[64];
        snprintf(msg, sizeof(msg), "FAILED: %s", status);
        store_notice(msg, 0);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void prg32_setup_store_run(void) {
  int choice = 0;
  static const char *const items[] = {
      "AUTO-DISCOVER",
      "MANUAL ENTRY",
      "CLEAR SAVED URL",
      "BACK",
  };
  prg32_input_wait_released(MENU_ACCEPT | MENU_CANCEL);
  while (1) {
    char current[PRG32_STORE_URL_MAX_LEN];
    int has_current = prg32_store_url_resolve(current, sizeof(current)) == 0;
    uint32_t last = prg32_input_menu_live();
    while (1) {
      if (prg32_setup_interrupted()) {
        return;
      }
      uint32_t input = prg32_input_menu_live();
      if ((input & PRG32_BTN_UP) && !(last & PRG32_BTN_UP) && choice > 0) {
        choice--;
      }
      if ((input & PRG32_BTN_DOWN) && !(last & PRG32_BTN_DOWN) && choice < 3) {
        choice++;
      }
      if ((input & MENU_CANCEL) && !(last & MENU_CANCEL)) {
        prg32_input_wait_released(MENU_CANCEL);
        return;
      }
      if ((input & MENU_ACCEPT) && !(last & MENU_ACCEPT)) {
        prg32_input_wait_released(MENU_ACCEPT);
        if (choice == 0) {
          char found[PRG32_STORE_URL_MAX_LEN];
          wait_and_show("SCANNING...", 10);
          if (prg32_store_discover(found, sizeof(found)) == 0) {
            while (1) {
              if (prg32_setup_interrupted()) {
                return;
              }
              uint32_t save_input = prg32_input_menu_live();
              prg32_gfx_clear(PRG32_COLOR_BLACK);
              prg32_gfx_text8(8, 8, "CARTRIDGE STORE", PRG32_COLOR_WHITE, 0);
              prg32_gfx_text8(8, 40, "FOUND:", PRG32_COLOR_GREEN, 0);
              prg32_gfx_text8(8, 58, found, PRG32_COLOR_WHITE, 0);
              prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "SELECT SAVE  B DISCARD",
                              PRG32_COLOR_CYAN, 0);
              prg32_gfx_present();
              if (save_input & PRG32_BTN_SELECT) {
                prg32_store_url_set(found);
                prg32_input_wait_released(MENU_ACCEPT);
                store_notice("SAVED", 1000);
                break;
              }
              if (save_input & MENU_CANCEL) {
                prg32_input_wait_released(MENU_CANCEL);
                break;
              }
              vTaskDelay(pdMS_TO_TICKS(10));
            }
          } else {
            store_notice("NOT FOUND", 0);
          }
          break;
        }
        if (choice == 1) {
          char url[PRG32_STORE_URL_MAX_LEN] = "";
          if (prg32_text_input(url, sizeof(url), "STORE URL") >= 0 && url[0]) {
            normalize_store_url(url, sizeof(url));
            if (prg32_store_url_set(url) == 0) {
              store_notice("SAVED", 1000);
            } else {
              store_notice("SAVE FAILED", 0);
            }
          }
          break;
        }
        if (choice == 2) {
          prg32_store_url_clear();
          store_notice("CLEARED", 1000);
          break;
        }
        return;
      }
      prg32_gfx_clear(PRG32_COLOR_BLACK);
      prg32_gfx_text8(8, 8, "CARTRIDGE STORE", PRG32_COLOR_WHITE, 0);
      for (int i = 0; i < 4; ++i) {
        int y = 42 + i * 18;
        prg32_gfx_text8(8, y, i == choice ? ">" : " ", PRG32_COLOR_GREEN, 0);
        prg32_gfx_text8(24, y, items[i], PRG32_COLOR_WHITE, 0);
      }
      prg32_gfx_text8(8, 144, "CURRENT:", PRG32_COLOR_YELLOW, 0);
      prg32_gfx_text8(8, 162, has_current ? current : "(not configured)",
                      PRG32_COLOR_CYAN, 0);
      prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "UP/DOWN MOVE  SELECT/A OK  B BACK",
                      PRG32_COLOR_CYAN, 0);
      prg32_gfx_present();
      last = input;
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
}

void prg32_setup_store_browse_run(void) {
  prg32_wifi_scores_init();
  prg32_scores_api_start();
  char url[PRG32_STORE_URL_MAX_LEN];
  if (prg32_store_url_resolve(url, sizeof(url)) != 0) {
#ifdef PRG32_STORE_SERVER_URL
    snprintf(url, sizeof(url), "%s", PRG32_STORE_SERVER_URL);
    prg32_store_url_set(url);
#else
    store_notice("CONFIGURE STORE FIRST", 0);
    return;
#endif
  }
  /* No network interface yet (QEMU starts its Ethernet only when a game joins
   * multiplayer): an HTTP request would reach a TCP/IP stack that was never
   * started and abort the firmware. */
  if (esp_netif_get_nr_of_ifs() == 0) {
    store_notice("UNAVAILABLE: NO NETWORK", 0);
    return;
  }
  char status[32];
  if (store_buffers_alloc(status, sizeof(status)) != 0) {
    char msg[48];
    snprintf(msg, sizeof(msg), "UNAVAILABLE: %s", status);
    store_notice(msg, 0);
    return;
  }
  wait_and_show("CONNECTING...", 10);
  if (fetch_catalog(url, NULL, status, sizeof(status)) != 0) {
    char msg[48];
    snprintf(msg, sizeof(msg), "UNAVAILABLE: %s", status);
    store_notice(msg, 0);
    goto done;
  }
  if (game_count == 0) {
    store_notice("NO GAMES", 0);
    goto done;
  }
  int selected = 0;
  int page = 0;
  const char *note = strcmp(status, "OK") == 0 ? "" : status;
  prg32_input_wait_released(MENU_ACCEPT | MENU_CANCEL);
  while (1) {
    if (prg32_setup_interrupted()) {
      goto done;
    }
    draw_store_list(selected, page, note);
    uint32_t input = prg32_input_menu_live();
    if (input & MENU_CANCEL) {
      prg32_input_wait_released(MENU_CANCEL);
      goto done;
    }
    if (input & PRG32_BTN_UP) {
      if (selected > 0) {
        selected--;
        page = selected / STORE_PAGE_SIZE;
      } else if (selected > -2) {
        selected--; /* game 0 -> SEARCH -> BACK */
      }
      prg32_input_wait_released(PRG32_BTN_UP);
    } else if (input & PRG32_BTN_DOWN) {
      if (selected == -2) {
        selected = -1;
      } else if (selected < 0 && game_count > 0) {
        selected = 0;
        page = 0;
      } else if (selected + 1 < game_count) {
        selected++;
        page = selected / STORE_PAGE_SIZE;
      }
      prg32_input_wait_released(PRG32_BTN_DOWN);
    } else if (input & PRG32_BTN_LEFT) {
      if (page > 0) {
        page--;
        selected = page * STORE_PAGE_SIZE;
      }
      prg32_input_wait_released(PRG32_BTN_LEFT);
    } else if (input & PRG32_BTN_RIGHT) {
      int pages = (game_count + STORE_PAGE_SIZE - 1) / STORE_PAGE_SIZE;
      if (page + 1 < pages) {
        page++;
        selected = page * STORE_PAGE_SIZE;
      }
      prg32_input_wait_released(PRG32_BTN_RIGHT);
    } else if (input & MENU_ACCEPT) {
      if (selected == -2) {
        prg32_input_wait_released(MENU_ACCEPT);
        goto done; /* BACK */
      }
      if (selected < 0) {
        char query[40] = "";
        if (prg32_text_input(query, sizeof(query), "SEARCH STORE") >= 0) {
          wait_and_show("SEARCHING...", 10);
          if (fetch_catalog(url, query, status, sizeof(status)) != 0) {
            note = "SEARCH FAILED";
          } else {
            selected = game_count > 0 ? 0 : -1;
            page = 0;
            note = query[0] ? "filtered" : "";
          }
        }
        prg32_input_wait_released(MENU_ACCEPT);
      } else if (run_detail(url, selected)) {
        goto done;
      } else {
        prg32_input_wait_released(MENU_ACCEPT);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }

done:
  store_buffers_free();
}
