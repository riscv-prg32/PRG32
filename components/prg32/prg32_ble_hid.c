/* Bluetooth LE HID keyboards, mice, and game controllers on the ESP32-P4
 * (Phase E, docs/hardware/ble_hid.md).
 *
 * The P4 has no radio. The DEV-KIT's ESP32-C6 companion chip runs the
 * Bluetooth LE controller, and ESP-Hosted carries its HCI packets over the
 * same SDIO link as Wi-Fi ("Hosted HCI", VHCI). The P4 runs the NimBLE host
 * as a central and ESP-IDF's esp_hidh, which finds a device's HID service
 * (HOGP), reads its report map, and delivers its input reports. Each report
 * map goes through the same decoders as a USB HID interface
 * (prg32_hid_device.c), so the keys, the mouse, and the controller buttons
 * map to the same PRG32 buttons and axes.
 *
 * Built with CONFIG_PRG32_BLE_HID, which Kconfig offers on the ESP32-P4 only
 * with ESP-Hosted Bluetooth. Every other build compiles the stubs at the end
 * of this file, which read 0.
 *
 * Pairing is explicit: a device is paired only when someone asks for it
 * (POST /api/ble/pair, `prg32 esp32p4 ble pair`), and then only one that
 * advertises the HID service in discoverable (pairing) mode. NimBLE keeps
 * the bond in NVS, so a paired device reconnects after a restart: while a
 * bonded device is missing, the ble_hid task scans for it for a few seconds
 * every RECONNECT_PERIOD_MS. POST /api/ble/forget disconnects every device
 * and deletes every bond. The P4 has no keyboard or display of its own for
 * pairing here, so it pairs "Just Works" (no passkey).
 *
 * Tasks:
 *
 *   ble_hid   starts the link and the host, then runs the pair, reconnect,
 *             and forget commands (esp_hidh_dev_open blocks until the device
 *             is connected and its services are read, so it must not run
 *             on the NimBLE host task);
 *   nimble    the NimBLE host (nimble_port_run);
 *   esp_hidh  esp_hidh's event task: it calls hidh_event() with each open,
 *             input report, and close.
 *
 * Like prg32_usb_hid.c, the esp_hidh task writes each device's state and the
 * main loop reads it, both under g_lock. No device address is logged or
 * reported: a device is named by its advertised name. */
#include "prg32.h"
#include "sdkconfig.h"

#if defined(CONFIG_PRG32_BLE_HID) && CONFIG_PRG32_BLE_HID

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

#include "esp_err.h"
#include "esp_event.h"
#include "esp_hidh.h"
#include "esp_hidh_nimble.h"
#include "esp_hosted.h"
#include "esp_hosted_event.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

#include "prg32_hid_device.h"
#include "prg32_input_common.h"
#include "prg32_port.h"

/* Devices connected at once (CONFIG_BT_NIMBLE_MAX_CONNECTIONS). */
#define PRG32_BLE_HID_MAX_DEVICES 3
/* Report maps read per device; a device with more uses the first ones. */
#define PRG32_BLE_HID_MAX_MAPS 2
/* Largest input report read, as on USB. */
#define PRG32_BLE_HID_REPORT_MAX 64
/* Bonds read when looking for a missing device. */
#define PRG32_BLE_HID_MAX_BONDS 8

#define PAIR_SECONDS_DEFAULT 10
#define PAIR_SECONDS_MAX 60
#define RECONNECT_PERIOD_MS 15000
#define RECONNECT_SCAN_MS 5000
#define LINK_WAIT_MS 20000
#define SYNC_WAIT_MS 10000

/* Set to 1 to log, once per address in a pair scan, what each advertiser
 * sent: its name, flags, appearance, and 16-bit service UUIDs (never its
 * address). Useful when a device in pairing mode is not found
 * (docs/hardware/ble_hid.md#when-a-device-is-not-found). Off in normal
 * builds: a busy room fills the console. */
#ifndef PRG32_BLE_HID_LOG_ADVERTISERS
#define PRG32_BLE_HID_LOG_ADVERTISERS 0
#endif

#define TASK_STACK 4096
#define TASK_PRIORITY 4

/* GAP appearance values 0x03C0-0x03CF are the HID category (keyboard 0x03C1,
 * mouse 0x03C2, joystick 0x03C3, gamepad 0x03C4, ...). */
#define APPEARANCE_HID_FIRST 0x03C0
#define APPEARANCE_HID_LAST 0x03CF
#define UUID_HID_SERVICE 0x1812

static const char *TAG = "prg32_ble_hid";

void ble_store_config_init(void);

typedef enum {
    BLE_STATE_OFF = 0,
    BLE_STATE_STARTING,
    BLE_STATE_NO_LINK,        /* the companion chip did not answer */
    BLE_STATE_NO_CONTROLLER,  /* the NimBLE host never reached the controller */
    BLE_STATE_READY,
    BLE_STATE_PAIRING,
} ble_state_t;

