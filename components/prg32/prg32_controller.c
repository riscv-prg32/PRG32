#include "prg32.h"
#include "prg32_config.h"
#include "prg32_input_common.h"
#include "prg32_port.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdbool.h>
#include <string.h>

#ifndef PRG32_RESTART_HOTKEY_ENABLE
#define PRG32_RESTART_HOTKEY_ENABLE 1
#endif

#ifndef PRG32_PIN_BTN_SELECT
#define PRG32_PIN_BTN_SELECT PRG32_PIN_BTN_START
#endif

#define PRG32_RESTART_HOTKEY_P1 \
    (PRG32_BTN_A | PRG32_BTN_B | PRG32_BTN_DOWN)
/* Long enough that a game's own use of the three buttons does not restart. */
#define PRG32_RESTART_HOTKEY_HOLD_MS 2000u

static const char *TAG = "prg32_controller";

uint32_t prg32_qemu_input_read(void);

/*
 * PRG32 controller layer.
 *
 * The runtime reads the reference GPIO joystick on hardware, USB HID game
 * controllers on the ESP32-P4 (prg32_usb_hid.c), QEMU keyboard input on
 * desktop builds, diagnostic input used by tests, and remote keys sent by a
 * developer through the device protocol.
 *
 * The game sees only the stable PRG32 bitmask:
 * LEFT/RIGHT/UP/DOWN/SELECT/A/B/C/D/L/R. The sources' masks are joined, then
 * LEFT with RIGHT and UP with DOWN cancel (prg32_input_cancel_opposing).
 * This is intentionally similar to memory-mapped input registers on 1980s
 * consoles, which makes it a useful Computer Architecture teaching example.
 */

/* One entry per PRG32_BTN_* button. This table is the only firmware list of
 * remote key names: HELLO and the KEY message both read it, so a new button
 * added here reaches hosts automatically. */
static const struct {
    const char *name;
    uint32_t bit;
} REMOTE_KEYS[PRG32_REMOTE_KEY_COUNT] = {
    {"LEFT", PRG32_BTN_LEFT},
    {"RIGHT", PRG32_BTN_RIGHT},
    {"UP", PRG32_BTN_UP},
    {"DOWN", PRG32_BTN_DOWN},
    {"A", PRG32_BTN_A},
    {"B", PRG32_BTN_B},
    {"START", PRG32_BTN_START},
    {"C", PRG32_BTN_C},
    {"D", PRG32_BTN_D},
    {"L", PRG32_BTN_L},
    {"R", PRG32_BTN_R},
};

/* The protocol task writes this state while the main loop reads it. A game
 * polls once per frame, and one frame can take longer than a short press, so
 * a remote key follows the hold rule of prg32_input_hold_read(): it stays
 * down until its time has passed AND the game has had its read. */
static prg32_port_lock_t g_remote_lock = PRG32_PORT_LOCK_INITIALIZER;
static prg32_input_hold_t g_remote;

static uint32_t read_remote_keys(void) {
    /* Unlocked first look: nearly every read happens with no remote key. */
    if (g_remote.active == 0) {
        return 0;
    }
    uint32_t now_ms = prg32_ticks_ms();
    prg32_port_lock(&g_remote_lock);
    uint32_t state = prg32_input_hold_read(&g_remote, now_ms);
    prg32_port_unlock(&g_remote_lock);
    return state;
}

const char *prg32_controller_remote_name(int index) {
    if (index < 0 || index >= PRG32_REMOTE_KEY_COUNT) {
        return NULL;
    }
    return REMOTE_KEYS[index].name;
}

uint32_t prg32_controller_remote_bit(const char *name) {
    if (!name) {
        return 0;
    }
    /* START and SELECT are two names for one button; see PRG32_BTN_SELECT. */
    if (strcmp(name, "SELECT") == 0) {
        return PRG32_BTN_SELECT;
    }
    for (int i = 0; i < PRG32_REMOTE_KEY_COUNT; ++i) {
        if (strcmp(name, REMOTE_KEYS[i].name) == 0) {
            return REMOTE_KEYS[i].bit;
        }
    }
    return 0;
}

