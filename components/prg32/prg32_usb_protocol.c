#include "prg32_heap.h"
#include "prg32.h"
#include "prg32_config.h"
#include "prg32_port.h"
#include "prg32_save_host.h"
#include "prg32_audio_selftest_report.h"
#include "prg32_audio_stress_report.h"
#include "prg32_key_request.h"

#include "cJSON.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ESP32-C6 boards carry the protocol on the chip's USB Serial/JTAG port, and
 * so does the Olimex ESP32-P4-PC (profile olimex_none_esp32p4pc_lt8912b_es8311), whose USB-C
 * connector is that port: CONFIG_PRG32_PROTOCOL_USB_SERIAL_JTAG. The ESP32-P4
 * DEV-KIT carries it on UART0 through its USB-UART bridge. QEMU builds carry
 * it on UART0, mixed with keyboard bytes, on both the ESP32-C3 and the
 * ESP32-C6 machine: Espressif QEMU's ESP32-C6 USB Serial/JTAG model only
 * transmits (docs/usage/qemu.md), so Kconfig keeps the option off there. */
#if CONFIG_PRG32_PROTOCOL_USB_SERIAL_JTAG
#define PROTOCOL_ON_USB_SERIAL_JTAG 1
#else
#define PROTOCOL_ON_USB_SERIAL_JTAG 0
#endif

#if PROTOCOL_ON_USB_SERIAL_JTAG
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#else
#include "driver/uart_vfs.h"
#endif

#define PROTOCOL_VERSION 1u
#define PROTOCOL_MAX_PAYLOAD (16u * 1024u)
#define PROTOCOL_CHUNK_MAX 4096u
/* Measured worst case on 2026-10-29 (uploads, runs, and streaming a 5 KB
 * performance result): 2,712 bytes; the audio self-test over this link left
 * 2,216 of 4,608 free (2,392 used, evidence/phase-d-inc16-2026-12-05). 4,096
 * since 2026-12-07 (docs/hardware/memory.md#free-heap-while-playing). */
#define PROTOCOL_TASK_STACK 4096u
/* The USB Serial/JTAG driver drops received bytes that do not fit in its
 * ring, so the receive ring stays close to one 4,124-byte UPLOAD_DATA frame
 * while the protocol task drains it. */
#define PROTOCOL_RX_RING_BYTES 4096u
/* Console logs share the wire with protocol frames. Every reply frame is
 * written to the transmit ring in one call so log text can only land between
 * frames, never inside one; a frame must therefore fit in the ring. */
#define PROTOCOL_TX_RING_BYTES 1024u
#define PROTOCOL_TX_FRAME_MAX PROTOCOL_TX_RING_BYTES
/* RESULT_DATA chunk size: one header plus this payload fits in a frame. */
#define PROTOCOL_RESULT_CHUNK 768u
/* A frame that stops arriving for this long is abandoned so the decoder can
 * search for the next magic instead of consuming unrelated bytes. */
#define PROTOCOL_BYTE_TIMEOUT_MS 1000u
/* An upload that receives no frame for this long is cancelled, its partly
 * written slot is erased, and the device returns to setup. */
#define PROTOCOL_UPLOAD_IDLE_MS 10000u
#define PROTOCOL_RESULT_HOLD_MS 1200u
/* A full-screen present takes about 150 ms on the ILI9341, so progress is
 * redrawn at most this often while chunks keep arriving. */
#define PROTOCOL_PROGRESS_REDRAW_MS 200u

/* SAVE_DATA: a 12-byte position prefix and up to this many container bytes
 * fit in one reply frame. */
#define PROTOCOL_SAVE_CHUNK 960u
/* A save import that receives no chunk for this long is abandoned and its
 * buffer freed. Nothing was stored, so nothing has to be undone. */
#define PROTOCOL_SAVE_IMPORT_IDLE_MS 10000u
/* SAVE_LIST replies are cut to leave room for the closing fields. */
#define PROTOCOL_SAVE_LIST_MAX (PROTOCOL_TX_FRAME_MAX - 64u)

/* Joining a network waits this long for an address before the previous
 * Wi-Fi configuration is restored. */
#define PROTOCOL_WIFI_JOIN_TIMEOUT_MS 20000u

#if PRG32_WIFI_ENABLE
#define PROTOCOL_WIFI_CAPABILITY ",\"wifi\""
#define PROTOCOL_HAS_WIFI 1
#else
#define PROTOCOL_WIFI_CAPABILITY ""
#define PROTOCOL_HAS_WIFI 0
#endif

/* Header flag bit 0: final chunk on responses, restart on PERFORMANCE_GET. */
#define PROTOCOL_FLAG_FINAL 0x0001u
#define PROTOCOL_FLAG_RESTART 0x0001u
/* Header flag bit 1 on SAVE_IMPORT: this chunk repeats one whose reply was
 * lost. Without it, offset 0 always starts a new import. */
#define PROTOCOL_FLAG_RESEND 0x0002u

enum {
  MESSAGE_HELLO = 0x01,
  MESSAGE_UPLOAD_BEGIN = 0x02,
  MESSAGE_UPLOAD_DATA = 0x03,
  MESSAGE_UPLOAD_END = 0x04,
  MESSAGE_RUN = 0x05,
  MESSAGE_DEBUG = 0x06,
  MESSAGE_PERFORMANCE_GET = 0x07,
  MESSAGE_WIFI_SCAN = 0x08,
  MESSAGE_WIFI_SET = 0x09,
  MESSAGE_WIFI_FORGET = 0x0A,
  MESSAGE_KEY = 0x0B,
  MESSAGE_SAVE_LIST = 0x0C,
  MESSAGE_SAVE_EXPORT = 0x0D,
  MESSAGE_SAVE_IMPORT = 0x0E,
  MESSAGE_SAVE_DELETE = 0x0F,
  MESSAGE_AUDIO_SELFTEST = 0x10,
  MESSAGE_AUDIO_STRESS = 0x11,
  MESSAGE_TYPE = 0x12,
  MESSAGE_STATUS = 0x80,
  MESSAGE_RESULT_DATA = 0x81,
  MESSAGE_SAVE_DATA = 0x82,
};

typedef struct __attribute__((packed)) {
  uint8_t magic[8];
  uint8_t version;
  uint8_t type;
  uint16_t flags;
  uint32_t request_id;
  uint32_t payload_size;
  uint32_t payload_crc32;
} protocol_header_t;

typedef struct {
  bool active;
  uint8_t slot;
  size_t expected_size;
  size_t received_size;
  uint32_t expected_crc32;
  uint32_t running_crc32;
  uint32_t last_frame_ms;
  uint32_t last_draw_ms;
  char name[33];
  char command[16];
} upload_state_t;

/* A save import in progress: the whole container is collected in RAM and
 * validated before anything is written, then stored in one call. After it
 * is stored, `done` keeps the result so a host that lost the last reply and
 * resends the last chunk (flag PROTOCOL_FLAG_RESEND) gets the same answer
 * instead of storing the save twice. */
typedef struct {
  bool active;
  bool done;
  uint8_t *buffer;
  uint32_t total;
  uint32_t received;
  uint32_t last_chunk_crc32;
  uint32_t last_frame_ms;
  prg32_save_entry_t stored;
} save_import_state_t;

static const char *TAG = "prg32_usb";
static const uint8_t PROTOCOL_MAGIC[8] = {'P', 'R', 'G', '3', '2', 'I', 'O', 0};
static upload_state_t g_upload;
/* Read by the main loop and setup menu while the protocol task writes it. */
static volatile bool g_upload_busy;
static bool g_transport_ready;
static char *g_performance_json;
static size_t g_performance_offset;
static save_import_state_t g_save_import;