static const char *state_name(ble_state_t state) {
    switch (state) {
        case BLE_STATE_STARTING: return "starting";
        case BLE_STATE_NO_LINK: return "no link";
        case BLE_STATE_NO_CONTROLLER: return "no controller";
        case BLE_STATE_READY: return "ready";
        case BLE_STATE_PAIRING: return "pairing";
        default: return "off";
    }
}

/* One connected device. */
typedef struct {
    int in_use;
    esp_hidh_dev_t *dev;
    char name[32];
    int maps;
    prg32_hid_device_layout_t parts[PRG32_BLE_HID_MAX_MAPS];
    /* Written by the esp_hidh task under g_lock. */
    prg32_hid_device_state_t device[PRG32_BLE_HID_MAX_MAPS];
    /* Only the esp_hidh task reads and writes it: no lock. */
    prg32_hid_keyboard_text_t keyboard_text[PRG32_BLE_HID_MAX_MAPS];
} ble_hid_slot_t;

/* Since boot, under g_lock; GET /api/ble reports them. */
typedef struct {
    uint32_t connects;        /* devices opened */
    uint32_t disconnects;
    uint32_t failed;          /* opens that did not complete */
    uint32_t reports;         /* input reports received */
    uint32_t changes;         /* reports that changed the input register */
    uint32_t unread;          /* reports of a map this firmware does not read */
    uint32_t encrypted;       /* links encrypted (paired or bond restored) */
    uint32_t scans;           /* scans run (pair and reconnect) */
    uint32_t last_advertisers;  /* advertising reports in the last scan */
    uint32_t last_hid;        /* HID devices in pairing mode, last pair scan */
    int32_t controller_init;  /* esp_hosted_bt_controller_init() result */
    int32_t controller_enable;
} ble_hid_counters_t;

typedef enum { CMD_PAIR = 1, CMD_FORGET } ble_command_kind_t;

typedef struct {
    ble_command_kind_t kind;
    int seconds;
} ble_command_t;

static ble_hid_slot_t g_slots[PRG32_BLE_HID_MAX_DEVICES];
static prg32_input_analog_arbiter_t g_axes_arbiter;
static prg32_port_lock_t g_lock = PRG32_PORT_LOCK_INITIALIZER;
static ble_hid_counters_t g_counters;
static volatile ble_state_t g_state;
static char g_firmware[16];
static volatile int g_link_up;  /* ESP-Hosted reported its link up */
static int g_bonds;
static QueueHandle_t g_commands;
static SemaphoreHandle_t g_synced;
static SemaphoreHandle_t g_scan_done;
static struct ble_gap_event_listener g_listener;

/* ---- Scanning (NimBLE host task fills, ble_hid task reads after) --------- */

typedef enum { SCAN_PAIR, SCAN_RECONNECT } scan_mode_t;

static scan_mode_t s_scan_mode;
static ble_addr_t s_bonded[PRG32_BLE_HID_MAX_BONDS];
static int s_bonded_count;
static int s_found;
/* Pair scans: what each address sent so far (advertisement and scan
 * response). When the table is full, an entry that showed nothing of a HID
 * device makes room. */
#define PRG32_BLE_HID_MAX_SEEN 32
typedef struct {
    ble_addr_t addr;
    uint8_t discoverable;
    uint8_t hid;
    uint8_t logged;          /* 1: logged as not in pairing mode, 2: as in it */
    uint8_t dumped;          /* PRG32_BLE_HID_LOG_ADVERTISERS: reports logged */
    int8_t rssi;
    char name[32];
} seen_t;
static seen_t s_seen[PRG32_BLE_HID_MAX_SEEN];
static int s_seen_count;
static int s_seen_next;      /* where a full table makes room next */
static ble_addr_t s_found_addr;
static int8_t s_found_rssi;
static char s_found_name[32];
static uint32_t s_advertisers;
static uint32_t s_hid_seen;

static int is_connected(const ble_addr_t *addr) {
    struct ble_gap_conn_desc desc;
    return ble_gap_conn_find_by_addr(addr, &desc) == 0;
}

static int advertises_hid(const struct ble_hs_adv_fields *fields) {
    for (int i = 0; i < fields->num_uuids16; ++i) {
        if (ble_uuid_u16(&fields->uuids16[i].u) == UUID_HID_SERVICE) {
            return 1;
        }
    }
    return fields->appearance_is_present && fields->appearance >= APPEARANCE_HID_FIRST &&
           fields->appearance <= APPEARANCE_HID_LAST;
}