void prg32_controller_remote_press(uint32_t mask, uint32_t hold_ms) {
    uint32_t now_ms = prg32_ticks_ms();
    prg32_port_lock(&g_remote_lock);
    prg32_input_hold_press(&g_remote, mask, now_ms, hold_ms);
    prg32_port_unlock(&g_remote_lock);
}

void prg32_controller_remote_release(uint32_t mask) {
    prg32_port_lock(&g_remote_lock);
    prg32_input_hold_release(&g_remote, mask);
    prg32_port_unlock(&g_remote_lock);
}

uint32_t prg32_controller_remote_active(void) {
    return g_remote.active;
}

/* Typed keys (prg32_read_key, ABI 1.16). The USB HID task (ESP32-P4) and the
 * QEMU keyboard push characters while the cartridge reads them, so both
 * sides go through g_keys_lock. */
static prg32_port_lock_t g_keys_lock = PRG32_PORT_LOCK_INITIALIZER;
static prg32_input_key_queue_t g_keys;

void prg32_key_push(uint16_t key) {
    prg32_port_lock(&g_keys_lock);
    prg32_input_key_push(&g_keys, key);
    prg32_port_unlock(&g_keys_lock);
}

int prg32_key_push_all(const uint16_t *keys, size_t count, unsigned *pending) {
    prg32_port_lock(&g_keys_lock);
    int added = prg32_input_key_push_all(&g_keys, keys, count);
    if (pending) {
        *pending = g_keys.count;
    }
    prg32_port_unlock(&g_keys_lock);
    return added;
}

void prg32_key_clear(void) {
    prg32_port_lock(&g_keys_lock);
    prg32_input_key_clear(&g_keys);
    prg32_port_unlock(&g_keys_lock);
}

uint16_t prg32_read_key(void) {
    /* Unlocked first look: nearly every read finds no key. */
    if (g_keys.count == 0) {
        return 0;
    }
    prg32_port_lock(&g_keys_lock);
    uint16_t key = prg32_input_key_pop(&g_keys);
    prg32_port_unlock(&g_keys_lock);
    return key;
}

/* Mouse movement (prg32_read_mouse, ABI 1.16). The USB HID task (ESP32-P4)
 * adds the movement of each report while the cartridge takes it, so both
 * sides go through g_mouse_lock. Buttons and presence come from the mouse
 * driver itself. */
static prg32_port_lock_t g_mouse_lock = PRG32_PORT_LOCK_INITIALIZER;
static prg32_input_mouse_motion_t g_mouse;

void prg32_mouse_move(int32_t dx, int32_t dy, int32_t wheel) {
    prg32_port_lock(&g_mouse_lock);
    prg32_input_mouse_add(&g_mouse, dx, dy, wheel);
    prg32_port_unlock(&g_mouse_lock);
}

void prg32_mouse_clear(void) {
    prg32_port_lock(&g_mouse_lock);
    memset(&g_mouse, 0, sizeof(g_mouse));
    prg32_port_unlock(&g_mouse_lock);
}

int prg32_read_mouse(prg32_mouse_t *mouse) {
    uint8_t buttons = 0;
    int present = prg32_usb_hid_mouse(&buttons) > 0;
    if (mouse == NULL) {
        return present;
    }
    memset(mouse, 0, sizeof(*mouse));
    prg32_port_lock(&g_mouse_lock);
    if (present) {
        prg32_input_mouse_take(&g_mouse, &mouse->dx, &mouse->dy, &mouse->wheel);
    } else {
        /* Movement left by a mouse unplugged since the last call is
         * dropped, not handed to the next mouse's first read. */
        memset(&g_mouse, 0, sizeof(g_mouse));
    }
    prg32_port_unlock(&g_mouse_lock);
    mouse->buttons = present ? buttons : 0;
    return present;
}

