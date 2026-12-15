/* USB HID game controllers, keyboards, and mice on the ESP32-P4's USB host
 * port (docs/hardware/usb_gamepad.md, docs/hardware/usb_keyboard_mouse.md).
 *
 * Built with CONFIG_PRG32_USB_HID, which Kconfig offers on the ESP32-P4 only.
 * Every other build compiles the stubs at the end of this file, so the
 * controller code calls the same functions on every target and reads 0.
 *
 * Four tasks take part:
 *
 *   usb_lib   runs the ESP-IDF USB Host Library (enumeration, hotplug);
 *   hid       the HID class driver's own task: it delivers input reports
 *             and disconnections to interface_event();
 *   usb_hid   opens a newly connected HID interface, reads its report
 *             descriptor, and starts it when it holds a game controller, a
 *             keyboard, or a mouse (one interface can hold a keyboard and a
 *             mouse, as wireless receivers do); it also restarts an
 *             interface after a transfer error (see restart_device);
 *   usb_log   logs every device the host enumerates (VID:PID, speed,
 *             interface classes), HID or not, so a controller that is not
 *             read can be told apart from one that never reached the host.
 *
 * The HID task writes each device's state and the main loop reads it, so
 * both sides go through g_lock, held only for a few loads and stores. Only
 * the HID task writes a state; the reader works out the mouse axes from it
 * at its own time (prg32_hid_mouse_axes) without changing it. */
#include "prg32.h"
#include "sdkconfig.h"

#if defined(CONFIG_PRG32_USB_HID) && CONFIG_PRG32_USB_HID

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

#include "esp_err.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "usb/hid_host.h"
#include "usb/usb_host.h"
#if CONFIG_PRG32_USB_HOST_FULL_SPEED_ONLY
#include "hal/usb_dwc_ll.h"
#include "soc/usb_dwc_struct.h"
#endif

/* A Kconfig bool that is off defines no macro, so name both as 0 or 1. */
#if CONFIG_PRG32_USB_HOST_FULL_SPEED_ONLY
#define USB_HOST_FULL_SPEED_ONLY 1
#else
#define USB_HOST_FULL_SPEED_ONLY 0
#endif
#if CONFIG_PRG32_USB_HOST_FULL_SPEED_PORT
#define USB_HOST_FULL_SPEED_PORT 1
#else
#define USB_HOST_FULL_SPEED_PORT 0
#endif

#include "prg32_hid_gamepad.h"
#include "prg32_hid_keyboard.h"
#include "prg32_hid_mouse.h"
#include "prg32_input_common.h"
#include "prg32_port.h"

/* HID interfaces used at the same time (a keyboard and mouse receiver is
 * one); their buttons are combined. */
#define PRG32_USB_HID_MAX_DEVICES 4
/* Largest input report read. Game controllers send 64 bytes or fewer; a
 * longer report is cut, and fields past the cut read as absent. */
#define PRG32_USB_HID_REPORT_MAX 64

/* Set to 1 to log every change of a controller's state: the raw report bytes
 * and the PRG32 mask and axes they give. Useful to see which HID button
 * number a physical button sends (docs/hardware/usb_gamepad.md#buttons).
 * Off in normal builds: a held stick would fill the console. */
#ifndef PRG32_USB_HID_LOG_REPORTS
#define PRG32_USB_HID_LOG_REPORTS 0
#endif

/* Restarts of one interface after transfer errors with no good report in
 * between; past it the interface is closed (unplug and replug it). */
#define PRG32_USB_HID_MAX_RESTARTS 3

#define PRG32_USB_HID_TASK_STACK 4096
#define PRG32_USB_HID_TASK_PRIORITY 5
#define PRG32_USB_LIB_TASK_PRIORITY 2

static const char *TAG = "prg32_usb_hid";

/* One open HID interface. Its report descriptor can describe a game
 * controller, a keyboard, a mouse, or a keyboard and a mouse; each part that
 * is present has a valid layout and decodes the reports with its ID. */
typedef struct {
    int in_use;                     /* slot taken by an open interface */
    int started;                    /* reports arrive */
    hid_host_device_handle_t handle;
    prg32_hid_gamepad_layout_t layout;
    prg32_hid_keyboard_layout_t keyboard;
    prg32_hid_mouse_layout_t mouse;
    /* Written by the HID task under g_lock. */
    prg32_hid_gamepad_state_t state;
    uint32_t keyboard_buttons;
    prg32_hid_mouse_state_t mouse_state;
    /* Only the HID task reads and writes them: no lock. */
    prg32_hid_keyboard_text_t keyboard_text;
    uint64_t last_report_us;        /* when its last report arrived */
    int has_last_report;
    /* For the hotplug listing in /api/input/latency; under g_lock. */
    uint8_t address;
    uint8_t interface_number;
    /* Restarts since its last good report; under g_lock. */
    uint8_t restarts_in_row;
} usb_hid_slot_t;

/* Messages to usb_hid_task: a driver event (a device connected), or an
 * interface to restart after a transfer error. */
typedef enum {
    USB_HID_MSG_DRIVER,
    USB_HID_MSG_RESTART,
} usb_hid_msg_kind_t;

typedef struct {
    usb_hid_msg_kind_t kind;
    hid_host_device_handle_t handle;
    hid_host_driver_event_t event;  /* USB_HID_MSG_DRIVER */
    usb_hid_slot_t *slot;           /* USB_HID_MSG_RESTART */
} usb_hid_event_t;