static void scan_report(const struct ble_gap_disc_desc *disc) {
    s_advertisers++;
    if (s_scan_mode == SCAN_RECONNECT) {
        /* A bonded device with a fixed (identity) address. */
        for (int i = 0; i < s_bonded_count; ++i) {
            if (ble_addr_cmp(&disc->addr, &s_bonded[i]) == 0 && !is_connected(&disc->addr)) {
                s_found = 1;
                s_found_addr = disc->addr;
                s_found_name[0] = '\0';
                ble_gap_disc_cancel();
                xSemaphoreGive(g_scan_done);
                return;
            }
        }
        return;
    }
    struct ble_hs_adv_fields fields;
    if (ble_hs_adv_parse_fields(&fields, disc->data, disc->length_data) != 0) {
        return;
    }
    /* A device sends its flags in the advertisement and often its name, its
     * service list, or its appearance in the scan response: what each
     * device sent is put together here, per address. */
    seen_t *seen = NULL;
    for (int i = 0; i < s_seen_count; ++i) {
        if (ble_addr_cmp(&disc->addr, &s_seen[i].addr) == 0) {
            seen = &s_seen[i];
            break;
        }
    }
    if (seen == NULL) {
        if (s_seen_count < PRG32_BLE_HID_MAX_SEEN) {
            seen = &s_seen[s_seen_count++];
        } else {
            /* Full: phones and computers change their random addresses
             * often and fill the table, so an entry that has shown nothing
             * of a HID device makes room, the oldest first. */
            for (int n = 0; n < PRG32_BLE_HID_MAX_SEEN && seen == NULL; ++n) {
                seen_t *candidate = &s_seen[s_seen_next];
                s_seen_next = (s_seen_next + 1) % PRG32_BLE_HID_MAX_SEEN;
                if (!candidate->hid) {
                    seen = candidate;
                }
            }
            if (seen == NULL) {
                return;  /* every entry is a HID device */
            }
        }
        memset(seen, 0, sizeof(*seen));
        seen->addr = disc->addr;
    }
    seen->rssi = disc->rssi;
    if (fields.flags & (BLE_HS_ADV_F_DISC_LTD | BLE_HS_ADV_F_DISC_GEN)) {
        seen->discoverable = 1;
    }
    if (advertises_hid(&fields)) {
        seen->hid = 1;
    }
    if (fields.name != NULL && fields.name_len > 0) {
        size_t n = fields.name_len < sizeof(seen->name) - 1 ? fields.name_len
                                                             : sizeof(seen->name) - 1;
        memcpy(seen->name, fields.name, n);
        seen->name[n] = '\0';
    }
#if PRG32_BLE_HID_LOG_ADVERTISERS
    if (seen->dumped < 2) {
        char uuids[48];
        size_t used = 0;
        uuids[0] = '\0';
        for (int i = 0; i < fields.num_uuids16 && used + 6 < sizeof(uuids); ++i) {
            used += (size_t)snprintf(uuids + used, sizeof(uuids) - used, " %04x",
                                     ble_uuid_u16(&fields.uuids16[i].u));
        }
        ESP_LOGI(TAG, "advertiser %d report %d: type %d, name '%s', flags 0x%02x, "
                 "appearance %s0x%04x, uuid16%s, RSSI %d", (int)(seen - s_seen),
                 seen->dumped, disc->event_type, seen->name, fields.flags,
                 fields.appearance_is_present ? "" : "none ", fields.appearance,
                 uuids[0] ? uuids : " none", disc->rssi);
        seen->dumped++;
    }
#endif
    if (!seen->hid || seen->logged == 2) {
        return;
    }
    /* Pairing mode: discoverable, with the HID service or a HID look. A HID
     * device that is not discoverable is logged once, by name, to tell a
     * keyboard not yet in pairing mode from one never heard. */
    if (!seen->discoverable || is_connected(&disc->addr)) {
        if (seen->logged == 0) {
            ESP_LOGI(TAG, "HID device not in pairing mode: %s",
                     seen->name[0] ? seen->name : "(no name yet)");
            seen->logged = 1;
        }
        return;
    }
    ESP_LOGI(TAG, "HID device in pairing mode: %s, RSSI %d dBm",
             seen->name[0] ? seen->name : "(no name yet)", disc->rssi);
    seen->logged = 2;
    s_hid_seen++;
    if (!s_found || seen->rssi > s_found_rssi) {
        s_found = 1;
        s_found_addr = seen->addr;
        s_found_rssi = seen->rssi;
        memcpy(s_found_name, seen->name, sizeof(s_found_name));
    }
}

static int scan_event(struct ble_gap_event *event, void *arg) {
    (void)arg;
    switch (event->type) {
        case BLE_GAP_EVENT_DISC:
            scan_report(&event->disc);
            return 0;
        case BLE_GAP_EVENT_DISC_COMPLETE:
            xSemaphoreGive(g_scan_done);
            return 0;
        default:
            return 0;
    }
}

/* Scan for duration_ms in the given mode. Returns 1 with s_found_addr set
 * when a device to open was found. Runs on the ble_hid task. */