bool prg32_usb_protocol_busy(void) { return g_upload_busy; }

#if !PROTOCOL_ON_USB_SERIAL_JTAG
void prg32_qemu_input_feed(uint8_t byte);
#endif

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t size) {
  crc = ~crc;
  for (size_t index = 0; index < size; ++index) {
    crc ^= data[index];
    for (int bit = 0; bit < 8; ++bit) {
      uint32_t mask = -(crc & 1u);
      crc = (crc >> 1) ^ (0xedb88320u & mask);
    }
  }
  return ~crc;
}

static int transport_read(void *data, size_t size, TickType_t wait) {
#if PROTOCOL_ON_USB_SERIAL_JTAG
  return usb_serial_jtag_read_bytes(data, (uint32_t)size, wait);
#else
  return uart_read_bytes(UART_NUM_0, data, (uint32_t)size, wait);
#endif
}

/* Write one whole frame. The USB Serial/JTAG driver copies it into the
 * transmit ring in one step; the UART driver holds its transmit lock for the
 * whole call. Either way no console text can be inserted inside the frame. */
static bool transport_write_frame(const void *data, size_t size) {
#if PROTOCOL_ON_USB_SERIAL_JTAG
  return usb_serial_jtag_write_bytes(data, (uint32_t)size,
                                     pdMS_TO_TICKS(2000)) == (int)size;
#else
  return uart_write_bytes(UART_NUM_0, data, size) == (int)size;
#endif
}

/* Read exactly size bytes of one frame. A silent gap longer than
 * PROTOCOL_BYTE_TIMEOUT_MS abandons the frame. */
static bool read_exact(void *data, size_t size) {
  uint8_t *output = data;
  size_t received = 0;
  while (received < size) {
    int count = transport_read(output + received, size - received,
                               pdMS_TO_TICKS(PROTOCOL_BYTE_TIMEOUT_MS));
    if (count <= 0) {
      return false;
    }
    received += (size_t)count;
  }
  return true;
}

static void send_frame(uint8_t type, uint16_t flags, uint32_t request_id,
                       const void *payload, size_t payload_size) {
  size_t frame_size = sizeof(protocol_header_t) + payload_size;
  if (frame_size > PROTOCOL_TX_FRAME_MAX) {
    ESP_LOGE(TAG, "reply frame of %u bytes exceeds %u", (unsigned)frame_size,
             (unsigned)PROTOCOL_TX_FRAME_MAX);
    return;
  }
  uint8_t *frame = malloc(frame_size);
  if (!frame) {
    return;
  }
  protocol_header_t header = {
      .version = PROTOCOL_VERSION,
      .type = type,
      .flags = flags,
      .request_id = request_id,
      .payload_size = (uint32_t)payload_size,
      .payload_crc32 = crc32_update(0, payload, payload_size),
  };
  memcpy(header.magic, PROTOCOL_MAGIC, sizeof(header.magic));
  memcpy(frame, &header, sizeof(header));
  if (payload_size > 0) {
    memcpy(frame + sizeof(header), payload, payload_size);
  }
  transport_write_frame(frame, frame_size);
  free(frame);
}

static void send_status(uint32_t request_id, bool ok, const char *message) {
  cJSON *root = cJSON_CreateObject();
  if (!root) {
    return;
  }
  cJSON_AddBoolToObject(root, "ok", ok);
  cJSON_AddStringToObject(root, ok ? "message" : "error",
                         message ? message : "");
  char *json = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if (json) {
    send_frame(MESSAGE_STATUS, PROTOCOL_FLAG_FINAL, request_id, json,
               strlen(json));
    cJSON_free(json);
  }
}

/* "cart0".."cartN-1" (N = PRG32_CART_SLOT_COUNT: 8, or 32 on the ESP32-P4)
 * to the slot number; -1 for anything else, "cart08" included. */
static int slot_from_name(const char *name) {
  if (!name || strncmp(name, "cart", 4) != 0) {
    return -1;
  }
  const char *digits = name + 4;
  size_t length = strlen(digits);
  if (length < 1 || length > 2 || (length == 2 && digits[0] == '0')) {
    return -1;
  }
  int slot = 0;
  for (size_t i = 0; i < length; ++i) {
    if (digits[i] < '0' || digits[i] > '9') {
      return -1;
    }
    slot = slot * 10 + (digits[i] - '0');
  }
  return slot < PRG32_CART_SLOT_COUNT ? slot : -1;
}

static bool command_is_known(const char *command) {
  return strcmp(command, "store") == 0 || strcmp(command, "run") == 0 ||
         strcmp(command, "debug") == 0 ||
         strcmp(command, "performance") == 0;
}

static unsigned upload_percent(void) {
  if (g_upload.expected_size == 0) {
    return 0;
  }
  unsigned percent =
      (unsigned)(g_upload.received_size * 100u / g_upload.expected_size);
  return percent > 100 ? 100 : percent;
}

static void draw_upload_screen(const char *status, uint16_t color) {
  char slot_line[48];
  char progress_line[48];
  unsigned progress = upload_percent();
  snprintf(slot_line, sizeof(slot_line), "TARGET: cart%u", g_upload.slot);
  snprintf(progress_line, sizeof(progress_line), "%u%%  %lu / %lu bytes",
           progress, (unsigned long)g_upload.received_size,
           (unsigned long)g_upload.expected_size);

  prg32_gfx_lock();
  prg32_gfx_set_fullscreen(1);
  prg32_gfx_clear(PRG32_COLOR_BLACK);
  prg32_gfx_text8(8, 12, "USB CARTRIDGE UPLOAD", PRG32_COLOR_WHITE, 0);
  prg32_gfx_text8(8, 42, g_upload.name, PRG32_COLOR_CYAN, 0);
  prg32_gfx_text8(8, 62, slot_line, PRG32_COLOR_YELLOW, 0);
  prg32_gfx_rect(16, 104, 288, 20, PRG32_COLOR_WHITE);
  if (progress > 0) {
    prg32_gfx_rect(19, 107, (282 * (int)progress) / 100, 14,
                   PRG32_COLOR_GREEN);
  }
  prg32_gfx_text8(8, 138, progress_line, PRG32_COLOR_WHITE, 0);
  prg32_gfx_text8(8, 174, status ? status : "UPLOADING...", color, 0);
  prg32_gfx_present();
  prg32_gfx_unlock();
  g_upload.last_draw_ms = prg32_ticks_ms();
}

/* Leave the upload screen and hand control back to the main loop. */
static void upload_release(bool open_setup) {
  g_upload.active = false;
  g_upload_busy = false;
  if (open_setup) {
    prg32_setup_request();
  }
}

/* Show a failure, erase the incomplete slot so setup never lists a partial
 * image, and return to setup. Used for every failure after the erase began. */
static void upload_fail(uint32_t request_id, const char *screen_text,
                        const char *error) {
  draw_upload_screen(screen_text, PRG32_COLOR_RED);
  if (request_id != 0) {
    send_status(request_id, false, error);
  }
  ESP_LOGW(TAG, "upload to cart%u failed: %s", g_upload.slot, error);
  prg32_cart_erase_slot(g_upload.slot);
  vTaskDelay(pdMS_TO_TICKS(PROTOCOL_RESULT_HOLD_MS));
  upload_release(true);
}

static const char *json_string(cJSON *root, const char *name) {
  cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
  return cJSON_IsString(item) ? item->valuestring : NULL;
}