static uint32_t read_gpio_buttons(void) {
    uint32_t v = 0;
#if defined(CONFIG_PRG32_JOYSTICK_ANALOG) && CONFIG_PRG32_JOYSTICK_ANALOG
    v |= prg32_joystick_analog_read();
#elif defined(CONFIG_PRG32_JOYSTICK_DIGITAL) && CONFIG_PRG32_JOYSTICK_DIGITAL
    v |= prg32_joystick_digital_read();
#endif

    if (PRG32_PIN_BTN_A >= 0 && !gpio_get_level(PRG32_PIN_BTN_A)) {
        v |= PRG32_BTN_A;
    }
    /* A stick's push switch is a second A button (waveshare_none_esp32p4devkit_ili9341_es8311). */
    if (PRG32_PIN_JOYSTICK_CLICK >= 0 && !gpio_get_level(PRG32_PIN_JOYSTICK_CLICK)) {
        v |= PRG32_BTN_A;
    }
    if (PRG32_PIN_BTN_B >= 0 && !gpio_get_level(PRG32_PIN_BTN_B)) {
        v |= PRG32_BTN_B;
    }
    if (PRG32_PIN_BTN_C >= 0 && !gpio_get_level(PRG32_PIN_BTN_C)) {
        v |= PRG32_BTN_C;
    }
    if (PRG32_PIN_BTN_D >= 0 && !gpio_get_level(PRG32_PIN_BTN_D)) {
        v |= PRG32_BTN_D;
    }
    if (PRG32_PIN_BTN_L >= 0 && !gpio_get_level(PRG32_PIN_BTN_L)) {
        v |= PRG32_BTN_L;
    }
    if (PRG32_PIN_BTN_R >= 0 && !gpio_get_level(PRG32_PIN_BTN_R)) {
        v |= PRG32_BTN_R;
    }
    if (PRG32_PIN_BTN_START >= 0 && !gpio_get_level(PRG32_PIN_BTN_START)) {
        v |= PRG32_BTN_START;
    }
    if (PRG32_PIN_BTN_SELECT >= 0 && !gpio_get_level(PRG32_PIN_BTN_SELECT)) {
        v |= PRG32_BTN_SELECT;
    }
    return v;
}

#if PRG32_RESTART_HOTKEY_ENABLE
/* The main loop and the HTTP and protocol tasks all read the controller. */
static prg32_port_lock_t g_restart_lock = PRG32_PORT_LOCK_INITIALIZER;
static prg32_input_long_press_t g_restart_press;

static bool restart_hotkey_held(uint32_t buttons) {
    bool down = (buttons & PRG32_RESTART_HOTKEY_P1) == PRG32_RESTART_HOTKEY_P1;
    prg32_port_lock(&g_restart_lock);
    bool held = prg32_input_long_press(&g_restart_press, down, prg32_ticks_ms(),
                                       PRG32_RESTART_HOTKEY_HOLD_MS);
    prg32_port_unlock(&g_restart_lock);
    return held;
}
#endif

uint32_t prg32_controller_read(void) {
    uint32_t v = read_gpio_buttons();
    v |= prg32_usb_hid_read();
    v |= prg32_qemu_input_read();
    v |= prg32_diag_input_state();
    v |= read_remote_keys();
#if PRG32_RESTART_HOTKEY_ENABLE
    /* Checked before opposing directions cancel, so A+B+DOWN restarts even
     * with UP held as well. */
    if (restart_hotkey_held(v)) {
        ESP_LOGW(TAG, "A+B+DOWN held for %u ms: restarting",
                 (unsigned)PRG32_RESTART_HOTKEY_HOLD_MS);
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }
#endif
    /* The sources are joined first and opposing directions cancel on the
     * result (Phase E increment 6), so LEFT from one source and RIGHT from
     * another read as neither, in any order. */
    return prg32_input_cancel_opposing(v);
}

const char *prg32_controller_name(uint32_t bit) {
    switch (bit) {
        case PRG32_BTN_LEFT: return "LEFT";
        case PRG32_BTN_RIGHT: return "RIGHT";
        case PRG32_BTN_UP: return "UP";
        case PRG32_BTN_DOWN: return "DOWN";
        case PRG32_BTN_A: return "A";
        case PRG32_BTN_B: return "B / BACK";
        case PRG32_BTN_C: return "C";
        case PRG32_BTN_D: return "D";
        case PRG32_BTN_L: return "L";
        case PRG32_BTN_R: return "R";
        case PRG32_BTN_START: return "SELECT";
        default: return "UNKNOWN";
    }
}