static int scan(scan_mode_t mode, uint32_t duration_ms) {
    uint8_t own_addr_type;
    if (ble_hs_id_infer_auto(0, &own_addr_type) != 0) {
        return 0;
    }
    s_scan_mode = mode;
    s_found = 0;
    s_found_rssi = -128;
    s_advertisers = 0;
    s_hid_seen = 0;
    s_seen_count = 0;
    s_seen_next = 0;
    xSemaphoreTake(g_scan_done, 0);
    struct ble_gap_disc_params params = {
        .itvl = 0x50,          /* 50 ms */
        .window = 0x30,        /* 30 ms */
        .filter_policy = 0,
        .limited = 0,
        .passive = mode == SCAN_RECONNECT,  /* names come from scan responses */
        /* Every report: a device that enters pairing mode during the scan
         * changes its advertisement, which a duplicate filter could hide. */
        .filter_duplicates = 0,
    };
    int rc = ble_gap_disc(own_addr_type, (int32_t)duration_ms, &params, scan_event, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "scan did not start: %d", rc);
        return 0;
    }
    xSemaphoreTake(g_scan_done, pdMS_TO_TICKS(duration_ms + 2000));
    if (ble_gap_disc_active()) {
        ble_gap_disc_cancel();
    }
    prg32_port_lock(&g_lock);
    g_counters.scans++;
    g_counters.last_advertisers = s_advertisers;
    if (mode == SCAN_PAIR) {
        g_counters.last_hid = s_hid_seen;
    }
    prg32_port_unlock(&g_lock);
    return s_found;
}

/* Open the device found by the last scan; esp_hidh posts the open event. */
static void open_found(void) {
    ESP_LOGI(TAG, "connecting to %s", s_found_name[0] ? s_found_name : "a bonded device");
    esp_hidh_dev_t *dev = esp_hidh_dev_open(s_found_addr.val, ESP_HID_TRANSPORT_BLE,
                                            s_found_addr.type);
    if (dev == NULL) {
        ESP_LOGW(TAG, "the device did not open");
        prg32_port_lock(&g_lock);
        g_counters.failed++;
        prg32_port_unlock(&g_lock);
    }
}

static int count_bonds(void) {
    int count = 0;
    if (ble_store_util_bonded_peers(s_bonded, &count, PRG32_BLE_HID_MAX_BONDS) != 0) {
        count = 0;
    }
    s_bonded_count = count;
    prg32_port_lock(&g_lock);
    g_bonds = count;
    prg32_port_unlock(&g_lock);
    return count;
}

static int connected_count(void) {
    int count = 0;
    prg32_port_lock(&g_lock);
    for (int i = 0; i < PRG32_BLE_HID_MAX_DEVICES; ++i) {
        count += g_slots[i].in_use ? 1 : 0;
    }
    prg32_port_unlock(&g_lock);
    return count;
}

/* ---- esp_hidh events (esp_hidh task) -------------------------------------- */

static ble_hid_slot_t *slot_of(esp_hidh_dev_t *dev) {
    for (int i = 0; i < PRG32_BLE_HID_MAX_DEVICES; ++i) {
        if (g_slots[i].in_use && g_slots[i].dev == dev) {
            return &g_slots[i];
        }
    }
    return NULL;
}

static void device_opened(esp_hidh_dev_t *dev) {
    ble_hid_slot_t *slot = NULL;
    prg32_port_lock(&g_lock);
    for (int i = 0; i < PRG32_BLE_HID_MAX_DEVICES; ++i) {
        if (!g_slots[i].in_use) {
            slot = &g_slots[i];
            break;
        }
    }
    prg32_port_unlock(&g_lock);
    if (slot == NULL) {
        ESP_LOGW(TAG, "no room for another Bluetooth device: closing it");
        esp_hidh_dev_close(dev);
        return;
    }
    /* Parse the report maps before the slot is marked in use, so readers
     * never see a half-filled layout. */
    memset(slot->parts, 0, sizeof(slot->parts));
    memset(slot->device, 0, sizeof(slot->device));
    memset(slot->keyboard_text, 0, sizeof(slot->keyboard_text));
    size_t count = 0;
    esp_hid_raw_report_map_t *maps = NULL;
    int maps_read = 0;
    int readable = 0;
    if (esp_hidh_dev_report_maps_get(dev, &count, &maps) == ESP_OK && maps != NULL) {
        for (size_t m = 0; m < count && m < PRG32_BLE_HID_MAX_MAPS; ++m) {
            readable |= prg32_hid_device_parse(maps[m].data, maps[m].len, &slot->parts[m]);
            maps_read++;
        }
    }
    const char *name = esp_hidh_dev_name_get(dev);
    snprintf(slot->name, sizeof(slot->name), "%s", name ? name : "");
    if (!readable) {
        ESP_LOGW(TAG, "%s: no game controller, keyboard, or mouse in its report map; closing",
                 slot->name);
        esp_hidh_dev_close(dev);
        prg32_port_lock(&g_lock);
        g_counters.failed++;
        prg32_port_unlock(&g_lock);
        return;
    }
    prg32_port_lock(&g_lock);
    slot->dev = dev;
    slot->maps = maps_read;
    slot->in_use = 1;
    g_counters.connects++;
    prg32_port_unlock(&g_lock);
    for (int m = 0; m < maps_read; ++m) {
        const prg32_hid_device_layout_t *parts = &slot->parts[m];
        ESP_LOGI(TAG, "Bluetooth HID device connected: %s, map %d:%s%s%s", slot->name, m,
                 parts->pad.valid ? " game controller" : "",
                 parts->keyboard.valid ? " keyboard" : "",
                 parts->mouse.valid ? " mouse" : "");
    }
}