static usb_hid_slot_t g_slots[PRG32_USB_HID_MAX_DEVICES];
/* Which slot's stick or mouse drives the axes; read and written under g_lock. */
static prg32_input_analog_arbiter_t g_axes_arbiter;
static prg32_port_lock_t g_lock = PRG32_PORT_LOCK_INITIALIZER;
static QueueHandle_t g_events;
static volatile int g_ready;

/* ---- Input timing (docs/hardware/usb_keyboard_mouse.md#input-latency) ----
 *
 * Measured from the moment the HID driver hands a report to PRG32 (the
 * start of interface_event); the USB polling interval and the driver's task
 * hop before that are not seen here. Under g_lock:
 *
 *   decode    the report's decode and publication, until its state is in
 *             the slot for the readers;
 *   read      from a report that changed the input register (buttons, axes,
 *             mouse movement) to the first read of it by the runtime
 *             (prg32_usb_hid_read, _get_axes, _mouse), i.e. a cartridge or
 *             menu calling prg32_input_read(); the first unread change
 *             counts, later ones before that read do not;
 *   interval  between two reports of the same interface, which shows how
 *             often the device is polled while it sends. */
#define LATENCY_DECODE_BUCKET_US 5u      /* 0 to 640 us */
#define LATENCY_READ_BUCKET_US 1000u     /* 0 to 128 ms: a menu or a 30 fps game */
#define LATENCY_INTERVAL_BUCKET_US 125u  /* 0 to 16 ms */

typedef struct {
    prg32_input_latency_t decode;
    prg32_input_latency_t read;
    prg32_input_latency_t interval;
    uint32_t reports;           /* reports received */
    uint32_t changes;           /* reports that changed the input register */
    uint32_t max_devices;       /* interfaces started at once, at most */
    /* Hotplug (Phase E increment 11): every interface started, every
     * disconnection of an opened one, interfaces left out for want of a
     * slot, and opens or starts that failed. */
    uint32_t connects;
    uint32_t disconnects;
    uint32_t ignored;
    uint32_t failed;
    /* Transfer errors (the driver stops reading the interface after one),
     * restarts that brought an interface back, and messages to usb_hid_task
     * lost because its queue was full. */
    uint32_t transfer_errors;
    uint32_t restarts;
    uint32_t lost_events;
} usb_hid_timing_t;

static usb_hid_timing_t g_timing;
static int g_change_pending;
static uint64_t g_change_us;

/* With g_lock held: a reader saw the input register. */
static void note_read_locked(void) {
    if (g_change_pending) {
        uint64_t waited = prg32_port_time_us() - g_change_us;
        prg32_input_latency_add(&g_timing.read,
                                waited > UINT32_MAX ? UINT32_MAX : (uint32_t)waited);
        g_change_pending = 0;
    }
}

/* ---- USB Host Library ---------------------------------------------------- */

static void usb_lib_task(void *arg) {
    TaskHandle_t parent = (TaskHandle_t)arg;
    const usb_host_config_t config = {
        .skip_phy_setup = false,
        /* Full-speed-only mode must be set before the port is powered, so the
         * library leaves the port off and it is powered below. */
        .root_port_unpowered = USB_HOST_FULL_SPEED_ONLY ? true : false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
        /* 0: the default, the high-speed USB-OTG controller. Bit 1: the
         * full-speed controller, whose PHY is on GPIO26/27. */
        .peripheral_map = USB_HOST_FULL_SPEED_PORT ? (1u << 1) : 0u,
    };
    esp_err_t err = usb_host_install(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "USB host install failed: %s", esp_err_to_name(err));
        xTaskNotify(parent, 0, eSetValueWithOverwrite);
        vTaskDelete(NULL);
        return;
    }
#if CONFIG_PRG32_USB_HOST_FULL_SPEED_ONLY
    /* A board whose USB-A sockets sit behind an onboard high-speed hub
     * (Olimex ESP32-P4-PC): with the high-speed core limited to full speed,
     * the hub enumerates as a full-speed hub and needs no transaction
     * translator for the full- and low-speed devices behind it. ESP-IDF
     * provides the register helper but never calls it. */
    usb_dwc_ll_hcfg_set_fsls_supp_only(&USB_DWC_HS);
    err = usb_host_lib_set_root_port_power(true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "USB root port power failed: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "USB host port limited to full speed (onboard hub)");
    }
#endif
#if CONFIG_PRG32_USB_HOST_FULL_SPEED_PORT
    ESP_LOGI(TAG, "USB host on the full-speed USB-OTG port (GPIO26 D-, GPIO27 D+)");
#endif
    xTaskNotify(parent, 1, eSetValueWithOverwrite);
    /* The HID driver stays installed, so the library runs for ever. */
    for (;;) {
        uint32_t flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
    }
}

/* ---- Device log (usb_log task) -------------------------------------------- */

/* Addresses of new devices, set by the client callback and logged by the task
 * outside it (a client may not open devices inside its callback). */
static volatile uint8_t g_new_devices[8];
static volatile int g_new_device_count;
static usb_host_client_handle_t g_log_client;

static void log_client_event(const usb_host_client_event_msg_t *msg, void *arg) {
    (void)arg;
    if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV &&
        g_new_device_count < (int)sizeof(g_new_devices)) {
        g_new_devices[g_new_device_count++] = msg->new_dev.address;
    }
}