static bool json_u32(cJSON *root, const char *name, uint32_t *value) {
  cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
  if (!cJSON_IsNumber(item) || item->valuedouble < 0 ||
      item->valuedouble > 4294967295.0) {
    return false;
  }
  *value = (uint32_t)item->valuedouble;
  return true;
}

/* HELLO's `profile` is the pin profile ID the firmware was built for
 * (docs/usage/profiles.md#profile-ids), "qemu" on QEMU. */
static void handle_hello(uint32_t request_id) {
  char json[832];
  char keys[96] = "";
  for (int i = 0; i < PRG32_REMOTE_KEY_COUNT; ++i) {
    size_t used = strlen(keys);
    snprintf(keys + used, sizeof(keys) - used, "%s\"%s\"", i ? "," : "",
             prg32_controller_remote_name(i));
  }
  snprintf(json, sizeof(json),
           "{\"ok\":true,\"protocol\":\"prg32-io-1.0\","
           "\"capabilities\":[\"upload\",\"run\",\"performance\",\"keys\","
           "\"saves\",\"audio_selftest\",\"audio_stress\",\"type\"" PROTOCOL_WIFI_CAPABILITY "],\"keys\":[%s],"
           "\"debug_supported\":false,\"firmware\":\"%s\",\"target\":\"%s\","
           "\"profile\":\"%.63s\","
           "\"slots\":%u,\"max_chunk\":%u,\"max_payload\":%u,"
           "\"runtime\":{\"cart_ram_size\":%lu,\"cart_max_size\":%lu,"
           "\"cart_abi_major\":%u,\"cart_abi_minor\":%u,"
           "\"heap_free\":%lu,\"heap_largest\":%lu,"
           "\"psram_size\":%lu,\"psram_free\":%lu,"
           "\"uptime_ms\":%lu,\"reset_reason\":\"%s\"}}",
           keys, PRG32_FIRMWARE_VERSION, CONFIG_IDF_TARGET,
           CONFIG_PRG32_PIN_PROFILE_NAME,
           PRG32_CART_SLOT_COUNT,
           PROTOCOL_CHUNK_MAX, PROTOCOL_MAX_PAYLOAD,
           (unsigned long)prg32_cart_ram_size(),
           (unsigned long)PRG32_CART_MAX_SIZE, PRG32_CART_ABI_MAJOR,
           PRG32_CART_ABI_MINOR,
           (unsigned long)heap_caps_get_free_size(prg32_heap_caps(MALLOC_CAP_8BIT)),
           (unsigned long)heap_caps_get_largest_free_block(prg32_heap_caps(MALLOC_CAP_8BIT)),
           (unsigned long)prg32_port_psram_size(),
           (unsigned long)prg32_port_psram_free(),
           (unsigned long)(prg32_port_time_us() / 1000u),
           prg32_port_reset_reason());
  send_frame(MESSAGE_STATUS, PROTOCOL_FLAG_FINAL, request_id, json,
             strlen(json));
}

static void handle_upload_begin(uint32_t request_id, const uint8_t *payload,
                                size_t payload_size) {
  cJSON *root = cJSON_ParseWithLength((const char *)payload, payload_size);
  uint32_t image_size = 0;
  uint32_t image_crc32 = 0;
  const char *name = root ? json_string(root, "name") : NULL;
  const char *slot_name = root ? json_string(root, "slot") : NULL;
  const char *command = root ? json_string(root, "command") : NULL;
  int slot = slot_from_name(slot_name);
  if (!command) {
    command = "store";
  }
  if (!root || !name || !json_u32(root, "size", &image_size) ||
      !json_u32(root, "crc32", &image_crc32) || slot < 0 ||
      image_size == 0 || image_size > PRG32_CART_MAX_SIZE ||
      !command_is_known(command)) {
    cJSON_Delete(root);
    send_status(request_id, false, "invalid upload metadata");
    return;
  }
  /* Refuse before erasing anything: instruction debugging belongs to
   * PRG32-Qt, and hardware debugging uses USB Serial/JTAG with OpenOCD. */
  if (strcmp(command, "debug") == 0) {
    cJSON_Delete(root);
    send_status(request_id, false,
                "debug execution is available in PRG32-Qt only");
    return;
  }

  memset(&g_upload, 0, sizeof(g_upload));
  g_upload.active = true;
  g_upload.slot = (uint8_t)slot;
  g_upload.expected_size = image_size;
  g_upload.expected_crc32 = image_crc32;
  g_upload.last_frame_ms = prg32_ticks_ms();
  snprintf(g_upload.name, sizeof(g_upload.name), "%.32s", name);
  snprintf(g_upload.command, sizeof(g_upload.command), "%.15s", command);
  cJSON_Delete(root);

  /* Pause the main loop and setup menu before the running cartridge is
   * unloaded; prg32_cart_unload() waits for an update/draw call to finish. */
  g_upload_busy = true;
  prg32_cart_unload();
  /* A held remote key must not reach whatever runs after the upload. */
  prg32_controller_remote_release(UINT32_MAX);
  draw_upload_screen("ERASING SLOT...", PRG32_COLOR_YELLOW);
  if (prg32_cart_stream_begin(g_upload.slot, g_upload.expected_size) != 0) {
    draw_upload_screen(prg32_cart_last_error(), PRG32_COLOR_RED);
    send_status(request_id, false, prg32_cart_last_error());
    vTaskDelay(pdMS_TO_TICKS(PROTOCOL_RESULT_HOLD_MS));
    upload_release(true);
    return;
  }
  draw_upload_screen("UPLOADING...", PRG32_COLOR_CYAN);
  g_upload.last_frame_ms = prg32_ticks_ms();
  send_status(request_id, true, "upload accepted");
}

static void handle_upload_data(uint32_t request_id, const uint8_t *payload,
                               size_t payload_size) {
  if (!g_upload.active) {
    send_status(request_id, false, "no upload in progress");
    return;
  }
  if (payload_size < sizeof(uint32_t) ||
      payload_size - sizeof(uint32_t) > PROTOCOL_CHUNK_MAX ||
      payload_size == sizeof(uint32_t)) {
    send_status(request_id, false, "invalid upload chunk");
    return;
  }
  uint32_t offset = 0;
  memcpy(&offset, payload, sizeof(offset));
  const uint8_t *data = payload + sizeof(offset);
  size_t data_size = payload_size - sizeof(offset);
  char response[128];
  if ((size_t)offset + data_size == g_upload.received_size) {
    /* A host that lost the previous reply resends the same chunk. It is
     * already in flash and covered by the final CRC, so acknowledge it. */
    snprintf(response, sizeof(response),
             "{\"ok\":true,\"received\":%lu,\"total\":%lu}",
             (unsigned long)g_upload.received_size,
             (unsigned long)g_upload.expected_size);
    send_frame(MESSAGE_STATUS, PROTOCOL_FLAG_FINAL, request_id, response,
               strlen(response));
    return;
  }
  if (offset != g_upload.received_size ||
      data_size > g_upload.expected_size - g_upload.received_size) {
    send_status(request_id, false, "out-of-order upload chunk");
    return;
  }
  if (prg32_cart_stream_write(g_upload.slot, offset, data, data_size) != 0) {
    upload_fail(request_id, "FLASH WRITE FAILED", prg32_cart_last_error());
    return;
  }
  g_upload.running_crc32 =
      crc32_update(g_upload.running_crc32, data, data_size);
  g_upload.received_size += data_size;
  if (g_upload.received_size == g_upload.expected_size ||
      prg32_ticks_ms() - g_upload.last_draw_ms >= PROTOCOL_PROGRESS_REDRAW_MS) {
    draw_upload_screen("UPLOADING...", PRG32_COLOR_CYAN);
  }
  snprintf(response, sizeof(response),
           "{\"ok\":true,\"received\":%lu,\"total\":%lu}",
           (unsigned long)g_upload.received_size,
           (unsigned long)g_upload.expected_size);
  send_frame(MESSAGE_STATUS, PROTOCOL_FLAG_FINAL, request_id, response,
             strlen(response));
}