static void device_input(const esp_hidh_event_data_t *param) {
    ble_hid_slot_t *slot = slot_of(param->input.dev);
    if (slot == NULL) {
        return;
    }
    int map = param->input.map_index;
    if (map >= slot->maps) {
        prg32_port_lock(&g_lock);
        g_counters.unread++;
        prg32_port_unlock(&g_lock);
        return;
    }
    uint8_t report[PRG32_BLE_HID_REPORT_MAX + 1];
    size_t length = prg32_hid_device_ble_report(&slot->parts[map],
                                                (uint8_t)param->input.report_id,
                                                param->input.data, param->input.length,
                                                report, sizeof(report));
    uint32_t now_ms = prg32_ticks_ms();
    /* This task is the only writer of the slot's states. */
    prg32_hid_device_state_t state = slot->device[map];
    uint16_t typed[PRG32_HID_KEYBOARD_ARRAY_MAX];
    int typed_count = 0;
    uint32_t decoded = prg32_hid_device_decode(&slot->parts[map], report, length, now_ms,
                                               &state, &slot->keyboard_text[map], typed,
                                               PRG32_HID_KEYBOARD_ARRAY_MAX, &typed_count);
    prg32_port_lock(&g_lock);
    if (decoded != 0) {
        slot->device[map] = state;
    }
    g_counters.reports++;
    if (decoded & PRG32_HID_DEVICE_CHANGED) {
        g_counters.changes++;
    }
    prg32_port_unlock(&g_lock);
    for (int i = 0; i < typed_count; ++i) {
        prg32_key_push(typed[i]);
    }
    if (decoded & PRG32_HID_DEVICE_MOUSE) {
        prg32_mouse_move(state.mouse.report_dx, state.mouse.report_dy,
                         state.mouse.report_wheel);
    }
}

static void device_closed(esp_hidh_dev_t *dev, int reason) {
    ble_hid_slot_t *slot = slot_of(dev);
    if (slot != NULL) {
        /* Release every button and axis of the device at once. */
        ESP_LOGI(TAG, "Bluetooth HID device disconnected: %s (reason 0x%x)", slot->name,
                 reason);
        prg32_port_lock(&g_lock);
        slot->in_use = 0;
        slot->dev = NULL;
        memset(slot->device, 0, sizeof(slot->device));
        g_counters.disconnects++;
        prg32_port_unlock(&g_lock);
    }
    esp_hidh_dev_free(dev);
}

static void hidh_event(void *handler_args, esp_event_base_t base, int32_t id,
                       void *event_data) {
    (void)handler_args;
    (void)base;
    esp_hidh_event_data_t *param = (esp_hidh_event_data_t *)event_data;
    switch ((esp_hidh_event_t)id) {
        case ESP_HIDH_OPEN_EVENT:
            if (param->open.status == ESP_OK && param->open.dev != NULL) {
                device_opened(param->open.dev);
            }
            break;
        case ESP_HIDH_INPUT_EVENT:
            device_input(param);
            break;
        case ESP_HIDH_CLOSE_EVENT:
            device_closed(param->close.dev, param->close.reason);
            break;
        default:
            break;
    }
}

/* ---- NimBLE host ----------------------------------------------------------- */

/* Every connection this host makes is to a HID device; ask for encryption
 * at once, so the report characteristics, which HID devices usually guard,
 * can be read: a new device pairs (and bonds), a bonded one restores its
 * keys. */
static int gap_listener(struct ble_gap_event *event, void *arg) {
    (void)arg;
    if (event->type == BLE_GAP_EVENT_CONNECT && event->connect.status == 0) {
        int rc = ble_gap_security_initiate(event->connect.conn_handle);
        if (rc != 0 && rc != BLE_HS_EALREADY) {
            ESP_LOGW(TAG, "security not started: %d", rc);
        }
    } else if (event->type == BLE_GAP_EVENT_ENC_CHANGE) {
        if (event->enc_change.status == 0) {
            prg32_port_lock(&g_lock);
            g_counters.encrypted++;
            prg32_port_unlock(&g_lock);
        } else {
            ESP_LOGW(TAG, "encryption failed: status %d", event->enc_change.status);
        }
    }
    return 0;
}

static void on_sync(void) {
    xSemaphoreGive(g_synced);
}

