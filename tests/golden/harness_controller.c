/* Golden controller trace: drives the real input path of one pin profile.
 *
 * Built once per profile by tests/golden/golden.py with
 * components/prg32/prg32_controller.c, prg32_input.c, prg32_joystick_analog.c,
 * prg32_joystick_digital.c, and prg32_diag.c, against main/prg32_config.h and
 * an sdkconfig.h generated from the profile's own defaults files. GPIO levels,
 * ADC readings, NVS, the clock, and the QEMU keyboard are scripted here.
 *
 * The trace records what a cartridge or menu would read: the GPIO-to-button
 * map, how the sources combine, the remote key hold rule, the axis API, the
 * analog stick scaling, dead zone, and direction hysteresis, and the joystick
 * calibration. Each boot scenario runs in a fresh process (fork), because the
 * analog driver measures the stick's rest position once, at init.
 *
 * Usage: harness_controller <out_dir> <profile>
 * Writes <out_dir>/input_<profile>_controller.txt. */
#include "prg32.h"
#include "prg32_config.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(CONFIG_PRG32_JOYSTICK_ANALOG) && CONFIG_PRG32_JOYSTICK_ANALOG && \
    !CONFIG_PRG32_DISPLAY_QEMU_RGB
#define HARNESS_ANALOG 1
#else
#define HARNESS_ANALOG 0
#endif

void prg32_input_init(void);
void prg32_diag_set_input_state(uint32_t input_state);
#include "prg32_input_frame.h"

static FILE *g_out;

static void out(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vfprintf(g_out, fmt, args);
    va_end(args);
    fputc('\n', g_out);
}

/* ---- Scripted platform -------------------------------------------------- */

static int g_level[64];          /* GPIO input levels; 1 = released (pull-up) */
static uint32_t g_now_ms;
static uint32_t g_qemu_keys;
static int g_restarts;

int prg32_host_gpio_get_level(gpio_num_t p) {
    return (p >= 0 && p < 64) ? g_level[p] : 1;
}
uint32_t prg32_ticks_ms(void) { return g_now_ms; }
uint32_t prg32_qemu_input_read(void) { return g_qemu_keys; }
/* The task making the calls: the main loop's, or another (an HTTP or
 * protocol task), for the frame snapshot section. */
static int g_main_task;
static int g_other_task;
static TaskHandle_t g_task = &g_main_task;
TaskHandle_t xTaskGetCurrentTaskHandle(void) { return g_task; }
void esp_restart(void) { g_restarts++; }

/* ADC: GPIO n is ADC1 channel n, as on the ESP32-C6 for GPIO0..6. */
static int g_raw[8];
static int g_adc_fail;
static int g_adc_unit_token;

esp_err_t adc_oneshot_io_to_channel(int io_num, adc_unit_t *unit, adc_channel_t *channel) {
    if (io_num < 0 || io_num > 6) return -1;
    *unit = ADC_UNIT_1;
    *channel = io_num;
    return ESP_OK;
}
esp_err_t adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t *cfg,
                               adc_oneshot_unit_handle_t *handle) {
    (void)cfg;
    *handle = (adc_oneshot_unit_handle_t)(void *)&g_adc_unit_token;
    return ESP_OK;
}
esp_err_t adc_oneshot_config_channel(adc_oneshot_unit_handle_t handle, adc_channel_t channel,
                                     const adc_oneshot_chan_cfg_t *cfg) {
    (void)handle; (void)channel; (void)cfg;
    return ESP_OK;
}
esp_err_t adc_oneshot_del_unit(adc_oneshot_unit_handle_t handle) { (void)handle; return ESP_OK; }
esp_err_t adc_oneshot_read(adc_oneshot_unit_handle_t handle, adc_channel_t channel, int *out_raw) {
    (void)handle;
    if (g_adc_fail || channel < 0 || channel >= 8) return -1;
    *out_raw = g_raw[channel];
    return ESP_OK;
}

/* NVS: one namespace, a handful of u16 keys. */
#define NVS_KEYS 8
static int g_nvs_exists;
static struct { char key[16]; uint16_t value; int used; } g_nvs[NVS_KEYS];

esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *out_handle) {
    (void)name;
    if (mode == NVS_READONLY && !g_nvs_exists) return -1;
    g_nvs_exists = 1;
    *out_handle = 1;
    return ESP_OK;
}
esp_err_t nvs_get_u16(nvs_handle_t handle, const char *key, uint16_t *value) {
    (void)handle;
    for (int i = 0; i < NVS_KEYS; ++i) {
        if (g_nvs[i].used && strcmp(g_nvs[i].key, key) == 0) {
            *value = g_nvs[i].value;
            return ESP_OK;
        }
    }
    return -1;
}
esp_err_t nvs_set_u16(nvs_handle_t handle, const char *key, uint16_t value) {
    (void)handle;
    int slot = -1;
    for (int i = 0; i < NVS_KEYS; ++i) {
        if (g_nvs[i].used && strcmp(g_nvs[i].key, key) == 0) { slot = i; break; }
        if (!g_nvs[i].used && slot < 0) slot = i;
    }
    if (slot < 0) return -1;
    snprintf(g_nvs[slot].key, sizeof(g_nvs[slot].key), "%s", key);
    g_nvs[slot].value = value;
    g_nvs[slot].used = 1;
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t handle) { (void)handle; return ESP_OK; }
void nvs_close(nvs_handle_t handle) { (void)handle; }

static void nvs_preload(const char *const keys[6], const uint16_t values[6]) {
    g_nvs_exists = 1;
    for (int i = 0; i < 6; ++i) nvs_set_u16(1, keys[i], values[i]);
}

static void dump_nvs(void) {
    for (int i = 0; i < NVS_KEYS; ++i) {
        if (g_nvs[i].used) out("  nvs %s=%u", g_nvs[i].key, (unsigned)g_nvs[i].value);
    }
}

static void release_all_gpio(void) {
    for (int i = 0; i < 64; ++i) g_level[i] = 1;
}

/* ---- Trace sections ------------------------------------------------------ */

static void section_names(void) {
    out("[names]");
    for (int i = -1; i <= PRG32_REMOTE_KEY_COUNT; ++i) {
        const char *name = prg32_controller_remote_name(i);
        out("remote_name %d %s", i, name ? name : "(null)");
    }
    static const char *const probes[] = {
        "LEFT", "RIGHT", "UP", "DOWN", "A", "B", "START", "SELECT", "C", "D", "L", "R",
        "a", "", "LEFTX", "BACK"};
    for (unsigned i = 0; i < sizeof(probes) / sizeof(probes[0]); ++i) {
        out("remote_bit \"%s\" %03x", probes[i], (unsigned)prg32_controller_remote_bit(probes[i]));
    }
    out("remote_bit NULL %03x", (unsigned)prg32_controller_remote_bit(NULL));
    for (int b = -1; b <= 11; ++b) {
        uint32_t bit = b < 0 ? 0 : (1u << b);
        out("controller_name %03x %s", (unsigned)bit, prg32_controller_name(bit));
    }
}

static void read_line(const char *label) {
    uint32_t v = prg32_controller_read();
    out("t=%u %s -> %03x active=%03x restarts=%d", (unsigned)g_now_ms, label, (unsigned)v,
        (unsigned)prg32_controller_remote_active(), g_restarts);
}

static void section_gpio(void) {
    out("[gpio] one pin low at a time");
    release_all_gpio();
    for (int pin = 0; pin <= 30; ++pin) {
        g_level[pin] = 0;
        uint32_t v = prg32_controller_read();
        g_level[pin] = 1;
        out("gpio %2d low -> %03x", pin, (unsigned)v);
    }
    out("[gpio] every pin low");
    for (int pin = 0; pin <= 30; ++pin) g_level[pin] = 0;
    read_line("all-low");
    release_all_gpio();
    read_line("released");
}