static const char *speed_name(usb_speed_t speed) {
    switch (speed) {
        case USB_SPEED_LOW: return "low speed";
        case USB_SPEED_FULL: return "full speed";
        case USB_SPEED_HIGH: return "high speed";
        default: return "unknown speed";
    }
}

static void log_device(uint8_t address) {
    usb_device_handle_t device;
    if (usb_host_device_open(g_log_client, address, &device) != ESP_OK) {
        ESP_LOGW(TAG, "USB device at address %d could not be opened", address);
        return;
    }
    usb_device_info_t info;
    const usb_device_desc_t *desc = NULL;
    const usb_config_desc_t *config = NULL;
    if (usb_host_device_info(device, &info) == ESP_OK &&
        usb_host_get_device_descriptor(device, &desc) == ESP_OK && desc != NULL) {
        ESP_LOGI(TAG, "USB device connected: address %d, %04x:%04x, %s, device class 0x%02x",
                 address, desc->idVendor, desc->idProduct, speed_name(info.speed),
                 desc->bDeviceClass);
    }
    /* Interface classes: 0x03 is HID; 0xff (vendor) is what XInput pads use. */
    if (usb_host_get_active_config_descriptor(device, &config) == ESP_OK && config != NULL) {
        const uint8_t *bytes = (const uint8_t *)config;
        int total = config->wTotalLength;
        int offset = 0;
        while (offset + 2 <= total && bytes[offset] >= 2) {
            if (bytes[offset + 1] == USB_B_DESCRIPTOR_TYPE_INTERFACE && offset + 9 <= total) {
                ESP_LOGI(TAG, "  interface %d: class 0x%02x subclass 0x%02x protocol 0x%02x%s",
                         bytes[offset + 2], bytes[offset + 5], bytes[offset + 6],
                         bytes[offset + 7], bytes[offset + 5] == 0x03 ? " (HID)" : "");
            }
            offset += bytes[offset];
        }
    }
    usb_host_device_close(g_log_client, device);
}

static void usb_log_task(void *arg) {
    (void)arg;
    for (;;) {
        usb_host_client_handle_events(g_log_client, pdMS_TO_TICKS(100));
        while (g_new_device_count > 0) {
            uint8_t address = g_new_devices[--g_new_device_count];
            log_device(address);
        }
    }
}

static void start_device_log(void) {
    const usb_host_client_config_t config = {
        .is_synchronous = false,
        .max_num_event_msg = 5,
        .async = {
            .client_event_callback = log_client_event,
            .callback_arg = NULL,
        },
    };
    if (usb_host_client_register(&config, &g_log_client) != ESP_OK) {
        ESP_LOGW(TAG, "USB device log not available");
        return;
    }
    if (xTaskCreate(usb_log_task, "usb_log", PRG32_USB_HID_TASK_STACK, NULL,
                    PRG32_USB_LIB_TASK_PRIORITY, NULL) != pdPASS) {
        ESP_LOGW(TAG, "cannot start the USB device log task");
    }
}

/* ---- Input reports (HID driver task) ------------------------------------- */

/* With g_lock held: let go of every button, key, axis, and mouse button the
 * interface holds, as if it had sent an empty report. */
static void release_input_locked(usb_hid_slot_t *slot) {
    memset(&slot->state, 0, sizeof(slot->state));
    slot->keyboard_buttons = 0;
    memset(&slot->mouse_state, 0, sizeof(slot->mouse_state));
}

static void clear_slot(usb_hid_slot_t *slot) {
    prg32_port_lock(&g_lock);
    slot->in_use = 0;
    slot->started = 0;
    slot->handle = NULL;
    release_input_locked(slot);
    memset(&slot->keyboard_text, 0, sizeof(slot->keyboard_text));
    slot->has_last_report = 0;
    slot->address = 0;
    slot->interface_number = 0;
    slot->restarts_in_row = 0;
    prg32_port_unlock(&g_lock);
}

/* Queue a message for usb_hid_task without waiting: the senders run on the
 * HID driver's task, which must not block. A lost message is counted. */
static void post_message(const usb_hid_event_t *message) {
    if (g_events != NULL && xQueueSend(g_events, message, 0) == pdTRUE) {
        return;
    }
    ESP_LOGW(TAG, "USB HID queue full: message %d lost", (int)message->kind);
    prg32_port_lock(&g_lock);
    g_timing.lost_events++;
    prg32_port_unlock(&g_lock);
}

/* Whether the slot still belongs to this interface. A device unplugged while
 * usb_hid_task opens it is closed and its slot cleared by interface_event on
 * the HID task; the open must then leave the slot alone (and not close the
 * handle twice), or a slot would stay started with no device. */
static int slot_owns(usb_hid_slot_t *slot, hid_host_device_handle_t handle) {
    prg32_port_lock(&g_lock);
    int owns = slot->in_use && slot->handle == handle;
    prg32_port_unlock(&g_lock);
    return owns;
}

/* An open or start failed: close the interface and free its slot, unless a
 * disconnection already did both. */
static void give_up_slot(usb_hid_slot_t *slot, hid_host_device_handle_t handle) {
    if (slot_owns(slot, handle)) {
        hid_host_device_close(handle);
        clear_slot(slot);
    }
}