static void finish_upload(uint32_t request_id) {
  if (!g_upload.active) {
    send_status(request_id, false, "no upload in progress");
    return;
  }
  if (g_upload.received_size != g_upload.expected_size ||
      g_upload.running_crc32 != g_upload.expected_crc32) {
    upload_fail(request_id, "UPLOAD FAILED",
                "upload length or checksum mismatch");
    return;
  }
  if (prg32_cart_stream_end(g_upload.slot, g_upload.expected_size) != 0) {
    upload_fail(request_id, "INVALID CARTRIDGE", prg32_cart_last_error());
    return;
  }

  bool should_run = strcmp(g_upload.command, "run") == 0 ||
                    strcmp(g_upload.command, "performance") == 0;
  if (should_run && prg32_cart_select_slot(g_upload.slot) != 0) {
    /* The image is stored and verified; only starting it failed. Keep it so
     * the student can inspect it from setup. */
    draw_upload_screen("RUN FAILED", PRG32_COLOR_RED);
    send_status(request_id, false, prg32_cart_last_error());
    vTaskDelay(pdMS_TO_TICKS(PROTOCOL_RESULT_HOLD_MS));
    upload_release(true);
    return;
  }

  draw_upload_screen("UPLOAD SUCCESSFUL", PRG32_COLOR_GREEN);
  vTaskDelay(pdMS_TO_TICKS(PROTOCOL_RESULT_HOLD_MS));
  cJSON *response = cJSON_CreateObject();
  if (response) {
    char slot_name[8];
    snprintf(slot_name, sizeof(slot_name), "cart%u", g_upload.slot);
    cJSON_AddBoolToObject(response, "ok", true);
    cJSON_AddStringToObject(response, "name", g_upload.name);
    cJSON_AddStringToObject(response, "slot", slot_name);
    cJSON_AddNumberToObject(response, "size", (double)g_upload.expected_size);
    cJSON_AddBoolToObject(response, "running", should_run);
    char *json = cJSON_PrintUnformatted(response);
    cJSON_Delete(response);
    if (json) {
      send_frame(MESSAGE_STATUS, PROTOCOL_FLAG_FINAL, request_id, json,
                 strlen(json));
      cJSON_free(json);
    }
  }
  ESP_LOGI(TAG, "upload to cart%u complete (%s)", g_upload.slot,
           g_upload.command);
  upload_release(!should_run);
}

/* Called whenever no complete frame arrived: cancel an abandoned upload. */
static void check_upload_timeout(void) {
  if (g_upload.active &&
      prg32_ticks_ms() - g_upload.last_frame_ms > PROTOCOL_UPLOAD_IDLE_MS) {
    upload_fail(0, "UPLOAD TIMED OUT", "host stopped sending");
  }
}

static void handle_run(uint32_t request_id, const uint8_t *payload,
                       size_t payload_size, bool debug) {
  if (debug) {
    send_status(request_id, false,
                "debug execution is available in PRG32-Qt only");
    return;
  }
  if (g_upload.active) {
    send_status(request_id, false, "upload in progress");
    return;
  }
  cJSON *root = cJSON_ParseWithLength((const char *)payload, payload_size);
  int slot = root ? slot_from_name(json_string(root, "slot")) : -1;
  cJSON_Delete(root);
  /* A held remote key must not reach the newly selected cartridge. */
  prg32_controller_remote_release(UINT32_MAX);
  if (slot < 0 || prg32_cart_select_slot((uint8_t)slot) != 0) {
    send_status(request_id, false,
                slot < 0 ? "invalid cartridge slot" : prg32_cart_last_error());
    return;
  }
  send_status(request_id, true, "cartridge selected");
}

static void handle_performance_get(uint32_t request_id, uint16_t flags) {
  /* A restart request discards a transfer that an earlier host abandoned. */
  if ((flags & PROTOCOL_FLAG_RESTART) && g_performance_json) {
    prg32_performance_json_free(g_performance_json);
    g_performance_json = NULL;
    g_performance_offset = 0;
  }
  if (!g_performance_json) {
    g_performance_json = prg32_performance_json_alloc();
    g_performance_offset = 0;
  }
  if (!g_performance_json) {
    send_status(request_id, false, "performance results unavailable");
    return;
  }
  size_t total = strlen(g_performance_json);
  size_t remaining = total - g_performance_offset;
  size_t chunk = remaining < PROTOCOL_RESULT_CHUNK ? remaining
                                                   : PROTOCOL_RESULT_CHUNK;
  uint16_t response_flags = chunk == remaining ? PROTOCOL_FLAG_FINAL : 0;
  send_frame(MESSAGE_RESULT_DATA, response_flags, request_id,
             g_performance_json + g_performance_offset, chunk);
  g_performance_offset += chunk;
  if (g_performance_offset == total) {
    prg32_performance_json_free(g_performance_json);
    g_performance_json = NULL;
    g_performance_offset = 0;
  }
}

/* Add the stored network names (never passwords) to a reply. */
static void add_known_networks(cJSON *root) {
  char known[PRG32_WIFI_KNOWN_MAX][32];
  int count = prg32_wifi_known_networks(known, PRG32_WIFI_KNOWN_MAX);
  cJSON *list = cJSON_AddArrayToObject(root, "known");
  for (int i = 0; list && i < count; ++i) {
    cJSON_AddItemToArray(list, cJSON_CreateString(known[i]));
  }
}

static void add_connection(cJSON *root) {
  bool station = prg32_wifi_current_mode() == PRG32_WIFI_MODE_STA &&
                 strcmp(prg32_wifi_current_status(), "CONNECTED") == 0;
  cJSON_AddStringToObject(root, "connected",
                          station ? prg32_wifi_current_ssid() : "");
  cJSON_AddStringToObject(root, "ip", station ? prg32_wifi_current_ip() : "");
}

/* Send a reply object, removing the last network until the frame fits. */
static void send_wifi_reply(uint32_t request_id, cJSON *root) {
  cJSON *networks = cJSON_GetObjectItem(root, "networks");
  bool truncated = false;
  char *json = NULL;
  while (1) {
    cJSON_DeleteItemFromObject(root, "truncated");
    if (networks) {
      cJSON_AddBoolToObject(root, "truncated", truncated);
    }
    json = cJSON_PrintUnformatted(root);
    if (!json || strlen(json) + sizeof(protocol_header_t) <= PROTOCOL_TX_FRAME_MAX ||
        !networks || cJSON_GetArraySize(networks) == 0) {
      break;
    }
    cJSON_free(json);
    json = NULL;
    cJSON_DeleteItemFromArray(networks, cJSON_GetArraySize(networks) - 1);
    truncated = true;
  }
  if (json) {
    send_frame(MESSAGE_STATUS, PROTOCOL_FLAG_FINAL, request_id, json,
               strlen(json));
    cJSON_free(json);
  } else {
    send_status(request_id, false, "out of memory");
  }
}