static void section_sources(void) {
    out("[sources]");
    prg32_diag_set_input_state(PRG32_BTN_C);
    read_line("diag C");
    g_qemu_keys = PRG32_BTN_UP;
    read_line("diag C + qemu UP");
    prg32_controller_remote_press(PRG32_BTN_L, 100);
    read_line("diag C + qemu UP + remote L");
    prg32_diag_set_input_state(0);
    g_qemu_keys = 0;
    prg32_controller_remote_release(UINT32_MAX);
    read_line("cleared");
    out("[sources] restart hotkey A+B+DOWN");
    prg32_controller_remote_press(PRG32_BTN_A | PRG32_BTN_B | PRG32_BTN_DOWN, 0);
    read_line("remote A+B+DOWN");
    prg32_controller_remote_release(UINT32_MAX);
    read_line("released after one read");
    g_qemu_keys = PRG32_BTN_A | PRG32_BTN_B;
    prg32_diag_set_input_state(PRG32_BTN_DOWN);
    read_line("qemu A+B, diag DOWN");
    for (int i = 0; i < 3; ++i) {
        g_now_ms += 666;
        read_line("still held");
    }
    g_qemu_keys = PRG32_BTN_A;
    read_line("B let go at 1998 ms");
    g_qemu_keys = PRG32_BTN_A | PRG32_BTN_B | PRG32_BTN_UP;
    for (int i = 0; i <= 4; ++i) {
        read_line("held again, UP too");
        g_now_ms += 500;
    }
    g_qemu_keys = 0;
    prg32_diag_set_input_state(0);
    read_line("released");
    g_now_ms = 500;
    /* Phase E increment 6: the sources are joined, then LEFT with RIGHT and
     * UP with DOWN cancel, whichever sources pressed them. */
    out("[sources] opposing directions cancel");
    prg32_diag_set_input_state(PRG32_BTN_LEFT);
    g_qemu_keys = PRG32_BTN_RIGHT;
    read_line("diag LEFT, qemu RIGHT");
    prg32_diag_set_input_state(PRG32_BTN_RIGHT | PRG32_BTN_UP);
    g_qemu_keys = PRG32_BTN_LEFT;
    read_line("diag RIGHT+UP, qemu LEFT");
    prg32_diag_set_input_state(PRG32_BTN_A);
    g_qemu_keys = PRG32_BTN_DOWN;
    prg32_controller_remote_press(PRG32_BTN_UP, 0);
    read_line("diag A, qemu DOWN, remote UP");
    prg32_controller_remote_release(UINT32_MAX);
    read_line("diag A, qemu DOWN");
    prg32_diag_set_input_state(0);
    g_qemu_keys = 0;
}

typedef struct {
    uint32_t t;
    char op;           /* p = press, r = release, R = read */
    uint32_t mask;
    uint32_t hold_ms;
} remote_step_t;

static void section_remote(void) {
    static const remote_step_t steps[] = {
        /* A 50 ms press needs both the time and two reads. */
        {1000, 'p', PRG32_BTN_LEFT, 50}, {1000, 'R', 0, 0}, {1020, 'R', 0, 0},
        {1049, 'R', 0, 0}, {1050, 'R', 0, 0}, {1051, 'R', 0, 0},
        /* A zero-length press survives exactly two reads. */
        {2000, 'p', PRG32_BTN_A, 0}, {2000, 'R', 0, 0}, {2000, 'R', 0, 0}, {2000, 'R', 0, 0},
        /* One slow frame: time passes before the first read. */
        {3000, 'p', PRG32_BTN_B, 10}, {3500, 'R', 0, 0}, {3500, 'R', 0, 0}, {3500, 'R', 0, 0},
        /* Pressing again mid-hold restarts both the hold and the read count. */
        {4000, 'p', PRG32_BTN_UP, 100}, {4010, 'R', 0, 0}, {4020, 'R', 0, 0},
        {4090, 'p', PRG32_BTN_UP, 100}, {4101, 'R', 0, 0}, {4189, 'R', 0, 0},
        {4190, 'R', 0, 0}, {4191, 'R', 0, 0},
        /* Two keys with different holds; releasing one. */
        {5000, 'p', PRG32_BTN_RIGHT, 30}, {5000, 'p', PRG32_BTN_START, 300},
        {5010, 'R', 0, 0}, {5020, 'R', 0, 0}, {5040, 'R', 0, 0}, {5050, 'r', PRG32_BTN_START, 0},
        {5060, 'R', 0, 0},
        /* A bit outside the key table stays until released. */
        {6000, 'p', 1u << 11, 0}, {6000, 'R', 0, 0}, {6000, 'R', 0, 0}, {9000, 'R', 0, 0},
        {9000, 'r', UINT32_MAX, 0}, {9000, 'R', 0, 0},
        /* Holds across the 32-bit millisecond wrap. */
        {0xfffffff0u, 'p', PRG32_BTN_D, 0x20}, {0xfffffff0u, 'R', 0, 0},
        {0xffffffffu, 'R', 0, 0}, {0x0000000fu, 'R', 0, 0}, {0x00000010u, 'R', 0, 0},
        {0x00000011u, 'R', 0, 0},
    };
    out("[remote]");
    for (unsigned i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        const remote_step_t *s = &steps[i];
        g_now_ms = s->t;
        if (s->op == 'p') {
            prg32_controller_remote_press(s->mask, s->hold_ms);
            out("t=%u press %03x hold %u", (unsigned)s->t, (unsigned)s->mask, (unsigned)s->hold_ms);
        } else if (s->op == 'r') {
            prg32_controller_remote_release(s->mask);
            out("t=%u release %08x", (unsigned)s->t, (unsigned)s->mask);
        } else {
            read_line("read");
        }
    }
    g_now_ms = 10000;
}