#if PRG32_USB_HID_LOG_REPORTS
static void log_report(const uint8_t *report, size_t length, uint32_t buttons, int x, int y) {
    char hex[3 * PRG32_USB_HID_REPORT_MAX + 1];
    size_t used = 0;
    for (size_t i = 0; i < length && used + 4 <= sizeof(hex); ++i) {
        used += (size_t)snprintf(hex + used, sizeof(hex) - used, "%02x ", report[i]);
    }
    hex[used] = '\0';
    ESP_LOGI(TAG, "report %s-> buttons 0x%03lx x %d y %d", hex, (unsigned long)buttons, x, y);
}
#endif

static void interface_event(hid_host_device_handle_t handle,
                            const hid_host_interface_event_t event, void *arg) {
    usb_hid_slot_t *slot = (usb_hid_slot_t *)arg;
    switch (event) {
        case HID_HOST_INTERFACE_EVENT_INPUT_REPORT: {
            uint8_t report[PRG32_USB_HID_REPORT_MAX];
            size_t length = 0;
            uint64_t arrived_us = prg32_port_time_us();
            if (hid_host_device_get_raw_input_report_data(handle, report, sizeof(report),
                                                          &length) != ESP_OK) {
                break;
            }
            uint32_t now_ms = prg32_ticks_ms();
            int changed = 0;
            /* This task is the only writer of the slot's states, so it may
             * read them without the lock; it publishes new ones under it. A
             * report belongs to one part of the interface: the report ID
             * tells which, and the other decoders return 0. */
            prg32_hid_gamepad_state_t state = slot->state;
            if (prg32_hid_gamepad_decode(&slot->layout, report, length, &state)) {
#if PRG32_USB_HID_LOG_REPORTS
                if (state.buttons != slot->state.buttons || state.x != slot->state.x ||
                    state.y != slot->state.y) {
                    log_report(report, length, state.buttons, state.x, state.y);
                }
#endif
                changed |= state.buttons != slot->state.buttons ||
                           state.x != slot->state.x || state.y != slot->state.y;
                prg32_port_lock(&g_lock);
                slot->state = state;
                prg32_port_unlock(&g_lock);
            }
            uint32_t keys = slot->keyboard_buttons;
            if (prg32_hid_keyboard_decode(&slot->keyboard, report, length, &keys)) {
#if PRG32_USB_HID_LOG_REPORTS
                if (keys != slot->keyboard_buttons) {
                    log_report(report, length, keys, 0, 0);
                }
#endif
                changed |= keys != slot->keyboard_buttons;
                prg32_port_lock(&g_lock);
                slot->keyboard_buttons = keys;
                prg32_port_unlock(&g_lock);
            }
            /* Newly pressed keys also become typed characters for
             * prg32_read_key() (ABI 1.16). */
            uint16_t typed[PRG32_HID_KEYBOARD_ARRAY_MAX];
            int typed_count = prg32_hid_keyboard_typed(&slot->keyboard, report, length,
                                                       &slot->keyboard_text, typed,
                                                       PRG32_HID_KEYBOARD_ARRAY_MAX);
            for (int i = 0; i < typed_count; ++i) {
                prg32_key_push(typed[i]);
            }
            prg32_hid_mouse_state_t mouse = slot->mouse_state;
            if (prg32_hid_mouse_decode(&slot->mouse, report, length, now_ms, &mouse)) {
#if PRG32_USB_HID_LOG_REPORTS
                int mouse_x;
                int mouse_y;
                prg32_hid_mouse_axes(&mouse, now_ms, &mouse_x, &mouse_y);
                log_report(report, length, prg32_hid_mouse_buttons(&mouse, now_ms),
                           mouse_x, mouse_y);
                ESP_LOGI(TAG, "mouse dx %ld dy %ld wheel %ld buttons 0x%02x",
                         (long)mouse.report_dx, (long)mouse.report_dy,
                         (long)mouse.report_wheel, mouse.mouse_buttons);
#endif
                changed |= mouse.buttons != slot->mouse_state.buttons ||
                           mouse.report_dx != 0 || mouse.report_dy != 0;
                prg32_port_lock(&g_lock);
                slot->mouse_state = mouse;
                prg32_port_unlock(&g_lock);
                /* The report's own movement, for prg32_read_mouse()
                 * (ABI 1.16). */
                prg32_mouse_move(mouse.report_dx, mouse.report_dy, mouse.report_wheel);
            }
            uint64_t published_us = prg32_port_time_us();
            prg32_port_lock(&g_lock);
            prg32_input_latency_add(&g_timing.decode, (uint32_t)(published_us - arrived_us));
            g_timing.reports++;
            if (changed) {
                g_timing.changes++;
                if (!g_change_pending) {
                    g_change_pending = 1;
                    g_change_us = arrived_us;
                }
            }
            if (slot->has_last_report) {
                uint64_t gap = arrived_us - slot->last_report_us;
                prg32_input_latency_add(&g_timing.interval,
                                        gap > UINT32_MAX ? UINT32_MAX : (uint32_t)gap);
            }
            /* A good report: a restart after a later error starts afresh. */
            slot->restarts_in_row = 0;
            prg32_port_unlock(&g_lock);
            slot->last_report_us = arrived_us;
            slot->has_last_report = 1;
            break;
        }
        case HID_HOST_INTERFACE_EVENT_DISCONNECTED:
            /* Release every button and axis of the device at once. */
            ESP_LOGI(TAG, "USB HID device disconnected");
            hid_host_device_close(handle);
            clear_slot(slot);
            prg32_port_lock(&g_lock);
            g_timing.disconnects++;
            prg32_port_unlock(&g_lock);
            break;
        case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR: {
            /* The driver does not submit the interface's IN transfer again
             * after an error, so no report would ever come: the device would
             * stay with its last buttons held until it is unplugged. Release
             * its input now and let usb_hid_task restart the interface. */
            ESP_LOGW(TAG, "USB HID transfer error on address %d interface %d",
                     slot->address, slot->interface_number);
            prg32_port_lock(&g_lock);
            release_input_locked(slot);
            g_timing.transfer_errors++;
            prg32_port_unlock(&g_lock);
            memset(&slot->keyboard_text, 0, sizeof(slot->keyboard_text));
            slot->has_last_report = 0;
            const usb_hid_event_t message = {
                .kind = USB_HID_MSG_RESTART,
                .handle = handle,
                .slot = slot,
            };
            post_message(&message);
            break;
        }
        default:
            break;
    }
}