static void on_reset(int reason) {
    ESP_LOGW(TAG, "NimBLE host reset, reason %d", reason);
}

static void host_task(void *param) {
    (void)param;
    nimble_port_run();  /* returns only after nimble_port_stop() */
    nimble_port_freertos_deinit();
}

static void hosted_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    (void)base;
    (void)data;
    if (id == ESP_HOSTED_EVENT_TRANSPORT_UP) {
        g_link_up = 1;
    }
}

/* Wait for ESP-Hosted to report its link to the companion chip up. Wi-Fi
 * usually brings it up; if nothing has after half the wait, ask ESP-Hosted
 * to connect once. Returns whether the link came up. Then ask the companion
 * for its firmware version: the factory firmware of the DEV-KIT (0.0.0)
 * does not answer that call, and the version stays "unknown". */
static int wait_for_link(void) {
    int asked = 0;
    for (uint32_t waited = 0; !g_link_up && waited < LINK_WAIT_MS; waited += 100) {
        if (!asked && waited >= LINK_WAIT_MS / 2) {
            esp_hosted_connect_to_slave();
            asked = 1;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    esp_hosted_coprocessor_fwver_t version;
    if (esp_hosted_get_coprocessor_fwversion(&version) == ESP_OK) {
        snprintf(g_firmware, sizeof(g_firmware), "%u.%u.%u", (unsigned)version.major1,
                 (unsigned)version.minor1, (unsigned)version.patch1);
    } else {
        snprintf(g_firmware, sizeof(g_firmware), "unknown");
    }
    return g_link_up;
}

static int start_host(void) {
    /* ESP-Hosted 2.5.2 and later leave the companion's controller off until
     * the host asks; older companion firmware starts it at boot and may not
     * know these calls, so their results are only recorded. */
    g_counters.controller_init = esp_hosted_bt_controller_init();
    g_counters.controller_enable = esp_hosted_bt_controller_enable();
    ESP_LOGI(TAG, "companion firmware %s, controller init %ld, enable %ld", g_firmware,
             (long)g_counters.controller_init, (long)g_counters.controller_enable);

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        return 0;
    }
    const esp_hidh_config_t config = {
        .callback = hidh_event,
        .event_stack_size = TASK_STACK,
        .callback_arg = NULL,
    };
    err = esp_hidh_init(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_hidh_init failed: %s", esp_err_to_name(err));
        return 0;
    }
    /* After esp_hidh_init, which sets its own sync and reset callbacks. */
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    /* No passkey: Just Works pairing, with a bond. Both sides hand out
     * their encryption and identity keys, so the bond survives. */
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();
    ble_gap_event_listener_register(&g_listener, gap_listener, NULL);
    nimble_port_freertos_init(host_task);
    if (xSemaphoreTake(g_synced, pdMS_TO_TICKS(SYNC_WAIT_MS)) != pdTRUE) {
        ESP_LOGE(TAG, "the NimBLE host did not reach the Bluetooth controller over ESP-Hosted");
        return 0;
    }
    return 1;
}

static void forget_all(void) {
    prg32_port_lock(&g_lock);
    esp_hidh_dev_t *open[PRG32_BLE_HID_MAX_DEVICES];
    int n = 0;
    for (int i = 0; i < PRG32_BLE_HID_MAX_DEVICES; ++i) {
        if (g_slots[i].in_use) {
            open[n++] = g_slots[i].dev;
        }
    }
    prg32_port_unlock(&g_lock);
    for (int i = 0; i < n; ++i) {
        esp_hidh_dev_close(open[i]);
    }
    int rc = ble_store_clear();
    ESP_LOGI(TAG, "Bluetooth devices forgotten (%d closed, store clear %d)", n, rc);
    count_bonds();
}

static void ble_hid_task(void *arg) {
    (void)arg;
    g_state = BLE_STATE_STARTING;
    /* The link event may have come before the handler was registered: the
     * host is started either way, and its sync tells whether the
     * controller answers. */
    int link = wait_for_link();
    if (!link) {
        ESP_LOGW(TAG, "no ESP-Hosted link event; starting the Bluetooth host anyway");
    }
    if (!start_host()) {
        g_state = link ? BLE_STATE_NO_CONTROLLER : BLE_STATE_NO_LINK;
        vTaskDelete(NULL);
        return;
    }
    g_state = BLE_STATE_READY;
    ESP_LOGI(TAG, "Bluetooth LE HID host ready, %d bonded device(s)", count_bonds());
    for (;;) {
        ble_command_t command;
        if (xQueueReceive(g_commands, &command, pdMS_TO_TICKS(RECONNECT_PERIOD_MS)) == pdTRUE) {
            if (command.kind == CMD_PAIR) {
                g_state = BLE_STATE_PAIRING;
                ESP_LOGI(TAG, "looking for a HID device in pairing mode for %d s",
                         command.seconds);
                if (scan(SCAN_PAIR, (uint32_t)command.seconds * 1000u)) {
                    open_found();
                } else {
                    ESP_LOGI(TAG, "no HID device in pairing mode found");
                }
                count_bonds();
                g_state = BLE_STATE_READY;
            } else if (command.kind == CMD_FORGET) {
                forget_all();
            }
            continue;
        }
        /* Every RECONNECT_PERIOD_MS: look for a bonded device not connected. */
        if (count_bonds() > connected_count() && scan(SCAN_RECONNECT, RECONNECT_SCAN_MS)) {
            open_found();
        }
    }
}

/* ---- Firmware interface --------------------------------------------------- */

void prg32_ble_hid_init(void) {
    if (g_commands != NULL) {
        return;
    }
    g_commands = xQueueCreate(4, sizeof(ble_command_t));
    g_synced = xSemaphoreCreateBinary();
    g_scan_done = xSemaphoreCreateBinary();
    if (g_commands == NULL || g_synced == NULL || g_scan_done == NULL) {
        ESP_LOGE(TAG, "no memory for Bluetooth HID");
        return;
    }
    /* ESP-Hosted posts its link events to the default event loop, which
     * Wi-Fi, Ethernet, or the protocol may create first. */
    esp_err_t err = esp_event_loop_create_default();
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
        esp_event_handler_register(ESP_HOSTED_EVENT, ESP_HOSTED_EVENT_TRANSPORT_UP,
                                   hosted_event, NULL);
    }
    /* The link and the host start in their own task, so the boot does not
     * wait for the companion chip. */
    if (xTaskCreate(ble_hid_task, "ble_hid", TASK_STACK, NULL, TASK_PRIORITY, NULL) != pdPASS) {
        ESP_LOGE(TAG, "cannot start the Bluetooth HID task");
    }
}