static void section_api(void) {
    static const uint32_t keys[] = {
        0, PRG32_BTN_LEFT, PRG32_BTN_RIGHT, PRG32_BTN_LEFT | PRG32_BTN_RIGHT,
        PRG32_BTN_UP, PRG32_BTN_DOWN, PRG32_BTN_UP | PRG32_BTN_DOWN,
        PRG32_BTN_LEFT | PRG32_BTN_DOWN};
    out("[api] QEMU keys through the axis and player calls");
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        g_qemu_keys = keys[i];
        /* Every call reads the controller, so they run in a fixed order. */
        int ax = (int)prg32_input_axis_x();
        int ay = (int)prg32_input_axis_y();
        unsigned p0 = (unsigned)prg32_input_read_player(0);
        unsigned p1 = (unsigned)prg32_input_read_player(1);
        unsigned p2 = (unsigned)prg32_input_read_player(2);
        unsigned menu = (unsigned)prg32_input_read_menu();
        out("keys %03x axis_x %d axis_y %d player0 %03x player1 %03x player2 %03x menu %03x",
            (unsigned)keys[i], ax, ay, p0, p1, p2, menu);
    }
    g_qemu_keys = 0;
    prg32_controller_remote_press(1u << 11 | PRG32_BTN_R, 0);
    unsigned first = (unsigned)prg32_input_read();
    unsigned player1 = (unsigned)prg32_input_read_player(1);
    unsigned menu = (unsigned)prg32_input_read_menu();
    out("remote R+bit11, three reads: read %03x player1 %03x menu %03x", first, player1, menu);
    prg32_controller_remote_release(UINT32_MAX);
    int rx = -9, ry = -9;
    int rc = prg32_input_axes_raw(&rx, &ry);
    out("axes_raw rc %d x %d y %d has_analog %d", rc, rx, ry, prg32_input_has_analog());
    prg32_joystick_calibration_t cal;
    int saved = prg32_joystick_analog_calibration_get(&cal);
    out("calibration saved %d x %d..%d..%d y %d..%d..%d", saved, cal.min_x, cal.center_x,
        cal.max_x, cal.min_y, cal.center_y, cal.max_y);
}

static void frame_line(const char *label) {
    unsigned read = (unsigned)prg32_input_read();
    int ax = (int)prg32_input_axis_x();
    int ay = (int)prg32_input_axis_y();
    unsigned p0 = (unsigned)prg32_input_read_player(0);
    unsigned menu = (unsigned)prg32_input_read_menu();
    out("%s: read %03x axis_x %d axis_y %d player0 %03x menu %03x", label, read, ax, ay, p0, menu);
}

/* Phase E increment 8: during a frame the main task's input calls return one
 * snapshot, so the register and the axes never come from two moments. */