/* ---- Connection (usb_hid task) ------------------------------------------- */

static usb_hid_slot_t *take_free_slot(void) {
    usb_hid_slot_t *found = NULL;
    prg32_port_lock(&g_lock);
    for (int i = 0; i < PRG32_USB_HID_MAX_DEVICES; ++i) {
        if (!g_slots[i].in_use) {
            g_slots[i].in_use = 1;
            found = &g_slots[i];
            break;
        }
    }
    prg32_port_unlock(&g_lock);
    return found;
}

static void open_device(hid_host_device_handle_t handle) {
    hid_host_dev_params_t params;
    if (hid_host_device_get_params(handle, &params) != ESP_OK) {
        return;
    }
    usb_hid_slot_t *slot = take_free_slot();
    if (slot == NULL) {
        ESP_LOGW(TAG, "USB HID interface at address %d ignored: %d interfaces in use",
                 params.addr, PRG32_USB_HID_MAX_DEVICES);
        prg32_port_lock(&g_lock);
        g_timing.ignored++;
        prg32_port_unlock(&g_lock);
        return;
    }
    /* The slot is the interface's from now on: a disconnection during the
     * open finds it by its handle (slot_owns). */
    prg32_port_lock(&g_lock);
    slot->handle = handle;
    slot->address = params.addr;
    slot->interface_number = params.iface_num;
    prg32_port_unlock(&g_lock);
    const hid_host_device_config_t config = {
        .callback = interface_event,
        .callback_arg = slot,
    };
    esp_err_t err = hid_host_device_open(handle, &config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "USB HID open failed: %s", esp_err_to_name(err));
        clear_slot(slot);
        prg32_port_lock(&g_lock);
        g_timing.failed++;
        prg32_port_unlock(&g_lock);
        return;
    }
    if (!slot_owns(slot, handle)) {
        /* Unplugged during the open: interface_event closed it. Only this
         * task takes slots, so none was reused meanwhile. */
        return;
    }

    size_t desc_len = 0;
    const uint8_t *desc = hid_host_get_report_descriptor(handle, &desc_len);
#if PRG32_USB_HID_LOG_REPORTS
    /* The report descriptor, 32 bytes a line, to work out a new device. */
    for (size_t at = 0; desc != NULL && at < desc_len; at += 32) {
        char hex[3 * 32 + 1];
        size_t used = 0;
        for (size_t i = at; i < desc_len && i < at + 32; ++i) {
            used += (size_t)snprintf(hex + used, sizeof(hex) - used, "%02x ", desc[i]);
        }
        hex[used] = '\0';
        ESP_LOGI(TAG, "descriptor %d/%d+%u: %s", params.addr, params.iface_num,
                 (unsigned)at, hex);
    }