static void handle_wifi_scan(uint32_t request_id) {
  prg32_wifi_network_t *networks =
      calloc(PRG32_WIFI_SCAN_MAX, sizeof(*networks));
  cJSON *root = cJSON_CreateObject();
  if (!networks || !root) {
    free(networks);
    cJSON_Delete(root);
    send_status(request_id, false, "out of memory");
    return;
  }
  char reason[48];
  int count = prg32_wifi_scan_networks(networks, PRG32_WIFI_SCAN_MAX, reason,
                                       sizeof(reason));
  if (count < 0) {
    free(networks);
    cJSON_Delete(root);
    send_status(request_id, false, reason);
    return;
  }
  char known[PRG32_WIFI_KNOWN_MAX][32];
  int known_count = prg32_wifi_known_networks(known, PRG32_WIFI_KNOWN_MAX);
  cJSON_AddBoolToObject(root, "ok", true);
  cJSON *list = cJSON_AddArrayToObject(root, "networks");
  for (int i = 0; list && i < count; ++i) {
    cJSON *item = cJSON_CreateObject();
    if (!item) {
      break;
    }
    bool is_known = false;
    for (int k = 0; k < known_count; ++k) {
      is_known = is_known || strcmp(known[k], networks[i].ssid) == 0;
    }
    cJSON_AddStringToObject(item, "ssid", networks[i].ssid);
    cJSON_AddNumberToObject(item, "rssi", networks[i].rssi);
    cJSON_AddNumberToObject(item, "channel", networks[i].channel);
    cJSON_AddStringToObject(item, "auth", networks[i].auth);
    cJSON_AddBoolToObject(item, "known", is_known);
    cJSON_AddItemToArray(list, item);
  }
  free(networks);
  add_known_networks(root);
  add_connection(root);
  send_wifi_reply(request_id, root);
  cJSON_Delete(root);
}

static void handle_wifi_set(uint32_t request_id, const uint8_t *payload,
                            size_t payload_size) {
  cJSON *request = cJSON_ParseWithLength((const char *)payload, payload_size);
  const char *ssid = request ? json_string(request, "ssid") : NULL;
  const char *password = request ? json_string(request, "password") : NULL;
  if (!ssid) {
    cJSON_Delete(request);
    send_status(request_id, false, "missing ssid");
    return;
  }
  char reason[48];
  int rc = prg32_wifi_connect_network(ssid, password ? password : "",
                                      PROTOCOL_WIFI_JOIN_TIMEOUT_MS, reason,
                                      sizeof(reason));
  /* The request held the password; clear it before releasing the memory. */
  if (password) {
    memset((char *)password, 0, strlen(password));
  }
  cJSON_Delete(request);
  if (rc != 0) {
    send_status(request_id, false, reason);
    return;
  }
  cJSON *root = cJSON_CreateObject();
  if (!root) {
    send_status(request_id, true, "connected");
    return;
  }
  cJSON_AddBoolToObject(root, "ok", true);
  add_connection(root);
  add_known_networks(root);
  send_wifi_reply(request_id, root);
  cJSON_Delete(root);
}

static void handle_wifi_forget(uint32_t request_id, const uint8_t *payload,
                               size_t payload_size) {
  cJSON *request = cJSON_ParseWithLength((const char *)payload, payload_size);
  const char *ssid = request ? json_string(request, "ssid") : NULL;
  int rc = ssid ? prg32_wifi_forget_network(ssid) : -1;
  cJSON_Delete(request);
  if (!ssid) {
    send_status(request_id, false, "missing ssid");
    return;
  }
  if (rc != 0) {
    send_status(request_id, false, "network is not stored");
    return;
  }
  cJSON *root = cJSON_CreateObject();
  if (!root) {
    send_status(request_id, true, "forgotten");
    return;
  }
  cJSON_AddBoolToObject(root, "ok", true);
  add_known_networks(root);
  add_connection(root);
  send_wifi_reply(request_id, root);
  cJSON_Delete(root);
}

/* Add every remote key that is currently down, by name, to a reply. */
static void handle_key(uint32_t request_id, const uint8_t *payload,
                       size_t payload_size) {
  /* The main loop is paused during an upload, so nothing would read the key. */
  if (g_upload.active) {
    send_status(request_id, false, "upload in progress");
    return;
  }
  /* The parser is shared with POST /api/key (prg32_key_request.c). */
  char reason[32];
  const char *error = prg32_key_request_apply((const char *)payload,
                                              payload_size, reason,
                                              sizeof(reason));
  if (error) {
    send_status(request_id, false, error);
    return;
  }

  cJSON *root = cJSON_CreateObject();
  if (!root) {
    send_status(request_id, true, "key accepted");
    return;
  }
  cJSON_AddBoolToObject(root, "ok", true);
  prg32_key_request_add_active(root);
  char *json = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if (json) {
    send_frame(MESSAGE_STATUS, PROTOCOL_FLAG_FINAL, request_id, json,
               strlen(json));
    cJSON_free(json);
  } else {
    send_status(request_id, true, "key accepted");
  }
}

/* TYPE (Phase E increment 5, docs/software/usb_protocol.md#type-messages):
 * {"text":"..."} queues characters for prg32_read_key(), whole or not at
 * all; the parser is in prg32_key_request.c. Unlike KEY it presses no
 * button, and the keys wait in the queue until a cartridge reads them. */
static void handle_type(uint32_t request_id, const uint8_t *payload,
                        size_t payload_size) {
  if (g_upload.active) {
    send_status(request_id, false, "upload in progress");
    return;
  }
  char reason[32];
  unsigned typed = 0;
  unsigned pending = 0;
  const char *error = prg32_type_request_apply(
      (const char *)payload, payload_size, reason, sizeof(reason), &typed,
      &pending);
  if (error) {
    send_status(request_id, false, error);
    return;
  }
  char json[64];
  snprintf(json, sizeof(json), "{\"ok\":true,\"typed\":%u,\"pending\":%u}",
           typed, pending);
  send_frame(MESSAGE_STATUS, PROTOCOL_FLAG_FINAL, request_id, json,
             strlen(json));
}

/* ---- Saves (docs/software/usb_protocol.md, "Save messages") ---- */

static const char *save_error_text(int rc) {
  switch (rc) {
  case PRG32_SAVE_ERR_INVALID:
    return "invalid save request";
  case PRG32_SAVE_ERR_NOT_FOUND:
    return "save not found";
  case PRG32_SAVE_ERR_QUOTA:
    return "save quota exceeded";
  case PRG32_SAVE_ERR_FULL:
    return "save storage full";
  case PRG32_SAVE_ERR_IO:
    return "save storage error";
  case PRG32_SAVE_ERR_UNAVAILABLE:
  default:
    return "save storage unavailable";
  }
}

static void send_json(uint32_t request_id, cJSON *root, const char *fallback) {
  char *json = root ? cJSON_PrintUnformatted(root) : NULL;
  if (json) {
    send_frame(MESSAGE_STATUS, PROTOCOL_FLAG_FINAL, request_id, json,
               strlen(json));
    cJSON_free(json);
  } else {
    send_status(request_id, false, fallback);
  }
}

static void add_save_entry(cJSON *object, const prg32_save_entry_t *entry) {
  cJSON_AddStringToObject(object, "app", entry->app_id);
  cJSON_AddNumberToObject(object, "slot", entry->slot);
  cJSON_AddNumberToObject(object, "size", entry->size);
  cJSON_AddNumberToObject(object, "schema", entry->schema);
  cJSON_AddNumberToObject(object, "sequence", entry->sequence);
  cJSON_AddNumberToObject(object, "timestamp", entry->timestamp);
}

/* AUDIO_SELFTEST (Phase D increment 15,
 * docs/software/usb_protocol.md#audio-self-test). An empty payload, or
 * {"start":0}, runs the engine's self-test scenarios (seconds; hosts allow
 * 120 s) and replies with the first outputs' SHA-256 that fit in a frame;
 * {"start":n} replies with the kept result from output n on, without running
 * again. "next" names the next page's start while outputs remain. */