int prg32_ble_hid_pair(int seconds) {
    if (g_state != BLE_STATE_READY || g_commands == NULL) {
        return -1;
    }
    if (seconds <= 0) {
        seconds = PAIR_SECONDS_DEFAULT;
    }
    if (seconds > PAIR_SECONDS_MAX) {
        seconds = PAIR_SECONDS_MAX;
    }
    ble_command_t command = {.kind = CMD_PAIR, .seconds = seconds};
    return xQueueSend(g_commands, &command, 0) == pdTRUE ? seconds : -1;
}

int prg32_ble_hid_forget(void) {
    if ((g_state != BLE_STATE_READY && g_state != BLE_STATE_PAIRING) || g_commands == NULL) {
        return -1;
    }
    ble_command_t command = {.kind = CMD_FORGET};
    return xQueueSend(g_commands, &command, 0) == pdTRUE ? 0 : -1;
}

uint32_t prg32_ble_hid_read(void) {
    uint32_t now_ms = prg32_ticks_ms();
    uint32_t buttons = 0;
    prg32_port_lock(&g_lock);
    for (int i = 0; i < PRG32_BLE_HID_MAX_DEVICES; ++i) {
        const ble_hid_slot_t *slot = &g_slots[i];
        for (int m = 0; slot->in_use && m < slot->maps; ++m) {
            buttons |= prg32_hid_device_buttons(&slot->parts[m], &slot->device[m], now_ms);
        }
    }
    prg32_port_unlock(&g_lock);
    return buttons;
}

int prg32_ble_hid_mouse(uint8_t *buttons) {
    int mice = 0;
    uint8_t down = 0;
    prg32_port_lock(&g_lock);
    for (int i = 0; i < PRG32_BLE_HID_MAX_DEVICES; ++i) {
        const ble_hid_slot_t *slot = &g_slots[i];
        for (int m = 0; slot->in_use && m < slot->maps; ++m) {
            if (slot->parts[m].mouse.valid) {
                mice++;
                down |= slot->device[m].mouse.mouse_buttons;
            }
        }
    }
    prg32_port_unlock(&g_lock);
    if (buttons) {
        *buttons = down;
    }
    return mice;
}

int prg32_ble_hid_get_axes(int *out_x, int *out_y) {
    /* As on USB: each map offers its controller's stick (2 * k) and its
     * mouse's movement (2 * k + 1), and one source drives both axes. */
    enum { SOURCES = 2 * PRG32_BLE_HID_MAX_DEVICES * PRG32_BLE_HID_MAX_MAPS };
    int xs[SOURCES] = {0};
    int ys[SOURCES] = {0};
    int has_axes = 0;
    int x = 0;
    int y = 0;
    uint32_t now_ms = prg32_ticks_ms();
    prg32_port_lock(&g_lock);
    for (int i = 0; i < PRG32_BLE_HID_MAX_DEVICES; ++i) {
        const ble_hid_slot_t *slot = &g_slots[i];
        for (int m = 0; slot->in_use && m < slot->maps; ++m) {
            int k = i * PRG32_BLE_HID_MAX_MAPS + m;
            if (slot->device[m].pad.has_axes) {
                has_axes = 1;
                xs[2 * k] = slot->device[m].pad.x;
                ys[2 * k] = slot->device[m].pad.y;
            }
            if (slot->parts[m].mouse.valid) {
                has_axes = 1;
                prg32_hid_mouse_axes(&slot->device[m].mouse, now_ms, &xs[2 * k + 1],
                                     &ys[2 * k + 1]);
            }
        }
    }
    int source = prg32_input_analog_select(&g_axes_arbiter, xs, ys, SOURCES);
    if (source >= 0) {
        x = xs[source];
        y = ys[source];
    }
    prg32_port_unlock(&g_lock);
    if (out_x) {
        *out_x = x;
    }
    if (out_y) {
        *out_y = y;
    }
    return has_axes;
}