#endif
    int has_pad = prg32_hid_gamepad_parse(desc, desc_len, &slot->layout);
    int has_keyboard = prg32_hid_keyboard_parse(desc, desc_len, &slot->keyboard);
    int has_mouse = prg32_hid_mouse_parse(desc, desc_len, &slot->mouse);
    int boot = 0;

    /* A boot keyboard or mouse whose report descriptor could not be read is
     * switched to the boot protocol, whose reports are fixed by HID 1.11
     * (appendix B), and read with that layout. */
    if (!has_pad && !has_keyboard && !has_mouse &&
        params.sub_class == HID_SUBCLASS_BOOT_INTERFACE &&
        (params.proto == HID_PROTOCOL_KEYBOARD || params.proto == HID_PROTOCOL_MOUSE) &&
        hid_class_request_set_protocol(handle, HID_REPORT_PROTOCOL_BOOT) == ESP_OK) {
        boot = 1;
        if (params.proto == HID_PROTOCOL_KEYBOARD) {
            has_keyboard = prg32_hid_keyboard_parse(PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR,
                                                    PRG32_HID_BOOT_KEYBOARD_DESCRIPTOR_SIZE,
                                                    &slot->keyboard);
        } else {
            has_mouse = prg32_hid_mouse_parse(PRG32_HID_BOOT_MOUSE_DESCRIPTOR,
                                              PRG32_HID_BOOT_MOUSE_DESCRIPTOR_SIZE,
                                              &slot->mouse);
        }
    }

    if (!has_pad && !has_keyboard && !has_mouse) {
        /* Media keys, vendor interfaces, and others: nothing to read. */
        ESP_LOGI(TAG, "USB HID interface %d at address %d is not a game controller, "
                 "keyboard, or mouse (protocol %d), ignored",
                 params.iface_num, params.addr, params.proto);
        give_up_slot(slot, handle);
        return;
    }

    /* A controller in the known-controllers table gets its own buttons. */
    const char *known = NULL;
    hid_host_dev_info_t info;
    if (has_pad && hid_host_get_device_info(handle, &info) == ESP_OK) {
        known = prg32_hid_gamepad_use_device(&slot->layout, info.VID, info.PID);
    }

    err = hid_host_device_start(handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "USB HID start failed: %s", esp_err_to_name(err));
        give_up_slot(slot, handle);
        prg32_port_lock(&g_lock);
        g_timing.failed++;
        prg32_port_unlock(&g_lock);
        return;
    }
    prg32_port_lock(&g_lock);
    if (!slot->in_use || slot->handle != handle) {
        /* Unplugged while it was opened: interface_event has closed it. */
        prg32_port_unlock(&g_lock);
        ESP_LOGI(TAG, "USB HID interface at address %d left before it started", params.addr);
        return;
    }
    slot->started = 1;
    g_timing.connects++;
    uint32_t started = 0;
    for (int i = 0; i < PRG32_USB_HID_MAX_DEVICES; ++i) {
        started += g_slots[i].started ? 1u : 0u;
    }
    if (started > g_timing.max_devices) {
        g_timing.max_devices = started;
    }
    prg32_port_unlock(&g_lock);
    if (has_pad) {
        ESP_LOGI(TAG, "USB game controller connected: address %d, %s, report ID %d, "
                 "%d buttons, axes %s, hat %s, buttons %s",
                 params.addr,
                 slot->layout.usage == 0x05 ? "gamepad" : "joystick",
                 slot->layout.report_id,
                 slot->layout.button_count,
                 (slot->layout.x.bit_size && slot->layout.y.bit_size) ? "yes" : "no",
                 slot->layout.hat.bit_size ? "yes" : "no",
                 known ? known : "generic table");
    }
    if (has_keyboard) {
        ESP_LOGI(TAG, "USB keyboard connected: address %d, interface %d, report ID %d, "
                 "%s%s", params.addr, params.iface_num, slot->keyboard.report_id,
                 slot->keyboard.array.bit_size ? "key array" : "key bitmap",
                 boot ? ", boot protocol" : "");
    }
    if (has_mouse) {
        ESP_LOGI(TAG, "USB mouse connected: address %d, interface %d, report ID %d, "
                 "%d-bit movement, %s%s", params.addr, params.iface_num, slot->mouse.report_id,
                 slot->mouse.x.bit_size, slot->mouse.wheel.bit_size ? "wheel" : "no wheel",
                 boot ? ", boot protocol" : "");
    }
}

/* The HID driver calls this from its own task, which must keep running for
 * hid_host_device_open() to finish; so the open happens in usb_hid_task. */
static void driver_event(hid_host_device_handle_t handle,
                         const hid_host_driver_event_t event, void *arg) {
    (void)arg;
    const usb_hid_event_t message = {
        .kind = USB_HID_MSG_DRIVER,
        .handle = handle,
        .event = event,
    };
    post_message(&message);
}

/* After a transfer error: stop the interface (halt, flush, and clear its IN
 * endpoint) and start it again, which submits a new IN transfer. A device
 * that keeps failing is closed after PRG32_USB_HID_MAX_RESTARTS tries in a
 * row; unplugging and replugging it opens it afresh. */
static void restart_device(usb_hid_slot_t *slot, hid_host_device_handle_t handle) {
    prg32_port_lock(&g_lock);
    int owned = slot->in_use && slot->started && slot->handle == handle;
    int tries = owned ? ++slot->restarts_in_row : 0;
    prg32_port_unlock(&g_lock);
    if (!owned) {
        return;  /* unplugged or closed meanwhile */
    }
    if (tries > PRG32_USB_HID_MAX_RESTARTS) {
        ESP_LOGW(TAG, "USB HID interface at address %d keeps failing: closed; replug it",
                 slot->address);
        give_up_slot(slot, handle);
        prg32_port_lock(&g_lock);
        g_timing.failed++;
        prg32_port_unlock(&g_lock);
        return;
    }
    /* The stop may report an endpoint already halted by the error; the
     * start below tells whether the interface came back. */
    (void)hid_host_device_stop(handle);
    vTaskDelay(pdMS_TO_TICKS(10 * tries));
    if (!slot_owns(slot, handle)) {
        return;
    }
    esp_err_t err = hid_host_device_start(handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "USB HID restart failed: %s", esp_err_to_name(err));
        give_up_slot(slot, handle);
        prg32_port_lock(&g_lock);
        g_timing.failed++;
        prg32_port_unlock(&g_lock);
        return;
    }
    prg32_port_lock(&g_lock);
    g_timing.restarts++;
    prg32_port_unlock(&g_lock);
    ESP_LOGI(TAG, "USB HID interface at address %d restarted (try %d)", slot->address, tries);
}