static void handle_audio_selftest(uint32_t request_id, const uint8_t *payload,
                                  size_t payload_size) {
  cJSON *request = payload_size
                       ? cJSON_ParseWithLength((const char *)payload, payload_size)
                       : NULL;
  uint32_t start = 0;
  bool valid = !payload_size || request;
  if (valid && request && cJSON_GetObjectItemCaseSensitive(request, "start")) {
    valid = json_u32(request, "start", &start);
  }
  cJSON_Delete(request);
  if (!valid) {
    send_status(request_id, false, "invalid audio self-test request");
    return;
  }
  if (start == 0) {
    if (g_upload.active) {
      send_status(request_id, false, "upload in progress");
      return;
    }
    const char *error = prg32_audio_selftest_report_run();
    if (error) {
      send_status(request_id, false, error);
      return;
    }
  }
  char *json = prg32_audio_selftest_report_page(
      start, PROTOCOL_TX_FRAME_MAX - sizeof(protocol_header_t));
  if (!json) {
    send_status(request_id, false, "out of memory");
    return;
  }
  send_frame(MESSAGE_STATUS, PROTOCOL_FLAG_FINAL, request_id, json, strlen(json));
  free(json);
}

/* AUDIO_STRESS (Phase D increment 17,
 * docs/software/usb_protocol.md#audio-stress-test). {"seconds":n} starts a
 * run of n seconds (1 to 600) and returns at once; {"stop":true} asks a run
 * to stop early; an empty payload or {} only asks. Every reply is the run's
 * status, so a host polls with an empty payload until "state" is no longer
 * "running". */
static void handle_audio_stress(uint32_t request_id, const uint8_t *payload,
                                size_t payload_size) {
  cJSON *request = payload_size
                       ? cJSON_ParseWithLength((const char *)payload, payload_size)
                       : NULL;
  bool valid = !payload_size || request;
  bool start = false;
  uint32_t seconds = 0;
  bool stop = false;
  if (valid && request) {
    if (cJSON_GetObjectItemCaseSensitive(request, "seconds")) {
      start = true;
      valid = json_u32(request, "seconds", &seconds) && seconds != 0u;
    }
    stop = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(request, "stop"));
  }
  cJSON_Delete(request);
  if (!valid || (start && stop)) {
    send_status(request_id, false, "invalid audio stress request");
    return;
  }
  if (start) {
    if (g_upload.active) {
      send_status(request_id, false, "upload in progress");
      return;
    }
    const char *error = prg32_audio_stress_report_start(seconds);
    if (error) {
      send_status(request_id, false, error);
      return;
    }
  } else if (stop) {
    prg32_audio_stress_report_stop();
  }
  char *json = prg32_audio_stress_report_json();
  if (!json) {
    send_status(request_id, false, "out of memory");
    return;
  }
  send_frame(MESSAGE_STATUS, PROTOCOL_FLAG_FINAL, request_id, json, strlen(json));
  free(json);
}

/* Read "app" and "slot" from a request. */
static bool save_target(cJSON *request, const char **app, uint32_t *slot) {
  *app = request ? json_string(request, "app") : NULL;
  return *app && json_u32(request, "slot", slot);
}

/* SAVE_LIST {"start":n,"app":"..."}: one page of saves, as many as fit in a
 * frame; "next" names the index of the next page when there is one. */
static void handle_save_list(uint32_t request_id, const uint8_t *payload,
                             size_t payload_size) {
  cJSON *request = payload_size
                       ? cJSON_ParseWithLength((const char *)payload, payload_size)
                       : NULL;
  uint32_t start = 0;
  const char *filter = request ? json_string(request, "app") : NULL;
  if ((payload_size && !request) ||
      (request && cJSON_GetObjectItemCaseSensitive(request, "start") &&
       !json_u32(request, "start", &start))) {
    cJSON_Delete(request);
    send_status(request_id, false, "invalid save request");
    return;
  }
  prg32_save_usage_t usage;
  int rc = prg32_save_host_usage(&usage);
  if (rc != 0) {
    cJSON_Delete(request);
    send_status(request_id, false, save_error_text(rc));
    return;
  }
  cJSON *root = cJSON_CreateObject();
  cJSON *list = root ? cJSON_AddArrayToObject(root, "saves") : NULL;
  if (!list) {
    cJSON_Delete(root);
    cJSON_Delete(request);
    send_status(request_id, false, "out of memory");
    return;
  }
  cJSON_AddBoolToObject(root, "ok", true);
  cJSON_AddNumberToObject(root, "count", usage.count);
  cJSON_AddNumberToObject(root, "capacity", usage.capacity);
  cJSON_AddNumberToObject(root, "used", usage.used);
  cJSON_AddNumberToObject(root, "slots", PRG32_SAVE_SLOT_COUNT);
  cJSON_AddNumberToObject(root, "max_size", PRG32_SAVE_MAX_SIZE);
  cJSON_AddNumberToObject(root, "app_quota", PRG32_SAVE_APP_QUOTA);
  /* The store counters (Phase F increment 3), on the first page only. */
  prg32_save_stats_t stats;
  cJSON *store = start == 0 && prg32_save_host_stats(&stats) == 0
                     ? cJSON_AddObjectToObject(root, "store") : NULL;
  if (store) {
    cJSON_AddNumberToObject(store, "bank", stats.bank);
    cJSON_AddNumberToObject(store, "generation", stats.generation);
    cJSON_AddNumberToObject(store, "bank_size", stats.bank_size);
    cJSON_AddNumberToObject(store, "bank_end", stats.bank_end);
    cJSON_AddBoolToObject(store, "dirty", stats.dirty != 0u);
    cJSON_AddNumberToObject(store, "mounts", stats.mounts);
    cJSON_AddNumberToObject(store, "mount_us", stats.mount_us);
    cJSON_AddNumberToObject(store, "formats", stats.formats);
    cJSON_AddNumberToObject(store, "appends", stats.appends);
    cJSON_AddNumberToObject(store, "append_last_us", stats.append_last_us);
    cJSON_AddNumberToObject(store, "append_max_us", stats.append_max_us);
    cJSON_AddNumberToObject(store, "compactions", stats.compactions);
    cJSON_AddNumberToObject(store, "compact_last_us", stats.compact_last_us);
    cJSON_AddNumberToObject(store, "compact_max_us", stats.compact_max_us);
    cJSON_AddNumberToObject(store, "erase_last_us", stats.erase_last_us);
    cJSON_AddNumberToObject(store, "erase_max_us", stats.erase_max_us);
    cJSON_AddNumberToObject(store, "copied_last", stats.copied_last);
    cJSON_AddNumberToObject(store, "failures", stats.failures);
    cJSON_AddNumberToObject(store, "skipped", stats.skipped);
    cJSON_AddNumberToObject(store, "busy", stats.busy);
    cJSON_AddNumberToObject(store, "full_deletes", stats.full_deletes);
  }
  uint32_t next = UINT32_MAX;
  for (uint32_t index = start; index < usage.count; ++index) {
    prg32_save_entry_t entry;
    if (prg32_save_host_entry(index, &entry) != 0) {
      break;   /* a save was deleted meanwhile: the list ends here */
    }
    if (filter && strcmp(filter, entry.app_id) != 0) {
      continue;
    }
    cJSON *item = cJSON_CreateObject();
    if (!item) {
      next = index;
      break;
    }
    add_save_entry(item, &entry);
    cJSON_AddItemToArray(list, item);
    char *json = cJSON_PrintUnformatted(root);
    size_t length = json ? strlen(json) : SIZE_MAX;
    cJSON_free(json);
    if (length > PROTOCOL_SAVE_LIST_MAX) {
      cJSON_DeleteItemFromArray(list, cJSON_GetArraySize(list) - 1);
      next = index;
      break;
    }
  }
  if (next != UINT32_MAX) {
    cJSON_AddNumberToObject(root, "next", next);
  }
  cJSON_Delete(request);
  send_json(request_id, root, "out of memory");
  cJSON_Delete(root);
}

