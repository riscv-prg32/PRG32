#include "prg32.h"
#include "prg32_config.h"
#include "prg32_input_common.h"
#include "prg32_input_frame.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifndef PRG32_PIN_BTN_SELECT
#define PRG32_PIN_BTN_SELECT PRG32_PIN_BTN_START
#endif

static const char *TAG = "prg32_input";

static void pin_in(const char *name, int p) {
    if (p < 0) {
        return;
    }
    ESP_LOGI(TAG, "input init: %s GPIO%d reset", name, p);
    esp_err_t err = gpio_reset_pin(p);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "input init: %s GPIO%d input", name, p);
        err = gpio_set_direction(p, GPIO_MODE_INPUT);
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "input init: %s GPIO%d pullup", name, p);
        err = gpio_set_pull_mode(p, GPIO_PULLUP_ONLY);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG,
                 "input init: %s GPIO%d failed: %s",
                 name,
                 p,
                 esp_err_to_name(err));
    }
    vTaskDelay(pdMS_TO_TICKS(1));
}

void prg32_input_init(void) {
    ESP_LOGI(TAG, "prg32_input_init START");
#if defined(CONFIG_PRG32_JOYSTICK_ANALOG) && CONFIG_PRG32_JOYSTICK_ANALOG
    prg32_joystick_analog_init();
#elif defined(CONFIG_PRG32_JOYSTICK_DIGITAL) && CONFIG_PRG32_JOYSTICK_DIGITAL
    prg32_joystick_digital_init();
#endif

    pin_in("A", PRG32_PIN_BTN_A);
    pin_in("CLICK (A)", PRG32_PIN_JOYSTICK_CLICK);
    pin_in("B", PRG32_PIN_BTN_B);
    pin_in("C", PRG32_PIN_BTN_C);
    pin_in("D", PRG32_PIN_BTN_D);
    pin_in("L", PRG32_PIN_BTN_L);
    pin_in("R", PRG32_PIN_BTN_R);
    pin_in("START", PRG32_PIN_BTN_START);
    if (PRG32_PIN_BTN_SELECT != PRG32_PIN_BTN_START) {
        pin_in("SELECT", PRG32_PIN_BTN_SELECT);
    }

    pin_in("SETUP", PRG32_PIN_SETUP);
    /* USB game controllers (ESP32-P4 only; does nothing elsewhere). */
    prg32_usb_hid_init();
    /* Bluetooth LE HID devices (ESP32-P4 only; does nothing elsewhere). */
    prg32_ble_hid_init();
    ESP_LOGI(TAG, "prg32_input_init END");
}

/* The analog sources in priority order: the GPIO stick, then the USB
 * devices, then the Bluetooth LE devices (both ESP32-P4), each group
 * choosing among its devices the same way. One of
 * them drives both axes (Phase E increment 6,
 * docs/software/framework_manual.md#input): the one that left rest first
 * keeps them until it is back at rest. Called from the main loop only, the
 * one task that reads the axes. */
enum { ANALOG_GPIO, ANALOG_USB, ANALOG_BLE, ANALOG_SOURCES };
static prg32_input_analog_arbiter_t s_analog;

/* The active analog source's axes, or 0 when every source is at rest. */
static void analog_axes(int *x, int *y) {
    int xs[ANALOG_SOURCES] = {0};
    int ys[ANALOG_SOURCES] = {0};
    prg32_joystick_analog_get_axes(&xs[ANALOG_GPIO], &ys[ANALOG_GPIO]);
    prg32_usb_hid_get_axes(&xs[ANALOG_USB], &ys[ANALOG_USB]);
    prg32_ble_hid_get_axes(&xs[ANALOG_BLE], &ys[ANALOG_BLE]);
    int source = prg32_input_analog_select(&s_analog, xs, ys, ANALOG_SOURCES);
    *x = source >= 0 ? xs[source] : 0;
    *y = source >= 0 ? ys[source] : 0;
}

/* An axis: the active stick's value, or, when the stick leaves it at rest
 * (or there is none), -127, 0, or 127 from the buttons, the remote keys, and
 * the QEMU keys in the same register. */
static int32_t axis_from(int analog, uint32_t buttons, uint32_t negative, uint32_t positive) {
    if (analog != 0) {
        return analog;
    }
    return prg32_input_digital_axis(buttons, negative, positive);
}

/* One input snapshot per frame (prg32_input_frame.h). Written and read only
 * by the task that began the frame. */
static struct {
    int active;
    TaskHandle_t task;
    uint32_t buttons;
    int analog_x;
    int analog_y;
} s_frame;

static int frame_owned(void) {
    return s_frame.active && s_frame.task == xTaskGetCurrentTaskHandle();
}

static void frame_capture(void) {
    s_frame.buttons = prg32_controller_read();
    analog_axes(&s_frame.analog_x, &s_frame.analog_y);
}

uint32_t prg32_input_frame_begin(void) {
    s_frame.task = xTaskGetCurrentTaskHandle();
    frame_capture();
    s_frame.active = 1;
    return s_frame.buttons;
}

void prg32_input_frame_end(void) {
    s_frame.active = 0;
}

uint32_t prg32_input_menu_live(void) {
    if (frame_owned()) {
        frame_capture();
        return s_frame.buttons & PRG32_INPUT_BUTTONS_MASK;
    }
    return prg32_controller_read() & PRG32_INPUT_BUTTONS_MASK;
}

uint32_t prg32_input_read(void) {
    if (frame_owned()) {
        return s_frame.buttons;
    }
    return prg32_controller_read();
}

uint32_t prg32_input_read_player(uint8_t player) {
    if (player == 2) {
        return 0;
    }
    return prg32_input_read() & PRG32_INPUT_BUTTONS_MASK;
}

int32_t prg32_input_axis_x(void) {
    if (frame_owned()) {
        return axis_from(s_frame.analog_x, s_frame.buttons, PRG32_BTN_LEFT, PRG32_BTN_RIGHT);
    }
    int x;
    int y;
    analog_axes(&x, &y);
    return axis_from(x, prg32_controller_read(), PRG32_BTN_LEFT, PRG32_BTN_RIGHT);
}

int32_t prg32_input_axis_y(void) {
    if (frame_owned()) {
        return axis_from(s_frame.analog_y, s_frame.buttons, PRG32_BTN_UP, PRG32_BTN_DOWN);
    }
    int x;
    int y;
    analog_axes(&x, &y);
    return axis_from(y, prg32_controller_read(), PRG32_BTN_UP, PRG32_BTN_DOWN);
}

int prg32_input_axes_raw(int *out_x, int *out_y) {
    return prg32_joystick_analog_get_raw(out_x, out_y);
}

int prg32_input_has_analog(void) {
    if (prg32_joystick_analog_available()) {
        return 1;
    }
    return prg32_usb_hid_get_axes(NULL, NULL) || prg32_ble_hid_get_axes(NULL, NULL);
}

uint32_t prg32_input_read_menu(void) {
    return prg32_input_read() & PRG32_INPUT_BUTTONS_MASK;
}

void prg32_input_wait_released(uint32_t mask) {
    printf("prg32_input_wait_released START\n");
    printf("prg32_input_wait_released mask=%ld\n", mask);
    int stable = 0;
    while (stable < 2) {
        printf("prg32_input_wait_released => prg32_input_menu_live()\n");
        uint32_t input_read_menu = prg32_input_menu_live();
        printf("prg32_input_menu_live() = %ld\n", input_read_menu);
        if ((input_read_menu & mask) == 0) {
            stable++;
        } else {
            stable = 0;
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}