static void usb_hid_task(void *arg) {
    (void)arg;
    usb_hid_event_t message;
    for (;;) {
        if (xQueueReceive(g_events, &message, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (message.kind == USB_HID_MSG_RESTART) {
            restart_device(message.slot, message.handle);
        } else if (message.event == HID_HOST_DRIVER_EVENT_CONNECTED) {
            open_device(message.handle);
        }
    }
}

/* ---- Firmware interface --------------------------------------------------- */

void prg32_usb_hid_init(void) {
    if (g_ready) {
        return;
    }
    prg32_input_latency_init(&g_timing.decode, LATENCY_DECODE_BUCKET_US);
    prg32_input_latency_init(&g_timing.read, LATENCY_READ_BUCKET_US);
    prg32_input_latency_init(&g_timing.interval, LATENCY_INTERVAL_BUCKET_US);
    g_events = xQueueCreate(8, sizeof(usb_hid_event_t));
    if (g_events == NULL) {
        ESP_LOGE(TAG, "no memory for the USB HID queue");
        return;
    }
    if (xTaskCreate(usb_lib_task, "usb_lib", PRG32_USB_HID_TASK_STACK,
                    xTaskGetCurrentTaskHandle(), PRG32_USB_LIB_TASK_PRIORITY,
                    NULL) != pdPASS) {
        ESP_LOGE(TAG, "cannot start the USB host task");
        return;
    }
    uint32_t installed = 0;
    if (xTaskNotifyWait(0, UINT32_MAX, &installed, pdMS_TO_TICKS(1000)) != pdTRUE ||
        !installed) {
        ESP_LOGE(TAG, "USB host did not start; USB HID input is off");
        return;
    }
    start_device_log();
    const hid_host_driver_config_t driver_config = {
        .create_background_task = true,
        .task_priority = PRG32_USB_HID_TASK_PRIORITY,
        .stack_size = PRG32_USB_HID_TASK_STACK,
        .core_id = tskNO_AFFINITY,
        .callback = driver_event,
        .callback_arg = NULL,
    };
    esp_err_t err = hid_host_install(&driver_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "HID host install failed: %s", esp_err_to_name(err));
        return;
    }
    if (xTaskCreate(usb_hid_task, "usb_hid", PRG32_USB_HID_TASK_STACK, NULL,
                    PRG32_USB_HID_TASK_PRIORITY, NULL) != pdPASS) {
        ESP_LOGE(TAG, "cannot start the USB HID task");
        return;
    }
    g_ready = 1;
    ESP_LOGI(TAG, "USB host ready for HID game controllers, keyboards, and mice");
}

uint32_t prg32_usb_hid_read(void) {
    if (!g_ready) {
        return 0;
    }
    uint32_t now_ms = prg32_ticks_ms();
    uint32_t buttons = 0;
    prg32_port_lock(&g_lock);
    note_read_locked();
    for (int i = 0; i < PRG32_USB_HID_MAX_DEVICES; ++i) {
        const usb_hid_slot_t *slot = &g_slots[i];
        if (slot->started) {
            buttons |= slot->state.buttons;
            buttons |= slot->keyboard_buttons;
            if (slot->mouse.valid) {
                buttons |= prg32_hid_mouse_buttons(&slot->mouse_state, now_ms);
            }
        }
    }
    prg32_port_unlock(&g_lock);
    return buttons;
}

int prg32_usb_hid_mouse(uint8_t *buttons) {
    int mice = 0;
    uint8_t down = 0;
    if (g_ready) {
        prg32_port_lock(&g_lock);
        note_read_locked();
        for (int i = 0; i < PRG32_USB_HID_MAX_DEVICES; ++i) {
            const usb_hid_slot_t *slot = &g_slots[i];
            if (slot->started && slot->mouse.valid) {
                mice++;
                down |= slot->mouse_state.mouse_buttons;
            }
        }
        prg32_port_unlock(&g_lock);
    }
    if (buttons) {
        *buttons = down;
    }
    return mice;
}

int prg32_usb_hid_get_axes(int *out_x, int *out_y) {
    int x = 0;
    int y = 0;
    int has_axes = 0;
    if (g_ready) {
        uint32_t now_ms = prg32_ticks_ms();
        /* Each slot offers two sources, its controller's stick (2 * i) and
         * its mouse's movement (2 * i + 1); one of them, chosen by
         * prg32_input_analog_select(), drives both axes (Phase E increment
         * 6). Before, the first device moving each axis drove it, so X and Y
         * could come from two devices. */
        int xs[2 * PRG32_USB_HID_MAX_DEVICES] = {0};
        int ys[2 * PRG32_USB_HID_MAX_DEVICES] = {0};
        prg32_port_lock(&g_lock);
        note_read_locked();
        for (int i = 0; i < PRG32_USB_HID_MAX_DEVICES; ++i) {
            const usb_hid_slot_t *slot = &g_slots[i];
            if (!slot->started) {
                continue;
            }
            if (slot->state.has_axes) {
                has_axes = 1;
                xs[2 * i] = slot->state.x;
                ys[2 * i] = slot->state.y;
            }
            if (slot->mouse.valid) {
                prg32_hid_mouse_axes(&slot->mouse_state, now_ms, &xs[2 * i + 1], &ys[2 * i + 1]);
                has_axes = 1;
            }
        }
        int source = prg32_input_analog_select(&g_axes_arbiter, xs, ys,
                                               2 * PRG32_USB_HID_MAX_DEVICES);
        if (source >= 0) {
            x = xs[source];
            y = ys[source];
        }
        prg32_port_unlock(&g_lock);
    }
    if (out_x) {
        *out_x = x;
    }
    if (out_y) {
        *out_y = y;
    }
    return has_axes;
}

/* One histogram as JSON: the totals and the non-empty buckets as
 * [index, count] pairs, so a client can subtract two readings. */
static void add_latency(cJSON *root, const char *name, const prg32_input_latency_t *latency) {
    cJSON *obj = cJSON_AddObjectToObject(root, name);
    if (obj == NULL) {
        return;
    }
    cJSON_AddNumberToObject(obj, "bucket_us", latency->bucket_us);
    cJSON_AddNumberToObject(obj, "count", latency->count);
    cJSON_AddNumberToObject(obj, "overflow", latency->overflow);
    cJSON_AddNumberToObject(obj, "max_us", latency->max_us);
    cJSON_AddNumberToObject(obj, "total_us", (double)latency->total_us);
    cJSON_AddNumberToObject(obj, "p50_us", prg32_input_latency_percentile(latency, 50));
    cJSON_AddNumberToObject(obj, "p95_us", prg32_input_latency_percentile(latency, 95));
    cJSON *buckets = cJSON_AddArrayToObject(obj, "buckets");
    for (uint32_t i = 0; buckets != NULL && i < PRG32_INPUT_LATENCY_BUCKETS; ++i) {
        if (latency->counts[i] != 0) {
            cJSON *pair = cJSON_CreateArray();
            cJSON_AddItemToArray(pair, cJSON_CreateNumber(i));
            cJSON_AddItemToArray(pair, cJSON_CreateNumber(latency->counts[i]));
            cJSON_AddItemToArray(buckets, pair);
        }
    }
}

char *prg32_usb_hid_latency_json(void) {
    /* A copy, so the lock is not held while the JSON is built. */
    usb_hid_timing_t *copy = malloc(sizeof(*copy));
    if (copy == NULL) {
        return NULL;
    }
    uint32_t devices = 0;
    /* The started interfaces, in slot order: address, interface number, and
     * which parts it has. */
    struct {
        uint8_t address;
        uint8_t interface_number;
        uint8_t controller;
        uint8_t keyboard;
        uint8_t mouse;
    } open[PRG32_USB_HID_MAX_DEVICES];
    prg32_port_lock(&g_lock);
    *copy = g_timing;
    for (int i = 0; i < PRG32_USB_HID_MAX_DEVICES; ++i) {
        const usb_hid_slot_t *slot = &g_slots[i];
        if (slot->started) {
            open[devices].address = slot->address;
            open[devices].interface_number = slot->interface_number;
            open[devices].controller = slot->layout.valid ? 1u : 0u;
            open[devices].keyboard = slot->keyboard.valid ? 1u : 0u;
            open[devices].mouse = slot->mouse.valid ? 1u : 0u;
            devices++;
        }
    }
    prg32_port_unlock(&g_lock);
    cJSON *root = cJSON_CreateObject();
    char *json = NULL;
    if (root != NULL) {
        cJSON_AddBoolToObject(root, "usb_hid", g_ready != 0);
        cJSON_AddNumberToObject(root, "devices", devices);
        cJSON_AddNumberToObject(root, "max_devices", copy->max_devices);
        cJSON_AddNumberToObject(root, "reports", copy->reports);
        cJSON_AddNumberToObject(root, "changes", copy->changes);
        cJSON_AddNumberToObject(root, "connects", copy->connects);
        cJSON_AddNumberToObject(root, "disconnects", copy->disconnects);
        cJSON_AddNumberToObject(root, "ignored", copy->ignored);
        cJSON_AddNumberToObject(root, "failed", copy->failed);
        cJSON_AddNumberToObject(root, "transfer_errors", copy->transfer_errors);
        cJSON_AddNumberToObject(root, "restarts", copy->restarts);
        cJSON_AddNumberToObject(root, "lost_events", copy->lost_events);
        cJSON *list = cJSON_AddArrayToObject(root, "interfaces");
        for (uint32_t i = 0; list != NULL && i < devices; ++i) {
            cJSON *item = cJSON_CreateObject();
            if (item == NULL) {
                break;
            }
            cJSON_AddNumberToObject(item, "address", open[i].address);
            cJSON_AddNumberToObject(item, "interface", open[i].interface_number);
            cJSON_AddBoolToObject(item, "controller", open[i].controller);
            cJSON_AddBoolToObject(item, "keyboard", open[i].keyboard);
            cJSON_AddBoolToObject(item, "mouse", open[i].mouse);
            cJSON_AddItemToArray(list, item);
        }
        add_latency(root, "decode", &copy->decode);
        add_latency(root, "read", &copy->read);
        add_latency(root, "interval", &copy->interval);
        json = cJSON_PrintUnformatted(root);
        cJSON_Delete(root);
    }
    free(copy);
    return json;
}

#else /* !CONFIG_PRG32_USB_HID: ESP32-C6, QEMU, and host harnesses */

#include <stdlib.h>
#include <string.h>

char *prg32_usb_hid_latency_json(void) {
    static const char NONE[] = "{\"usb_hid\":false}";
    char *json = malloc(sizeof(NONE));
    if (json != NULL) {
        memcpy(json, NONE, sizeof(NONE));
    }
    return json;
}

int prg32_usb_hid_mouse(uint8_t *buttons) {
    if (buttons) {
        *buttons = 0;
    }
    return 0;
}

void prg32_usb_hid_init(void) {
}

uint32_t prg32_usb_hid_read(void) {
    return 0;
}

int prg32_usb_hid_get_axes(int *out_x, int *out_y) {
    if (out_x) {
        *out_x = 0;
    }
    if (out_y) {
        *out_y = 0;
    }
    return 0;
}

#endif