/* SAVE_EXPORT {"app","slot","offset","sequence"}: SAVE_DATA with the bytes of
 * the container from offset, after a 12-byte prefix (offset, total size,
 * sequence). A request naming a sequence is refused when the save changed. */
static void handle_save_export(uint32_t request_id, const uint8_t *payload,
                               size_t payload_size) {
  cJSON *request = cJSON_ParseWithLength((const char *)payload, payload_size);
  const char *app = NULL;
  uint32_t slot = 0;
  uint32_t offset = 0;
  uint32_t sequence = 0;
  bool want_sequence = request &&
                       cJSON_GetObjectItemCaseSensitive(request, "sequence");
  if (!save_target(request, &app, &slot) ||
      (cJSON_GetObjectItemCaseSensitive(request, "offset") &&
       !json_u32(request, "offset", &offset)) ||
      (want_sequence && !json_u32(request, "sequence", &sequence))) {
    cJSON_Delete(request);
    send_status(request_id, false, "invalid save request");
    return;
  }
  uint8_t *frame = malloc(3u * sizeof(uint32_t) + PROTOCOL_SAVE_CHUNK);
  if (!frame) {
    cJSON_Delete(request);
    send_status(request_id, false, "device out of memory");
    return;
  }
  prg32_save_entry_t entry;
  int rc = prg32_save_host_export(app, slot, offset,
                                  frame + 3u * sizeof(uint32_t),
                                  PROTOCOL_SAVE_CHUNK, &entry);
  cJSON_Delete(request);
  if (rc >= 0 && want_sequence && entry.sequence != sequence) {
    send_status(request_id, false, "save changed during export");
  } else if (rc >= 0) {
    uint32_t total = PRG32_SAVE_HEADER_SIZE + entry.size;
    uint32_t prefix[3] = {offset, total, entry.sequence};
    memcpy(frame, prefix, sizeof(prefix));
    bool final = offset + (uint32_t)rc == total;
    send_frame(MESSAGE_SAVE_DATA, final ? PROTOCOL_FLAG_FINAL : 0, request_id,
               frame, sizeof(prefix) + (size_t)rc);
  } else {
    send_status(request_id, false, save_error_text(rc));
  }
  free(frame);
}

static void save_import_reset(void) {
  free(g_save_import.buffer);
  memset(&g_save_import, 0, sizeof(g_save_import));
}

static void send_import_progress(uint32_t request_id) {
  cJSON *root = cJSON_CreateObject();
  if (root) {
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddNumberToObject(root, "received", g_save_import.received);
    cJSON_AddNumberToObject(root, "total", g_save_import.total);
    if (g_save_import.done) {
      cJSON *saved = cJSON_AddObjectToObject(root, "stored");
      if (saved) {
        add_save_entry(saved, &g_save_import.stored);
      }
    }
  }
  send_json(request_id, root, "out of memory");
  cJSON_Delete(root);
}

/* SAVE_IMPORT: uint32 offset, then 1 to PROTOCOL_CHUNK_MAX bytes of a
 * container. Offset 0 starts a new import and must hold the whole 112-byte
 * header, which is checked at once; the last chunk stores the save. */
static void handle_save_import(uint32_t request_id, uint16_t flags,
                               const uint8_t *payload, size_t payload_size) {
  if (payload_size <= sizeof(uint32_t) ||
      payload_size - sizeof(uint32_t) > PROTOCOL_CHUNK_MAX) {
    send_status(request_id, false, "invalid save chunk");
    return;
  }
  uint32_t offset = 0;
  memcpy(&offset, payload, sizeof(offset));
  const uint8_t *data = payload + sizeof(offset);
  uint32_t size = (uint32_t)(payload_size - sizeof(offset));
  uint32_t chunk_crc = crc32_update(0, data, size);

  /* A host that lost a reply resends the same chunk: answer it again. */
  if ((flags & PROTOCOL_FLAG_RESEND) &&
      (g_save_import.active || g_save_import.done) &&
      offset + size == g_save_import.received &&
      chunk_crc == g_save_import.last_chunk_crc32) {
    g_save_import.last_frame_ms = prg32_ticks_ms();
    send_import_progress(request_id);
    return;
  }
  if (offset == 0) {
    save_import_reset();
    const char *why = size < PRG32_SAVE_HEADER_SIZE
                          ? "first save chunk must hold the 112-byte header"
                          : prg32_save_host_check_header(data, size);
    if (why) {
      send_status(request_id, false, why);
      return;
    }
    uint32_t length = 0;
    memcpy(&length, data + 12, sizeof(length));
    g_save_import.total = PRG32_SAVE_HEADER_SIZE + length;
    g_save_import.buffer = prg32_port_malloc_large(g_save_import.total);
    if (!g_save_import.buffer) {
      save_import_reset();
      send_status(request_id, false, "device out of memory");
      return;
    }
    g_save_import.active = true;
  } else if (!g_save_import.active) {
    send_status(request_id, false, "no save import in progress");
    return;
  }
  if (offset != g_save_import.received ||
      size > g_save_import.total - g_save_import.received) {
    /* Nothing is stored before the last chunk, so a bad chunk only ends
     * the import. */
    save_import_reset();
    send_status(request_id, false, "out-of-order save chunk");
    return;
  }
  memcpy(g_save_import.buffer + offset, data, size);
  g_save_import.received += size;
  g_save_import.last_chunk_crc32 = chunk_crc;
  g_save_import.last_frame_ms = prg32_ticks_ms();
  if (g_save_import.received < g_save_import.total) {
    send_import_progress(request_id);
    return;
  }
  const char *why = NULL;
  int rc = prg32_save_host_import(g_save_import.buffer, g_save_import.total,
                                  &g_save_import.stored, &why);
  free(g_save_import.buffer);
  g_save_import.buffer = NULL;
  g_save_import.active = false;
  if (rc != 0) {
    send_status(request_id, false, why ? why : save_error_text(rc));
    save_import_reset();
    return;
  }
  g_save_import.done = true;
  ESP_LOGI(TAG, "save imported: %s slot %lu, %lu bytes",
           g_save_import.stored.app_id, (unsigned long)g_save_import.stored.slot,
           (unsigned long)g_save_import.stored.size);
  send_import_progress(request_id);
}

/* Free the buffer of an import whose host went away. */
static void check_save_import_timeout(void) {
  if (g_save_import.active &&
      prg32_ticks_ms() - g_save_import.last_frame_ms > PROTOCOL_SAVE_IMPORT_IDLE_MS) {
    ESP_LOGW(TAG, "save import abandoned after %lu of %lu bytes",
             (unsigned long)g_save_import.received,
             (unsigned long)g_save_import.total);
    save_import_reset();
  }
}

/* SAVE_DELETE {"app","slot"}: "deleted" is false when there was no save. */
static void handle_save_delete(uint32_t request_id, const uint8_t *payload,
                               size_t payload_size) {
  cJSON *request = cJSON_ParseWithLength((const char *)payload, payload_size);
  const char *app = NULL;
  uint32_t slot = 0;
  int rc = save_target(request, &app, &slot)
               ? prg32_save_host_delete(app, slot)
               : PRG32_SAVE_ERR_INVALID;
  cJSON_Delete(request);
  if (rc < 0) {
    send_status(request_id, false, save_error_text(rc));
    return;
  }
  cJSON *root = cJSON_CreateObject();
  if (root) {
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "deleted", rc == 1);
  }
  send_json(request_id, root, "out of memory");
  cJSON_Delete(root);
}