char *prg32_ble_hid_status_json(void) {
    ble_hid_counters_t counters;
    int bonds;
    struct {
        char name[32];
        uint8_t controller;
        uint8_t keyboard;
        uint8_t mouse;
    } open[PRG32_BLE_HID_MAX_DEVICES];
    int devices = 0;
    prg32_port_lock(&g_lock);
    counters = g_counters;
    bonds = g_bonds;
    for (int i = 0; i < PRG32_BLE_HID_MAX_DEVICES; ++i) {
        const ble_hid_slot_t *slot = &g_slots[i];
        if (!slot->in_use) {
            continue;
        }
        memcpy(open[devices].name, slot->name, sizeof(open[devices].name));
        open[devices].controller = 0;
        open[devices].keyboard = 0;
        open[devices].mouse = 0;
        for (int m = 0; m < slot->maps; ++m) {
            open[devices].controller |= slot->parts[m].pad.valid ? 1u : 0u;
            open[devices].keyboard |= slot->parts[m].keyboard.valid ? 1u : 0u;
            open[devices].mouse |= slot->parts[m].mouse.valid ? 1u : 0u;
        }
        devices++;
    }
    prg32_port_unlock(&g_lock);
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return NULL;
    }
    cJSON_AddBoolToObject(root, "ble_hid", 1);
    cJSON_AddStringToObject(root, "state", state_name(g_state));
    cJSON_AddStringToObject(root, "companion_firmware", g_firmware);
    cJSON_AddNumberToObject(root, "controller_init", counters.controller_init);
    cJSON_AddNumberToObject(root, "controller_enable", counters.controller_enable);
    cJSON_AddNumberToObject(root, "bonds", bonds);
    cJSON_AddNumberToObject(root, "connects", counters.connects);
    cJSON_AddNumberToObject(root, "disconnects", counters.disconnects);
    cJSON_AddNumberToObject(root, "failed", counters.failed);
    cJSON_AddNumberToObject(root, "encrypted", counters.encrypted);
    cJSON_AddNumberToObject(root, "reports", counters.reports);
    cJSON_AddNumberToObject(root, "changes", counters.changes);
    cJSON_AddNumberToObject(root, "unread", counters.unread);
    cJSON_AddNumberToObject(root, "scans", counters.scans);
    cJSON_AddNumberToObject(root, "last_advertisers", counters.last_advertisers);
    cJSON_AddNumberToObject(root, "last_hid", counters.last_hid);
    cJSON *list = cJSON_AddArrayToObject(root, "devices");
    for (int i = 0; list != NULL && i < devices; ++i) {
        cJSON *item = cJSON_CreateObject();
        if (item == NULL) {
            break;
        }
        cJSON_AddStringToObject(item, "name", open[i].name);
        cJSON_AddBoolToObject(item, "controller", open[i].controller);
        cJSON_AddBoolToObject(item, "keyboard", open[i].keyboard);
        cJSON_AddBoolToObject(item, "mouse", open[i].mouse);
        cJSON_AddItemToArray(list, item);
    }
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json;
}

#else /* !CONFIG_PRG32_BLE_HID: ESP32-C6, QEMU, and host harnesses */

#include <stdlib.h>
#include <string.h>

void prg32_ble_hid_init(void) {
}

int prg32_ble_hid_pair(int seconds) {
    (void)seconds;
    return -1;
}

int prg32_ble_hid_forget(void) {
    return -1;
}

uint32_t prg32_ble_hid_read(void) {
    return 0;
}

int prg32_ble_hid_mouse(uint8_t *buttons) {
    if (buttons) {
        *buttons = 0;
    }
    return 0;
}

int prg32_ble_hid_get_axes(int *out_x, int *out_y) {
    if (out_x) {
        *out_x = 0;
    }
    if (out_y) {
        *out_y = 0;
    }
    return 0;
}

char *prg32_ble_hid_status_json(void) {
    static const char NONE[] = "{\"ble_hid\":false}";
    char *json = malloc(sizeof(NONE));
    if (json != NULL) {
        memcpy(json, NONE, sizeof(NONE));
    }
    return json;
}

#endif