static void section_frame(void) {
    out("[frame] one input snapshot per frame");
    g_qemu_keys = PRG32_BTN_RIGHT;
    out("begin -> %03x", (unsigned)prg32_input_frame_begin());
    g_qemu_keys = PRG32_BTN_LEFT | PRG32_BTN_UP; /* changes mid-frame */
    frame_line("source changed mid-frame, main task");
    frame_line("same frame, read again");
    g_task = &g_other_task;
    frame_line("another task reads live");
    g_task = &g_main_task;
    out("menu_live -> %03x (refreshes the snapshot)", (unsigned)prg32_input_menu_live());
    frame_line("after menu_live");
    prg32_input_frame_end();
    g_qemu_keys = 0;
    frame_line("after frame_end, live");
    /* A zero-length remote press is read once per frame now: two frames. */
    prg32_controller_remote_press(PRG32_BTN_A, 0);
    for (int frame = 1; frame <= 3; ++frame) {
        unsigned begin = (unsigned)prg32_input_frame_begin();
        unsigned first = (unsigned)prg32_input_read();
        unsigned second = (unsigned)prg32_input_read();
        prg32_input_frame_end();
        out("remote A 0 ms, frame %d: begin %03x reads %03x %03x", frame, begin, first, second);
    }
    prg32_controller_remote_release(UINT32_MAX);
}

#if HARNESS_ANALOG
#define PIN_X PRG32_PIN_JOYSTICK_X
#define PIN_Y PRG32_PIN_JOYSTICK_Y

static void stick_line(const char *label) {
    int x = 0, y = 0;
    int rc = prg32_joystick_analog_get_axes(&x, &y);
    uint32_t bits = prg32_controller_read();
    int ax = (int)prg32_input_axis_x();
    int ay = (int)prg32_input_axis_y();
    out("%s raw %4d %4d -> axes %4d %4d rc %d read %03x axis_x %4d axis_y %4d", label,
        g_raw[PIN_X], g_raw[PIN_Y], x, y, rc, (unsigned)bits, ax, ay);
}

static void section_stick(void) {
    int cx = g_raw[PIN_X], cy = g_raw[PIN_Y];
    out("[stick] X sweep");
    for (int raw = 0; raw <= 4095; raw += 128) {
        g_raw[PIN_X] = raw;
        stick_line("x");
    }
    g_raw[PIN_X] = 4095;
    stick_line("x");
    g_raw[PIN_X] = cx;
    out("[stick] Y sweep");
    for (int raw = 0; raw <= 4095; raw += 128) {
        g_raw[PIN_Y] = raw;
        stick_line("y");
    }
    g_raw[PIN_Y] = cy;
    out("[stick] hysteresis: right tilt up and back, 8 raw steps");
    for (int raw = cx; raw <= cx + 1000; raw += 8) {
        g_raw[PIN_X] = raw;
        stick_line("up");
    }
    for (int raw = cx + 1000; raw >= cx; raw -= 8) {
        g_raw[PIN_X] = raw;
        stick_line("down");
    }
    out("[stick] diagonals");
    static const int corners[4][2] = {{0, 0}, {4095, 0}, {0, 4095}, {4095, 4095}};
    for (int i = 0; i < 4; ++i) {
        g_raw[PIN_X] = corners[i][0];
        g_raw[PIN_Y] = corners[i][1];
        stick_line("corner");
    }
    out("[stick] a failed conversion keeps the last reading");
    g_raw[PIN_X] = 3800;
    g_raw[PIN_Y] = cy;
    stick_line("before");
    g_adc_fail = 1;
    g_raw[PIN_X] = 0;
    stick_line("failing");
    g_adc_fail = 0;
    stick_line("recovered");
    g_raw[PIN_X] = cx;
    out("[stick] centred stick lets QEMU keys steer");
    g_qemu_keys = PRG32_BTN_LEFT | PRG32_BTN_UP;
    stick_line("qemu LEFT+UP");
    g_raw[PIN_X] = 3000;
    stick_line("stick right, qemu LEFT+UP");
    g_qemu_keys = 0;
    g_raw[PIN_X] = cx;
}

static void section_calibration(void) {
    out("[calibration]");
    static const prg32_joystick_calibration_t cases[] = {
        {1650, 1700, 200, 3900, 250, 3950},   /* valid */
        {1650, 1700, 1400, 3900, 250, 3950},  /* X span to the left < 400 */
        {1650, 1700, 200, 3900, 250, 4096},   /* Y max past the ADC range */
        {1650, 1700, -1, 3900, 250, 3950},    /* negative min */
        {2048, 2048, 1648, 2448, 1648, 2448}, /* exactly 400 each side */
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const prg32_joystick_calibration_t *c = &cases[i];
        int rc = prg32_joystick_analog_calibration_save(c);
        prg32_joystick_calibration_t got;
        int saved = prg32_joystick_analog_calibration_get(&got);
        out("save x %d..%d..%d y %d..%d..%d -> rc %d saved %d now x %d..%d..%d y %d..%d..%d",
            c->min_x, c->center_x, c->max_x, c->min_y, c->center_y, c->max_y, rc, saved,
            got.min_x, got.center_x, got.max_x, got.min_y, got.center_y, got.max_y);
    }
    dump_nvs();
    static const int probes[] = {1648, 1600, 1500, 1000, 500, 0, 2100, 2448, 3000, 4095};
    for (unsigned i = 0; i < sizeof(probes) / sizeof(probes[0]); ++i) {
        g_raw[PIN_X] = probes[i];
        g_raw[PIN_Y] = probes[i];
        stick_line("calibrated");
    }
}
#endif