static void dispatch_frame(const protocol_header_t *header,
                           const uint8_t *payload) {
  switch (header->type) {
  case MESSAGE_HELLO:
    handle_hello(header->request_id);
    break;
  case MESSAGE_UPLOAD_BEGIN:
    handle_upload_begin(header->request_id, payload, header->payload_size);
    break;
  case MESSAGE_UPLOAD_DATA:
    handle_upload_data(header->request_id, payload, header->payload_size);
    break;
  case MESSAGE_UPLOAD_END:
    finish_upload(header->request_id);
    break;
  case MESSAGE_RUN:
    handle_run(header->request_id, payload, header->payload_size, false);
    break;
  case MESSAGE_DEBUG:
    handle_run(header->request_id, payload, header->payload_size, true);
    break;
  case MESSAGE_PERFORMANCE_GET:
    handle_performance_get(header->request_id, header->flags);
    break;
  case MESSAGE_WIFI_SCAN:
  case MESSAGE_WIFI_SET:
  case MESSAGE_WIFI_FORGET:
    /* Wi-Fi changes would stall an upload in progress. */
    if (!PROTOCOL_HAS_WIFI) {
      send_status(header->request_id, false,
                  "Wi-Fi is not available in this build");
    } else if (g_upload.active) {
      send_status(header->request_id, false, "upload in progress");
    } else if (header->type == MESSAGE_WIFI_SCAN) {
      handle_wifi_scan(header->request_id);
    } else if (header->type == MESSAGE_WIFI_SET) {
      handle_wifi_set(header->request_id, payload, header->payload_size);
    } else {
      handle_wifi_forget(header->request_id, payload, header->payload_size);
    }
    break;
  case MESSAGE_KEY:
    handle_key(header->request_id, payload, header->payload_size);
    break;
  case MESSAGE_SAVE_LIST:
    handle_save_list(header->request_id, payload, header->payload_size);
    break;
  case MESSAGE_SAVE_EXPORT:
    handle_save_export(header->request_id, payload, header->payload_size);
    break;
  case MESSAGE_SAVE_IMPORT:
    handle_save_import(header->request_id, header->flags, payload,
                       header->payload_size);
    break;
  case MESSAGE_SAVE_DELETE:
    handle_save_delete(header->request_id, payload, header->payload_size);
    break;
  case MESSAGE_AUDIO_SELFTEST:
    handle_audio_selftest(header->request_id, payload, header->payload_size);
    break;
  case MESSAGE_AUDIO_STRESS:
    handle_audio_stress(header->request_id, payload, header->payload_size);
    break;
  case MESSAGE_TYPE:
    handle_type(header->request_id, payload, header->payload_size);
    break;
  default:
    send_status(header->request_id, false, "unsupported protocol message");
    break;
  }
}

/* Bytes that are not part of a frame are QEMU keyboard input. On hardware
 * the USB console carries no input, so they are discarded. */
static void forward_console_bytes(const uint8_t *bytes, size_t count) {
#if !PROTOCOL_ON_USB_SERIAL_JTAG
  for (size_t index = 0; index < count; ++index) {
    prg32_qemu_input_feed(bytes[index]);
  }
#else
  (void)bytes;
  (void)count;
#endif
}

/* Return true after the eight magic bytes, or false after one idle second so
 * the task can check the upload timeout. */
static bool find_magic(void) {
  size_t matched = 0;
  while (true) {
    uint8_t byte = 0;
    int count = transport_read(&byte, 1,
                               pdMS_TO_TICKS(PROTOCOL_BYTE_TIMEOUT_MS));
    if (count <= 0) {
      /* A partial match followed by silence was ordinary input. */
      forward_console_bytes(PROTOCOL_MAGIC, matched);
      return false;
    }
    if (byte == PROTOCOL_MAGIC[matched]) {
      matched++;
      if (matched == sizeof(PROTOCOL_MAGIC)) {
        return true;
      }
      continue;
    }
    /* No proper prefix of the magic is also its suffix, so a mismatch can
     * only restart the match at this byte. */
    forward_console_bytes(PROTOCOL_MAGIC, matched);
    if (byte == PROTOCOL_MAGIC[0]) {
      matched = 1;
    } else {
      matched = 0;
      forward_console_bytes(&byte, 1);
    }
  }
}

static void protocol_task(void *unused) {
  (void)unused;
  while (true) {
    check_save_import_timeout();
    if (!find_magic()) {
      check_upload_timeout();
      continue;
    }
    protocol_header_t header;
    memcpy(header.magic, PROTOCOL_MAGIC, sizeof(header.magic));
    if (!read_exact(&header.version,
                    sizeof(header) - sizeof(header.magic)) ||
        header.version != PROTOCOL_VERSION ||
        header.payload_size > PROTOCOL_MAX_PAYLOAD) {
      check_upload_timeout();
      continue;
    }
    uint8_t *payload = NULL;
    if (header.payload_size > 0) {
      payload = prg32_port_malloc_large(header.payload_size);
      if (!payload) {
        send_status(header.request_id, false, "device out of memory");
        continue;
      }
      if (!read_exact(payload, header.payload_size)) {
        free(payload);
        check_upload_timeout();
        continue;
      }
    }
    if (crc32_update(0, payload, header.payload_size) ==
        header.payload_crc32) {
      if (g_upload.active) {
        g_upload.last_frame_ms = prg32_ticks_ms();
      }
      dispatch_frame(&header, payload);
    } else {
      /* Answer instead of staying silent so the host can report the fault
       * immediately rather than after its response timeout. */
      send_status(header.request_id, false, "payload checksum mismatch");
    }
    free(payload);
  }
}

void prg32_usb_protocol_start(void) {
  if (g_transport_ready) {
    return;
  }
#if PROTOCOL_ON_USB_SERIAL_JTAG
  usb_serial_jtag_driver_config_t config = {
      .tx_buffer_size = PROTOCOL_TX_RING_BYTES,
      .rx_buffer_size = PROTOCOL_RX_RING_BYTES,
  };
  if (usb_serial_jtag_driver_install(&config) != ESP_OK) {
    ESP_LOGE(TAG, "could not install USB Serial/JTAG protocol driver");
    return;
  }
  /* Route console output through the same driver ring as protocol frames.
   * Without this the console writes straight to the USB FIFO and log text
   * can be inserted inside a reply frame, breaking its CRC. With no host
   * reading, the console waits once for 50 ms and then drops output. */
  usb_serial_jtag_vfs_use_driver();
#else
  if (!uart_is_driver_installed(UART_NUM_0) &&
      uart_driver_install(UART_NUM_0, 4096, 4096, 0, NULL, 0) != ESP_OK) {
    ESP_LOGE(TAG, "could not install QEMU UART protocol driver");
    return;
  }
  /* Same reason as on the USB Serial/JTAG port: console text goes through
   * the UART driver, whose transmit lock keeps each reply frame whole. */
  uart_vfs_dev_use_driver(UART_NUM_0);
#endif
  if (xTaskCreate(protocol_task, "prg32_usb", PROTOCOL_TASK_STACK, NULL, 5,
                  NULL) != pdPASS) {
    ESP_LOGE(TAG, "could not start runtime protocol task");
    return;
  }
  g_transport_ready = true;
  ESP_LOGI(TAG, "PRG32 runtime upload protocol ready");
}