/* ---- Scenarios ----------------------------------------------------------- */

static void boot(int rest_x, int rest_y) {
    release_all_gpio();
    g_now_ms = 500;
#if HARNESS_ANALOG
    g_raw[PRG32_PIN_JOYSTICK_X] = rest_x;
    g_raw[PRG32_PIN_JOYSTICK_Y] = rest_y;
#else
    (void)rest_x;
    (void)rest_y;
#endif
    prg32_input_init();
}

static void scenario_main(void) {
    boot(1650, 1700);
    section_names();
    section_gpio();
    section_sources();
    section_remote();
    section_api();
    section_frame();
#if HARNESS_ANALOG
    section_stick();
    section_calibration();
#endif
}

#if HARNESS_ANALOG
static const char *const k_cal_keys[6] = {"joy_cx", "joy_cy", "joy_xmin",
                                          "joy_xmax", "joy_ymin", "joy_ymax"};

static void scenario_held_at_boot(void) {
    boot(300, 1700);
    section_api();
    stick_line("rest");
}

static void scenario_saved(void) {
    static const uint16_t values[6] = {1600, 1750, 100, 4000, 300, 3800};
    nvs_preload(k_cal_keys, values);
    boot(2048, 2048);
    section_api();
    g_raw[PRG32_PIN_JOYSTICK_X] = 1600;
    g_raw[PRG32_PIN_JOYSTICK_Y] = 1750;
    stick_line("rest");
    g_raw[PRG32_PIN_JOYSTICK_X] = 100;
    stick_line("left edge");
}

static void scenario_saved_invalid(void) {
    static const uint16_t values[6] = {1600, 1750, 1500, 4000, 300, 3800};
    nvs_preload(k_cal_keys, values);
    boot(1650, 1700);
    section_api();
}

static void scenario_saved_partial(void) {
    static const uint16_t values[6] = {1600, 1750, 100, 4000, 300, 3800};
    nvs_preload(k_cal_keys, values);
    g_nvs[5].used = 0;   /* joy_ymax missing */
    boot(1650, 1700);
    section_api();
}
#endif

typedef struct {
    const char *name;
    void (*run)(void);
} scenario_t;

static const scenario_t k_scenarios[] = {
    {"main", scenario_main},
#if HARNESS_ANALOG
    {"held_at_boot", scenario_held_at_boot},
    {"saved_calibration", scenario_saved},
    {"saved_invalid", scenario_saved_invalid},
    {"saved_partial", scenario_saved_partial},
#endif
};

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s <out_dir> <profile>\n", argv[0]);
        return 1;
    }
    char path[1024];
    snprintf(path, sizeof(path), "%s/input_%s_controller.txt", argv[1], argv[2]);
    FILE *file = fopen(path, "w");
    if (!file) {
        perror(path);
        return 2;
    }
    fprintf(file, "# profile %s, joystick %s\n", argv[2],
            HARNESS_ANALOG ? "analog" : "digital or none");
    fclose(file);
    for (unsigned i = 0; i < sizeof(k_scenarios) / sizeof(k_scenarios[0]); ++i) {
        fflush(NULL);
        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            return 3;
        }
        if (pid == 0) {
            g_out = fopen(path, "a");
            if (!g_out) _exit(4);
            out("== scenario %s", k_scenarios[i].name);
            k_scenarios[i].run();
            fclose(g_out);
            _exit(0);
        }
        int status = 0;
        if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            fprintf(stderr, "scenario %s failed (status %d)\n", k_scenarios[i].name, status);
            return 5;
        }
    }
    return 0;
}
