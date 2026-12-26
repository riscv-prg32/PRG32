#ifndef PRG32_H
#define PRG32_H

/**
 * @file prg32.h
 * @brief Stable public C interface shared by resident firmware and cartridges.
 *
 * Cartridge authors should include this header instead of ESP-IDF headers. A
 * portable cartridge calls these functions through the generated ABI table;
 * it does not link to their firmware addresses. Consequently, declaration
 * order in this file is not an ABI index: `prg32_abi.json` and the generated
 * ABI files are authoritative for exported function indices.
 *
 * Compatibility rules for this header:
 * - existing constants, structure layouts, and function signatures are kept
 *   stable for already-built cartridges;
 * - new optional services are appended to the ABI and feature-gated;
 * - pointers supplied by a cartridge must remain valid for the documented
 *   call duration (or for the asset lifetime where explicitly stated);
 * - coordinates are signed so drawing can be clipped at viewport edges;
 * - colors are native RGB565 values unless a function says otherwise.
 */

#include <stddef.h>
#include <stdint.h>
#if __has_include("sdkconfig.h")
#include "sdkconfig.h"
#endif
#include "prg32_abi.h"
#include "prg32_audio.h"
#include "prg32_metrics.h"
#include "prg32_multiplayer.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Physical framebuffer and cartridge-visible game viewport dimensions. The
 * 320x200 game viewport is centered vertically in the 320x240 framebuffer;
 * the remaining 20-pixel bands are owned by the resident firmware. */
#define PRG32_LCD_W 320
#define PRG32_LCD_H 240
#define PRG32_GAME_W 320
#define PRG32_GAME_H 200
#define PRG32_SCOREBOARD_TOP_MAX 5
#define PRG32_TEXT_COLS 40
#define PRG32_TEXT_ROWS 25
#define PRG32_TILE_W 8
#define PRG32_TILE_H 8
#define PRG32_TILE_COLS 40
#define PRG32_TILE_ROWS 25
#define PRG32_PLAYFIELD_LAYERS 2
#define PRG32_PLAYFIELD_COLS 64
#define PRG32_PLAYFIELD_ROWS 32
#define PRG32_PARALLAX_1X 256

/* Supported packed palette-index widths. Rows are densely packed, most
 * significant index first; palettes contain RGB565 entries. */
#define PRG32_SPRITE_BPP_1 1
#define PRG32_SPRITE_BPP_2 2
#define PRG32_SPRITE_BPP_4 4
#define PRG32_SPRITE_BPP_8 8

/* Per-tile collision properties used by the platform helpers. Applications
 * may combine flags; unknown bits must remain clear for forward compatibility.
 */
#define PRG32_TILE_FLAG_SOLID (1u << 0)
#define PRG32_TILE_FLAG_PLATFORM (1u << 1)
#define PRG32_TILE_FLAG_HAZARD (1u << 2)
#define PRG32_TILE_FLAG_COLLECT (1u << 3)

/* Result bits returned by actor movement/step calls. More than one contact can
 * be reported by one move (for example, ground plus a collectible). */
#define PRG32_PLATFORM_ON_GROUND (1u << 0)
#define PRG32_PLATFORM_HIT_LEFT (1u << 1)
#define PRG32_PLATFORM_HIT_RIGHT (1u << 2)
#define PRG32_PLATFORM_HIT_HEAD (1u << 3)
#define PRG32_PLATFORM_HAZARD (1u << 4)
#define PRG32_PLATFORM_COLLECT (1u << 5)

/* Stable byte offsets for assembly cartridges. They mirror
 * prg32_platform_actor_t exactly and must not be changed independently. */
#define PRG32_PLATFORM_ACTOR_X_OFFSET 0
#define PRG32_PLATFORM_ACTOR_Y_OFFSET 4
#define PRG32_PLATFORM_ACTOR_VX_OFFSET 8
#define PRG32_PLATFORM_ACTOR_VY_OFFSET 12
#define PRG32_PLATFORM_ACTOR_W_OFFSET 16
#define PRG32_PLATFORM_ACTOR_H_OFFSET 18
#define PRG32_PLATFORM_ACTOR_STATE_OFFSET 20
#define PRG32_PLATFORM_ACTOR_LAYER_OFFSET 22
#define PRG32_PLATFORM_ACTOR_SIZE 24

/* Controller bitmask, bits 0..10. SELECT and START are names for the same
 * physical input. L and R are the left and right bumpers. */
#define PRG32_BTN_LEFT (1u << 0)
#define PRG32_BTN_RIGHT (1u << 1)
#define PRG32_BTN_UP (1u << 2)
#define PRG32_BTN_DOWN (1u << 3)
#define PRG32_BTN_A (1u << 4)
#define PRG32_BTN_B (1u << 5)
#define PRG32_BTN_START (1u << 6)
#define PRG32_BTN_SELECT PRG32_BTN_START
#define PRG32_BTN_C (1u << 7)
#define PRG32_BTN_D (1u << 8)
#define PRG32_BTN_L (1u << 9)
#define PRG32_BTN_R (1u << 10)
#define PRG32_INPUT_BUTTONS_MASK 0x7ffu

/* Common RGB565 colors. Custom colors use RRRRRGGGGGGBBBBB packing. */
#define PRG32_COLOR_BLACK 0x0000
#define PRG32_COLOR_WHITE 0xffff
#define PRG32_COLOR_RED 0xf800
#define PRG32_COLOR_GREEN 0x07e0
#define PRG32_COLOR_BLUE 0x001f
#define PRG32_COLOR_YELLOW 0xffe0
#define PRG32_COLOR_CYAN 0x07ff
#define PRG32_COLOR_MAGENTA 0xf81f

/* Firmware-owned status-band identifiers. */
#define PRG32_BAND_TOP 0
#define PRG32_BAND_BOTTOM 1

/* Cartridge binary-format constants. These values are consumed by packaging
 * tools and the runtime loader; changing one invalidates stored binaries. */
#define PRG32_CART_MAGIC "PRG2"
#define PRG32_CART_ABI_MAJOR 1
#define PRG32_CART_ABI_MINOR 1
#define PRG32_CART_FLAG_AUDIO_BLOCK (1u << 0)
#define PRG32_CART_FLAG_MULTIPLAYER (1u << 1)
#define PRG32_CART_FLAG_ABI_TABLE (1u << 2)
#define PRG32_CART_FLAG_RELOCATABLE (1u << 3)
#define PRG32_IMPORT_MODEL_LEGACY_ABSOLUTE 0u
#define PRG32_IMPORT_MODEL_ABI_TABLE 1u
#define PRG32_CART_META_MAGIC "PRG32META"
#define PRG32_CART_META_VERSION 1
#define PRG32_CART_META_ABI "prg32-metadata-1.0"
#define PRG32_CART_COLOPHON_ABI "prg32-colophon-1.0"
#define PRG32_CART_META_BLOCK_META "META"
#define PRG32_CART_META_BLOCK_ICON "ICON"
#define PRG32_CART_META_BLOCK_ICON "ICON"
#define PRG32_CART_META_BLOCK_SCREENSHOT "SCRN"
#define PRG32_CART_META_BLOCK_SIGNATURE "SIGN"
#define PRG32_CART_META_BLOCK_COLOPHON "COLO"
#define PRG32_CART_ARCH_ESP32C6 "esp32c6"
#define PRG32_CART_ARCH_QEMU "qemu"
#define PRG32_CART_LOAD_ADDR 0x40800000u
#ifndef CONFIG_PRG32_CART_MAX_KIB
#define CONFIG_PRG32_CART_MAX_KIB 128
#endif
#define PRG32_CART_MAX_SIZE ((uint32_t)CONFIG_PRG32_CART_MAX_KIB * 1024u)
#ifndef CONFIG_PRG32_CART_RAM_KIB
#define CONFIG_PRG32_CART_RAM_KIB 128
#endif
#define PRG32_CART_RAM_SIZE ((uint32_t)CONFIG_PRG32_CART_RAM_KIB * 1024u)
#define PRG32_CART_NAME_LEN 32
/* Cartridge slots cart0..cartN-1: 8 on ESP32-C6 and QEMU, 32 on the ESP32-P4
 * (CONFIG_PRG32_CART_SLOT_COUNT, profiles/partitions_prg32_p4.csv). Not part
 * of the cartridge ABI; hosts read the count from HELLO's "slots" field
 * (docs/software/usb_protocol.md). */
#ifndef CONFIG_PRG32_CART_SLOT_COUNT
#define CONFIG_PRG32_CART_SLOT_COUNT 8
#endif
#define PRG32_CART_SLOT_COUNT CONFIG_PRG32_CART_SLOT_COUNT
/* The most slots any build has: the slot-name tables are this long. */
#define PRG32_CART_SLOT_COUNT_MAX 32
#ifndef PRG32_FIRMWARE_VERSION
#define PRG32_FIRMWARE_VERSION "dev"
#endif

typedef struct __attribute__((packed)) {
  /* Legacy fixed header. Multi-byte fields are little-endian on PRG32. */
  char magic[4];
  uint16_t abi_major;
  uint16_t abi_minor;
  uint16_t header_size;
  uint16_t flags;
  uint32_t load_addr;
  uint32_t code_size;
  uint32_t mem_size;
  uint32_t init_offset;
  uint32_t update_offset;
  uint32_t draw_offset;
  uint32_t payload_crc32;
  char name[PRG32_CART_NAME_LEN];
} prg32_cart_header_t;

typedef struct __attribute__((packed)) {
  /* Extended portable header. The initial fields intentionally match
   * prg32_cart_header_t so old inspection tools can read the common prefix. */
  char magic[4];
  uint16_t abi_major;
  uint16_t abi_minor;
  uint16_t header_size;
  uint16_t flags;
  uint32_t load_addr;
  uint32_t code_size;
  uint32_t mem_size;
  uint32_t init_offset;
  uint32_t update_offset;
  uint32_t draw_offset;
  uint32_t payload_crc32;
  char name[PRG32_CART_NAME_LEN];
  uint32_t abi_hash;
  uint32_t required_features;
  uint32_t optional_features;
  uint32_t isa_flags;
  uint32_t relocation_offset;
  uint32_t relocation_count;
  uint32_t import_model;
} prg32_cart_header_v2_t;

typedef struct {
  /* Snapshot of one cartridge slot. Strings are always NUL-terminated by the
   * runtime. `loaded` and `stored` are boolean bytes. */
  char slot_name[8];
  char name[PRG32_CART_NAME_LEN];
  uint32_t load_addr;
  uint32_t code_size;
  uint32_t mem_size;
  uint32_t audio_size;
  uint32_t generation;
  uint16_t flags;
  uint8_t slot;
  uint8_t loaded;
  uint8_t stored;
  uint8_t audio;
} prg32_cart_info_t;

typedef struct {
  /* Animation descriptor for contiguous RGB565 frames. `frames` must remain
   * valid while the descriptor is used; frame_ms==0 selects frame zero. */
  const uint16_t *frames;
  uint16_t width;
  uint16_t height;
  uint16_t frame_count;
  uint16_t frame_ms;
  uint32_t frame;
  uint32_t last_ms;
  uint16_t transparent;
} prg32_anim_sprite_t;

/* Compact sprite assets keep palette indices in cartridge memory and are
 * expanded directly into the native RGB565 framebuffer while drawing. */
typedef struct {
  /* Platform actor uses integer game-pixel coordinates and velocities. State
   * contains PRG32_PLATFORM_* result bits from the most recent move. */
  const uint8_t *pixels;
  const uint16_t *palette;
  uint16_t width;
  uint16_t height;
  uint16_t frame_count;
  uint16_t palette_count;
  uint8_t bits_per_pixel;
  int16_t transparent_index;
} prg32_indexed_sprite_t;

/* Compact descriptors can also travel through the existing RGB565 sprite ABI.
 * uint16_t assets are naturally aligned, so bit zero remains available as a
 * format tag without changing any function prototype or animation structure. */
#define PRG32_SPRITE_INDEXED(asset)                                            \
  ((const uint16_t *)((uintptr_t)(asset) | (uintptr_t)1u))
#define PRG32_SPRITE_BITPLANES(asset)                                          \
  ((const uint16_t *)((uintptr_t)(asset) | (uintptr_t)3u))

typedef struct {
  /* Wi-Fi credentials copied by prg32_wifi_start_mode(); callers may release
   * this structure after that call returns. */
  int x;
  int y;
  int vx;
  int vy;
  uint16_t w;
  uint16_t h;
  uint16_t state;
  uint8_t layer;
  uint8_t reserved;
} prg32_platform_actor_t;

typedef enum {
  PRG32_WIFI_MODE_OFF = 0,
  PRG32_WIFI_MODE_STA = 1,
  PRG32_WIFI_MODE_AP = 2,
  PRG32_WIFI_MODE_APSTA = 3,
} prg32_wifi_mode_t;

typedef enum {
  PRG32_BAND_MODE_NONE = 0,
  PRG32_BAND_MODE_FPS = 1,
  PRG32_BAND_MODE_WIFI = 2,
  PRG32_BAND_MODE_GAME = 3,
  PRG32_BAND_MODE_DEBUG = 4,
  PRG32_BAND_MODE_CUSTOM = 5,
} prg32_band_mode_t;

typedef struct {
  /* Stateful on-screen keyboard. The caller owns `buffer`; capacity includes
   * the terminating NUL byte and must remain valid until editing finishes. */
  prg32_wifi_mode_t mode;
  char ssid[32];
  char password[64];
  char ap_ssid[32];
  char ap_password[64];
} prg32_wifi_config_t;

typedef struct {
  char *buffer;
  size_t capacity;
  size_t length;
  uint8_t cursor;
  uint8_t page;
  uint8_t shift;
  uint8_t done;
  uint8_t cancelled;
  uint32_t last_input;
} prg32_keyboard_t;

/** @name Runtime and input
 * `prg32_init()` is firmware-owned; cartridges normally implement their own
 * init/update/draw callbacks and must not call it. Time values use the
 * wrapping 32-bit millisecond clock, so compare elapsed differences rather
 * than absolute deadlines. Input readers return PRG32_BTN_* masks; edge
 * detection remains the caller's responsibility.
 * @{ */
void prg32_init(void);
void prg32_set_mode(uint32_t mode);
uint32_t prg32_ticks_ms(void);
uint32_t prg32_input_read(void);
uint32_t prg32_input_read_player(uint8_t player);
uint32_t prg32_input_read_menu(void);
void prg32_input_wait_released(uint32_t mask);
uint32_t prg32_controller_read(void);
/* Analog stick axes for axis-based games, -127 (left/up) to 127 (right/down)
 * and 0 at rest. Without an analog stick, or while it rests, the directions of
 * prg32_input_read() give -127/0/127, so the same code runs on digital
 * joysticks, QEMU, and remote keys. axes_raw copies fresh 12-bit readings
 * (0..4095) and returns -1 with 2048 when there is no analog stick. */
int32_t prg32_input_axis_x(void);
int32_t prg32_input_axis_y(void);
int prg32_input_axes_raw(int *out_x, int *out_y);
int prg32_input_has_analog(void);
/* The next character typed on a keyboard, oldest first, or 0 when none is
 * waiting (ABI 1.16, feature PRG32_FEATURE_READ_KEY). Values are ASCII:
 * printable characters 32..126 with Shift and Caps Lock applied (US layout),
 * PRG32_KEY_ENTER, PRG32_KEY_BACKSPACE, PRG32_KEY_TAB, PRG32_KEY_ESCAPE, and
 * PRG32_KEY_DELETE. Values above 127 are reserved. Keys still press their
 * buttons in prg32_input_read(). Sources: a USB keyboard on the ESP32-P4,
 * the QEMU keyboard, and on every target text sent with the device
 * protocol's TYPE message (which presses no buttons); with none of them it
 * returns 0. Keys typed before a cartridge starts are dropped. See
 * docs/software/abi.md#typed-keys.
 * Since ABI 1.20 (feature PRG32_FEATURE_KEY_MODIFIERS) the high byte holds
 * the modifiers held when a USB keyboard typed the key: PRG32_KEY_MOD_CTRL,
 * PRG32_KEY_MOD_ALT, or both; the low byte (PRG32_KEY_CHAR_MASK) is the
 * character above. The QEMU keyboard and the TYPE message add none. */
uint16_t prg32_read_key(void);
#define PRG32_KEY_NONE 0u
#define PRG32_KEY_BACKSPACE 8u
#define PRG32_KEY_TAB 9u
#define PRG32_KEY_ENTER 10u
#define PRG32_KEY_ESCAPE 27u
#define PRG32_KEY_DELETE 127u
#define PRG32_KEY_CHAR_MASK 0x00FFu /* the character of a typed key */
#define PRG32_KEY_MOD_CTRL 0x0100u  /* Left or Right Ctrl was held */
#define PRG32_KEY_MOD_ALT 0x0200u   /* Left or Right Alt was held */
/* Firmware only, not cartridge ABI: keyboard drivers add typed keys, and a
 * cartridge load clears them. prg32_key_push_all adds several keys or none
 * (the device protocol's TYPE message) and returns 1 when it added them;
 * *pending, when not NULL, is then the number of keys waiting to be read. */
void prg32_key_push(uint16_t key);
int prg32_key_push_all(const uint16_t *keys, size_t count, unsigned *pending);
void prg32_key_clear(void);
/* Mouse movement and buttons (ABI 1.16, feature PRG32_FEATURE_READ_MOUSE).
 * dx and dy are the counts the mouse moved since the last call (+x right, +y
 * toward you, i.e. down the screen), wheel the wheel counts (+ away from
 * you, scrolling up; one per notch on most mice, several on some); movement beyond the int16_t or int8_t range
 * is kept for the next call, so none is lost between frames. buttons is the
 * PRG32_MOUSE_* mask of the buttons down now. Returns 1 while a mouse is
 * connected and 0 otherwise, with *mouse zeroed. A NULL mouse only tests
 * for a mouse and takes no movement. The mouse still moves the axes and
 * presses its buttons in prg32_input_read(). Source: a USB mouse on the
 * ESP32-P4; the ESP32-C6 and QEMU have none and return 0. Movement before a
 * cartridge starts is dropped. See docs/software/abi.md#mouse. */
typedef struct {
    int16_t dx;
    int16_t dy;
    int8_t wheel;
    uint8_t buttons;
} prg32_mouse_t;
int prg32_read_mouse(prg32_mouse_t *mouse);
#define PRG32_MOUSE_LEFT 0x01u
#define PRG32_MOUSE_RIGHT 0x02u
#define PRG32_MOUSE_MIDDLE 0x04u
#define PRG32_MOUSE_BACK 0x08u
#define PRG32_MOUSE_FORWARD 0x10u
/* Firmware only, not cartridge ABI: mouse drivers add the movement of each
 * report, and a cartridge load clears it. */
void prg32_mouse_move(int32_t dx, int32_t dy, int32_t wheel);
void prg32_mouse_clear(void);
const char *prg32_controller_name(uint32_t bit);
/* Remote keys sent through the device protocol KEY message. They join the
 * physical buttons in prg32_controller_read(). Firmware only, not cartridge
 * ABI. Adding a button: see docs/agents/device_protocol_consistency.md. */
#define PRG32_REMOTE_KEY_COUNT 11
const char *prg32_controller_remote_name(int index);
uint32_t prg32_controller_remote_bit(const char *name);
void prg32_controller_remote_press(uint32_t mask, uint32_t hold_ms);
void prg32_controller_remote_release(uint32_t mask);
uint32_t prg32_controller_remote_active(void);
/* USB HID game controllers on the ESP32-P4's USB host port
 * (docs/hardware/usb_gamepad.md). Firmware only, not cartridge ABI: the
 * controller joins prg32_input_read() and the axes of prg32_input_axis_x()/_y().
 * Without CONFIG_PRG32_USB_HID (every target but the ESP32-P4) they read 0.
 * get_axes returns 1 while a controller with an X and a Y axis is connected. */
void prg32_usb_hid_init(void);
uint32_t prg32_usb_hid_read(void);
int prg32_usb_hid_get_axes(int *out_x, int *out_y);
/* USB mice connected (0 without CONFIG_PRG32_USB_HID), and the PRG32_MOUSE_*
 * buttons down on any of them into *buttons. For prg32_read_mouse(). */
int prg32_usb_hid_mouse(uint8_t *buttons);
/* USB input timing as JSON for GET /api/input/latency
 * (docs/hardware/usb_keyboard_mouse.md#input-latency): {"usb_hid":false}
 * without USB HID. The caller frees it; NULL when out of memory. */
char *prg32_usb_hid_latency_json(void);
void prg32_joystick_digital_init(void);
uint32_t prg32_joystick_digital_read(void);
void prg32_joystick_analog_init(void);
uint32_t prg32_joystick_analog_read(void);
int prg32_joystick_analog_get_raw(int *out_x, int *out_y);
int prg32_joystick_analog_get_axes(int *out_x, int *out_y);
int prg32_joystick_analog_available(void);
/* Raw ADC rest position and travel of the analog stick. Firmware only, not
 * cartridge ABI: the setup menu records it in flash (NVS namespace "prg32").
 * calibration_get returns 1 for a saved calibration, 0 for the boot estimate.
 * calibration_save applies and stores a calibration; it returns -1 when a side
 * spans fewer than 400 codes or the flash write fails. */
typedef struct {
  int center_x;
  int center_y;
  int min_x;
  int max_x;
  int min_y;
  int max_y;
} prg32_joystick_calibration_t;
int prg32_joystick_analog_calibration_get(prg32_joystick_calibration_t *out);
int prg32_joystick_analog_calibration_save(const prg32_joystick_calibration_t *cal);
void prg32_diag_set_input_state(uint32_t input_state);
void prg32_diag_increment_frame(void);
uint32_t prg32_diag_input_state(void);
uint32_t prg32_diag_frame_count(void);
/** @} */

/** @name Basic audio and RGB indicator
 * Basic audio calls are safe when an output is unavailable: they become
 * no-ops. Frequencies are Hz, durations are ms, MIDI notes use 0..127, and
 * sample_u8 consumes unsigned 8-bit PCM centered on 128 for the duration of
 * the call. The resident runtime owns audio initialization and master volume;
 * portable cartridges do not initialize hardware directly.
 * @{ */
/* The buzzer calls (prg32_buzzer_tone, _play_notes, _sample_u8) were retired in
 * ABI 1.18: use prg32_audio_note, prg32_audio_notes or prg32_audio_play_sample.
 * Older cartridges that call them still load and run silently. */
void prg32_audio_note_off(uint8_t channel);
void prg32_audio_note(uint8_t channel, uint8_t instrument, uint8_t note,
                      uint8_t volume, uint32_t duration_ms);
void prg32_audio_notes(uint8_t channel, uint8_t instrument, uint8_t volume,
                       const prg32_midi_note_t *notes, size_t count);
int prg32_rgb_led_init(int gpio);
int prg32_rgb_led_available(void);
void prg32_rgb_led_set(uint8_t red, uint8_t green, uint8_t blue);
void prg32_rgb_led_off(void);
void prg32_rgb_led_vu(uint8_t level);
void prg32_audio_led_vu_enable(int enabled);
int prg32_audio_led_vu_enabled(void);
void prg32_audio_led_vu_level(uint8_t level);
/** @} */

typedef struct {
  /* Score record copied out of resident storage. */
  char game[24];
  char player[24];
  uint32_t score;
} prg32_score_t;

/** @name Network setup and score service
 * Functions returning int use 0 for success unless their name returns a count
 * or boolean. Output buffers always include their capacity; pass a nonzero
 * size. Network operations can fail or be compiled as harmless stubs, so a
 * cartridge must retain a complete offline path.
 * @{ */
void prg32_wifi_scores_init(void);
int prg32_wifi_start_mode(const prg32_wifi_config_t *config);
prg32_wifi_mode_t prg32_wifi_current_mode(void);
const char *prg32_wifi_current_ip(void);
const char *prg32_wifi_current_ssid(void);
int prg32_wifi_setup_requested(void);
int prg32_wifi_setup_run(void);

/* Resident-firmware network management used by the setup menu and the device
 * protocol. These functions are not in the cartridge ABI: cartridges cannot
 * list, change, or forget stored networks. */
#define PRG32_WIFI_KNOWN_MAX 4 /* most recently connected networks kept */
#define PRG32_WIFI_SCAN_MAX 16 /* networks reported by one scan */

typedef struct {
  char ssid[32];
  int8_t rssi;
  uint8_t channel;
  const char *auth; /* short security name, for example "WPA2" */
} prg32_wifi_network_t;

/* Scan nearby networks, strongest first, one entry per SSID, hidden networks
 * left out. Returns the count or -1 with a reason in `status`. */
int prg32_wifi_scan_networks(prg32_wifi_network_t *out, int max, char *status,
                             size_t status_size);
/* Copy the SSIDs of the stored networks, most recent first; never passwords. */
int prg32_wifi_known_networks(char (*ssids)[32], int max);
/* Store and join a network. On success it becomes the first stored network;
 * on failure the previous configuration is restarted and `status` explains. */
int prg32_wifi_connect_network(const char *ssid, const char *password,
                               uint32_t timeout_ms, char *status,
                               size_t status_size);
/* Erase a stored network and its password. A connection to it is replaced by
 * the next stored network, or by access-point mode when none is left.
 * Returns -1 when the SSID is not stored. */
int prg32_wifi_forget_network(const char *ssid);
const char *prg32_wifi_current_status(void);

void prg32_scores_api_start(void);
int prg32_score_player_get(char *out_player, size_t max_len);
int prg32_score_player_set(const char *player);
int prg32_score_player_prompt(void);
int prg32_score_submit(const char *game, const char *player, uint32_t score);
int prg32_score_submit_current_player(const char *game, uint32_t score);
int prg32_score_sync_remote(void);
int prg32_score_reset_local(const char *game);
int prg32_score_count(const char *game);
int prg32_score_get(const char *game, int index, prg32_score_t *out_score);
int prg32_scoreboard_show(const char *game, const char *title);
int prg32_score_submit_remote(const char *base_url, const char *game,
                              const char *player, uint32_t score);
/** @} */

/** @name Cartridge Store integration
 * URL getters copy normalized NUL-terminated URLs into caller storage.
 * Discover and ping may block on network timeouts; invoke them from menus, not
 * a per-frame draw callback. Setup functions run resident modal UI.
 * @{ */
int prg32_store_url_get(char *out_url, size_t max_len);
int prg32_store_url_set(const char *url);
void prg32_store_url_clear(void);
int prg32_store_url_resolve(char *out_url, size_t max_len);
int prg32_store_discover(char *out_url, size_t max_len);
int prg32_store_ping(const char *base_url, char *out_name, size_t name_len);
/* Download a game into a slot, or onto the microSD card (slot -1). Blocks.
 * Returns 0, or -1 with the reason in status. Not in the cartridge ABI:
 * cartridges use prg32_store_install(). */
int prg32_store_download(const char *base_url, const char *id, const char *version,
                         int slot, char *status, size_t status_len);
void prg32_setup_store_run(void);
void prg32_setup_store_browse_run(void);
/** @} */

/** @name Cartridge loader and slots
 * Slot numbers are 0..PRG32_CART_SLOT_COUNT-1. Install/load functions validate
 * magic, ABI, feature bits, sizes, CRC, and portable imports before publishing
 * a new generation. Stream writes must be ordered, non-overlapping chunks and
 * concluded with the exact total size. Error-returning calls leave diagnostic
 * text available through prg32_cart_last_error().
 * @{ */
void prg32_cart_init(void);
uintptr_t prg32_cart_load_addr(void);
size_t prg32_cart_ram_size(void);
uint32_t prg32_cart_generation(void);
int prg32_cart_is_loaded(void);
void prg32_cart_unload(void);
int prg32_cart_load_stored(void);
int prg32_cart_install(const void *image, size_t image_size, int persist);
int prg32_cart_install_slot(uint8_t slot, const void *image, size_t image_size,
                            int persist);
int prg32_cart_store_slot(uint8_t slot, const void *image, size_t image_size);
/* Check a whole image as a load would (magic, ABI, features, sizes, CRC)
 * without loading it. */
int prg32_cart_check_image(const void *image, size_t image_size);
/* Run an image the caller allocated with malloc() or
 * prg32_port_malloc_large(), for a cartridge that is not in a slot (one on
 * the microSD card). The runtime takes the image in every case: its sound
 * plays from it, and it is freed once another cartridge has loaded or this
 * one unloads, or at once when the load fails. prg32_cart_get_info() names
 * its slot "sd". */
int prg32_cart_run_owned_image(void *image, size_t image_size);
int prg32_cart_erase_slot(uint8_t slot);
size_t prg32_cart_slot_size(uint8_t slot);
int prg32_cart_stream_begin(uint8_t slot, size_t image_size);
int prg32_cart_stream_write(uint8_t slot, size_t offset, const void *data,
                            size_t len);
int prg32_cart_stream_end(uint8_t slot, size_t image_size);
int prg32_cart_select_stored(void);
int prg32_cart_select_slot(uint8_t slot);
int prg32_cart_default_slot(void);
int prg32_cart_set_default_slot(int slot);
int prg32_cart_select_default(void);
int prg32_cart_stored_count(void);
int prg32_cart_get_slot_info(uint8_t slot, prg32_cart_info_t *info);
int prg32_cart_get_info(prg32_cart_info_t *info);
int prg32_cart_call_init(void);
int prg32_cart_call_update(void);
int prg32_cart_call_draw(void);
const char *prg32_cart_last_error(void);
/* Copy the loaded cartridge's application identity (PRG32_SAVE_APP_ID_SIZE
 * bytes, NUL-terminated) into out; -1 when no cartridge is loaded.
 * See docs/software/save_abi.md. Firmware service, not in the ABI table. */
int prg32_cart_app_id(char *out, size_t out_size);
/** @} */

/** @name Saves (ABI 1.9, feature PRG32_FEATURE_SAVES)
 * Data a cartridge keeps across power cycles, per application and slot.
 * Slot 0 is the autosave, 1..8 are manual saves. Every call returns a
 * negative PRG32_SAVE_ERR_* value on failure; a failed write keeps the
 * previous save. Writes return only once the save is committed to storage.
 * Format, limits, and guarantees: docs/software/save_abi.md.
 * @{ */
#define PRG32_SAVE_SLOT_COUNT 9u
#define PRG32_SAVE_MAX_SIZE 16384u
#define PRG32_SAVE_APP_QUOTA 65536u
#define PRG32_SAVE_APP_ID_SIZE 64u
#define PRG32_SAVE_ERR_INVALID (-1)
#define PRG32_SAVE_ERR_NOT_FOUND (-2)
#define PRG32_SAVE_ERR_TOO_SMALL (-3)
#define PRG32_SAVE_ERR_QUOTA (-4)
#define PRG32_SAVE_ERR_FULL (-5)
#define PRG32_SAVE_ERR_IO (-6)
#define PRG32_SAVE_ERR_UNAVAILABLE (-7)
/* Since Phase F increment 12 (feature PRG32_FEATURE_SAVE_MIN_INTERVAL): a
 * write that changes a slot less than PRG32_SAVE_MIN_INTERVAL_MS after this
 * cartridge last changed it is refused, so that the flash is not worn out;
 * nothing is written, the previous save is kept, and a later call succeeds.
 * A write equal to the stored save is never refused (it writes nothing). */
#define PRG32_SAVE_ERR_BUSY (-8)
#define PRG32_SAVE_MIN_INTERVAL_MS 1000u

typedef struct {
  uint32_t size;       /* payload bytes */
  uint32_t schema;     /* the cartridge's own data version, as written */
  uint32_t sequence;   /* increases with every write on this console */
  uint32_t timestamp;  /* Unix seconds, 0 when the target has no clock */
} prg32_save_info_t;

typedef struct {
  uint32_t slot_count;  /* PRG32_SAVE_SLOT_COUNT */
  uint32_t max_size;    /* largest payload of one save */
  uint32_t app_quota;   /* stored bytes allowed for this application */
  uint32_t app_used;    /* stored bytes this application uses now */
  uint32_t free_bytes;  /* stored bytes still free for all applications */
} prg32_save_caps_t;

/* Firmware service, not in the ABI table: call once at boot. */
void prg32_save_init(void);
int prg32_save_write(uint32_t slot, uint32_t schema, const void *data, uint32_t size);
int prg32_save_read(uint32_t slot, void *buffer, uint32_t capacity);
int prg32_save_exists(uint32_t slot);
int prg32_save_size(uint32_t slot);
int prg32_save_delete(uint32_t slot);
int prg32_save_info(uint32_t slot, prg32_save_info_t *info);
int prg32_save_caps(prg32_save_caps_t *caps);
/** @} */

/** @name Files on the microSD card (ABI 1.19, feature PRG32_FEATURE_SD_FILES)
 * A cartridge's own files on the card: a FAT file system that any computer
 * reads and writes, folder PRG32/DATA/<application>/ of the card, one folder
 * per application identity (docs/software/save_abi.md#application-identity),
 * so a cartridge sees only its own files. A name is 1 to 31 bytes of A-Z,
 * a-z, 0-9, '.', '_' and '-', not starting with '.' and not a Windows device
 * name (CON, NUL, COM1, ...); FAT ignores case, so "Map.dat" and "map.dat"
 * are one file. Every call returns a negative PRG32_SD_ERR_* value on
 * failure. Targets without a card slot (the ESP32-C6 boards, QEMU) and a
 * board with no card return PRG32_SD_ERR_UNAVAILABLE. Data written reaches
 * the card at prg32_sd_close(); the firmware also closes a cartridge's files
 * when another cartridge loads. A call may take tens of milliseconds: read
 * and write in init or between levels, not every frame.
 * docs/software/abi.md#files-on-the-microsd-card.
 * @{ */
#define PRG32_SD_NAME_MAX 32u        /* bytes of a name buffer, with the NUL */
#define PRG32_SD_MAX_OPEN 4u         /* files a cartridge may have open */
#define PRG32_SD_READ 0u             /* open an existing file to read */
#define PRG32_SD_WRITE 1u            /* create, or empty an existing file, to write */
#define PRG32_SD_APPEND 2u           /* create, or write after the end */
#define PRG32_SD_ERR_UNAVAILABLE (-1) /* no card, or no card slot on this target */
#define PRG32_SD_ERR_NAME (-2)        /* a name outside the rules above */
#define PRG32_SD_ERR_NOT_FOUND (-3)   /* no such file (or past the last, for list) */
#define PRG32_SD_ERR_HANDLE (-4)      /* not an open file of this cartridge */
#define PRG32_SD_ERR_TOO_MANY (-5)    /* PRG32_SD_MAX_OPEN files already open */
#define PRG32_SD_ERR_IO (-6)          /* the card failed, or was taken out */
#define PRG32_SD_ERR_FULL (-7)        /* the card is full */
#define PRG32_SD_ERR_INVALID (-8)     /* a NULL buffer, an unknown mode, a read on a write file */

/* 1 when a card is mounted and the calls below can work, 0 otherwise. */
int prg32_sd_available(void);
/* Open the cartridge's file name in a PRG32_SD_* mode; return a handle
 * (0 or more) for the calls below, or an error. */
int prg32_sd_open(const char *name, uint32_t mode);
/* Read up to size bytes at the file's position; return the bytes read, 0 at
 * the end of the file. */
int prg32_sd_read(int handle, void *buffer, uint32_t size);
/* 1 when a read of the file opened for reading stopped at its end (a read
 * returned fewer bytes than asked, as C's feof()), 0 otherwise, or an error
 * (PRG32_SD_ERR_INVALID for a write file). prg32_sd_seek() clears it.
 * ABI 1.20. */
int prg32_sd_eof(int handle);
/* Write size bytes at the file's position; return size, or an error
 * (PRG32_SD_ERR_FULL when the card has no room for all of them). */
int prg32_sd_write(int handle, const void *data, uint32_t size);
/* Move the position to offset bytes from the start of the file; a write
 * file grows to it at the next write. */
int prg32_sd_seek(int handle, uint32_t offset);
/* Write the file's data to the card and free its handle. */
int prg32_sd_close(int handle);
/* The size in bytes of the cartridge's file name, or an error. */
int prg32_sd_size(const char *name);
/* Delete the cartridge's file name (it must not be open). */
int prg32_sd_delete(const char *name);
/* Copy the name of the cartridge's file number index (0, 1, ... in the
 * card's directory order, which only changes when files do) into name
 * (capacity bytes, PRG32_SD_NAME_MAX is enough) and return its size, or
 * PRG32_SD_ERR_NOT_FOUND past the last file. Files a computer put there with
 * names outside the rules are not listed. */
int prg32_sd_list(uint32_t index, char *name, uint32_t capacity);
/** @} */

/** @name Cartridges on the microSD card (ABI 1.21, feature PRG32_FEATURE_SD_CARTS)
 * The cartridges a player copied to PRG32/CARTS of the card
 * (docs/hardware/sd_card.md), for a cartridge that starts others. Both calls
 * return a negative PRG32_SD_ERR_* value on failure and may take tens of
 * milliseconds. docs/software/abi.md#cartridges-on-the-microsd-card.
 * @{ */
#define PRG32_CART_CARD_NAME_MAX 64u /* bytes of a name buffer, with the NUL */
/* Copy the file name of cartridge number index (0, 1, ... in the card's
 * directory order) into name and return its size in bytes, or
 * PRG32_SD_ERR_NOT_FOUND past the last one. Index 0 first mounts a card that
 * was inserted after the console started. */
int prg32_cart_card_list(uint32_t index, char *name, uint32_t capacity);
/* Run a cartridge of the card by its file name. It is read and checked now;
 * on success (0) it replaces the calling cartridge once its init, update or
 * draw returns. PRG32_SD_ERR_INVALID: this firmware cannot run the file. The
 * caller keeps running after an error. */
int prg32_cart_card_run(const char *name);
/** @} */

/** @name Icons of stored cartridges (ABI 1.22, feature PRG32_FEATURE_CART_ICON)
 * The picture packaged with a cartridge, its ICON metadata block, for a
 * cartridge that shows others. docs/software/abi.md#icons-of-stored-cartridges.
 * @{ */
/* Copy up to size bytes of the icon file (PNG or JPEG, as packaged) of the
 * cartridge in slot, from offset, into buffer; return how many, 0 past its
 * end, or -1 when the slot is empty or its cartridge has no icon. */
int prg32_cart_icon_read(uint8_t slot, uint32_t offset, void *buffer, uint32_t size);
/** @} */

/** @name Web requests (ABI 1.21, feature PRG32_FEATURE_WEB)
 * One HTTP or HTTPS GET at a time, done in the background: start it, ask
 * prg32_web_status() once a frame, then read the body. HTTPS certificates are
 * checked. A request ends with the cartridge that made it.
 * docs/software/abi.md#web-requests.
 * @{ */
#define PRG32_WEB_URL_MAX 256u        /* bytes of an address, with the NUL */
#if defined(CONFIG_SPIRAM) && CONFIG_SPIRAM
#define PRG32_WEB_BODY_MAX (256u * 1024u) /* largest body kept: with PSRAM */
#else
#define PRG32_WEB_BODY_MAX (48u * 1024u)  /* and without, if the heap has room */
#endif
#define PRG32_WEB_ERR_IDLE (-1)       /* no request, or not finished yet */
#define PRG32_WEB_ERR_URL (-2)        /* not an address (or Store id) these calls take */
#define PRG32_WEB_ERR_BUSY (-3)       /* the last request is still being given up: try again */
#define PRG32_WEB_ERR_CONNECT (-4)    /* no network, no such host, no answer */
#define PRG32_WEB_ERR_IO (-5)         /* the answer broke off */
#define PRG32_WEB_ERR_TOO_LARGE (-6)  /* more than PRG32_WEB_BODY_MAX, or than capacity */
#define PRG32_WEB_ERR_MEMORY (-7)     /* the console is out of memory */
#define PRG32_WEB_ERR_SLOT (-8)       /* the slot is not empty, or no card is there */
#define PRG32_WEB_ERR_CARTRIDGE (-9)  /* the Store's cartridge was refused */
#define PRG32_STORE_TO_CARD (-1)      /* prg32_store_install(): PRG32/CARTS on the card */

/* Start fetching url (http://, https://, or store:/path for a path of the
 * console's Cartridge Store) and return 0, or an error. It closes the
 * cartridge's earlier request. */
int prg32_web_get(const char *url);
/* 0 while the request runs; then its HTTP status (200, 404, ...) or an error. */
int prg32_web_status(void);
/* The size in bytes of the finished request's body. */
int prg32_web_size(void);
/* Copy up to size bytes of the body from offset; return how many, 0 past its
 * end. */
int prg32_web_read(uint32_t offset, void *buffer, uint32_t size);
/* Copy the address the finished body came from, after redirects, and return
 * its length. */
int prg32_web_url(char *url, uint32_t capacity);
/* Forget the request and free its body. */
void prg32_web_close(void);
/* Download a Cartridge Store game (its catalog id and version) into an empty
 * slot, or onto the card (PRG32_STORE_TO_CARD). It runs as a request:
 * prg32_web_status() gives 200 when the game is installed, and the body is a
 * short text that says what went wrong otherwise. A slot that holds a
 * cartridge is refused. A started installation goes on after
 * prg32_web_close(). */
int prg32_store_install(const char *id, const char *version, int slot);
/** @} */

/** @name Resident setup and host transport
 * These functions are firmware services and are not exported through the
 * portable cartridge ABI table. */
void prg32_setup_request(void);
int prg32_setup_take_request(void);
bool prg32_setup_interrupted(void);
/** Ends a setup message screen: draws "A/B CONTINUE" on the hint row, then
 * waits for A, SELECT, or B (or for an upload or RUN to take over). With
 * timeout_ms > 0 the screen also continues by itself after that time. The key
 * is released before it returns, so it never acts on the next screen. */
void prg32_setup_wait_continue(uint32_t timeout_ms);
/** True while another task waits to unload or replace the running cartridge
 * (an upload, RUN, or /api/games/select). */
bool prg32_cart_takeover_pending(void);
void prg32_setup_run(void);
void prg32_usb_protocol_start(void);
bool prg32_usb_protocol_busy(void);
/** @} */

/** @name Text console
 * Console output targets the 40x25 character surface. Strings are consumed
 * synchronously and are not retained after the call.
 * @{ */
void prg32_console_clear(void);
void prg32_console_putc(int ch);
void prg32_console_write(const char *s);
void prg32_console_hex32(uint32_t value);
/** @} */

/** @name Immediate-mode graphics and status bands
 * Cartridge coordinates address the 320x200 viewport unless fullscreen mode
 * is enabled by resident UI. Drawing is clipped; non-positive rectangle sizes
 * draw nothing. `present` publishes the completed back buffer. Cartridge draw
 * callbacks are already serialized by the runtime and normally should not
 * acquire the graphics lock themselves.
 *
 * Snapshot rows copy RGB565 pixels into caller storage and return the number
 * copied or a negative error. Band text is copied by the runtime. Fullscreen,
 * persistent band configuration, and lock management are primarily resident
 * firmware services and should be used cautiously by cartridges.
 * @{ */
void prg32_gfx_clear(uint16_t color);
void prg32_gfx_clear_indexed(uint8_t index);
void prg32_gfx_present(void);
void prg32_gfx_lock(void);
/* Firmware only (not in the ABI): prg32_gfx_lock() without waiting for an
 * asynchronous display flush; the main loop's frame bracket uses it. */
void prg32_gfx_lock_nowait(void);
int prg32_gfx_try_lock(uint32_t timeout_ms);
void prg32_gfx_unlock(void);
void prg32_gfx_set_fullscreen(int enabled);
int prg32_gfx_fullscreen_enabled(void);
void prg32_gfx_set_band_color(uint16_t color);
void prg32_gfx_use_background_bands(void);
void prg32_band_set_mode(uint8_t band, prg32_band_mode_t mode);
prg32_band_mode_t prg32_band_mode(uint8_t band);
const char *prg32_band_mode_name(prg32_band_mode_t mode);
void prg32_band_set_text(uint8_t band, const char *text);
void prg32_band_set_game_info(const char *text);
void prg32_band_log(const char *message);
void prg32_band_set_colors(uint8_t band, uint16_t fg, uint16_t bg);
void prg32_band_use_default_colors(uint8_t band);
void prg32_band_load_config(void);
void prg32_band_save_config(void);
/* Firmware only: return the palette, bands and viewport to their defaults and
 * what the developer menu saved, before a cartridge starts or setup opens. Must
 * not hold the cartridge lock. */
void prg32_band_reset(void);
/* Firmware only: free the tile grid, playfield and platform tile flags that a
 * cartridge's first tile call allocated (about 9.5 KB), so the next game gets
 * that heap back. Called between cartridges, from the task that runs them. */
void prg32_tile_release(void);
void prg32_platform_release(void);
/* Firmware only: the text of a band the developer menu set to CUSTOM. */
void prg32_band_set_setup_text(uint8_t band);
void prg32_gfx_pixel(int x, int y, uint16_t color);
void prg32_gfx_rect(int x, int y, int w, int h, uint16_t color);
void prg32_gfx_pixel_indexed(int x, int y, uint8_t index);
void prg32_gfx_rect_indexed(int x, int y, int w, int h, uint8_t index);
void prg32_palette_set(uint8_t index, uint16_t rgb565);
uint16_t prg32_palette_get(uint8_t index);
/* Firmware only: restore the default system palette. */
void prg32_palette_reset(void);
void prg32_gfx_text8(int x, int y, const char *s, uint16_t fg, uint16_t bg);
int prg32_gfx_snapshot_row_rgb565(int y, uint16_t *out, size_t pixels);
void prg32_splash_draw(const char *title, const char *subtitle, uint16_t bg,
                       uint16_t fg, uint16_t accent);
void prg32_splash_show(const char *title, const char *subtitle,
                       uint32_t duration_ms, uint16_t bg, uint16_t fg,
                       uint16_t accent);
void prg32_splash_draw_game(const char *title, const char *subtitle,
                            uint16_t bg, uint16_t fg, uint16_t accent);
void prg32_splash_show_game(const char *title, const char *subtitle,
                            uint32_t duration_ms, uint16_t bg, uint16_t fg,
                            uint16_t accent);
void prg32_splash_show_default(void);
void prg32_debug_overlay_draw(int enabled, int x, int y, uint32_t input_mask,
                              uint32_t frame);
/** @} */

/** @name On-screen text entry
 * Initialize once with caller-owned storage, then update once per frame and
 * draw as needed. `update` returns nonzero when editing completes; inspect the
 * descriptor's done/cancelled fields to distinguish the outcome.
 * @{ */
void prg32_keyboard_init(prg32_keyboard_t *keyboard, char *buffer,
                         size_t capacity);
int prg32_keyboard_update(prg32_keyboard_t *keyboard, uint32_t input_mask);
void prg32_keyboard_draw(const prg32_keyboard_t *keyboard, int x, int y);
int prg32_text_input(char *buffer, size_t capacity, const char *title);
/** @} */

/** @name Tiles and scrolling playfields
 * Tiles are 8x8 one-bit masks expanded with RGB565 foreground/background
 * colors. Playfield maps contain tile IDs; layer, tile, and map coordinates
 * outside their documented ranges are ignored (getters return zero).
 *
 * Scroll and camera positions use pixels. Parallax factors are Q8 fixed point,
 * where PRG32_PARALLAX_1X means one screen pixel per camera pixel.
 * `transparent_zero` treats tile ID zero as transparent. The present helper
 * draws the configured playfield composition and publishes it.
 * @{ */
void prg32_tile_clear(uint16_t color);
void prg32_tile_define(uint8_t id, const uint8_t *bitmap8x8, uint16_t fg,
                       uint16_t bg);
void prg32_tile_put(uint8_t tx, uint8_t ty, uint8_t id);
void prg32_tile_present(void);
void prg32_playfield_clear(uint8_t layer, uint8_t tile_id);
void prg32_playfield_put(uint8_t layer, uint8_t tx, uint8_t ty, uint8_t id);
uint8_t prg32_playfield_get(uint8_t layer, uint8_t tx, uint8_t ty);
void prg32_playfield_scroll(uint8_t layer, int x, int y);
void prg32_playfield_scroll_by(uint8_t layer, int dx, int dy);
void prg32_playfield_parallax(uint8_t layer, int x_q8, int y_q8);
void prg32_playfield_camera(int x, int y);
int prg32_playfield_camera_x(void);
int prg32_playfield_camera_y(void);
void prg32_playfield_draw(uint8_t layer, int transparent_zero);
void prg32_playfield_draw_dual(void);
void prg32_playfield_present(void);
/** @} */

/** @name Platform collision helpers
 * Collision uses axis-aligned integer pixel bounds against tile flags.
 * actor_move applies a requested delta with collision resolution and returns
 * PRG32_PLATFORM_* contacts. actor_step additionally derives horizontal and
 * jump movement from an input mask and applies gravity, all in integer units
 * per update. Call actor_init before either operation.
 * @{ */
void prg32_platform_tile_flags(uint8_t tile_id, uint8_t flags);
uint8_t prg32_platform_tile_flags_get(uint8_t tile_id);
uint8_t prg32_platform_tile_at(uint8_t layer, int pixel_x, int pixel_y);
int prg32_platform_solid_at(uint8_t layer, int pixel_x, int pixel_y);
void prg32_platform_actor_init(prg32_platform_actor_t *actor, uint8_t layer,
                               int x, int y, int w, int h);
uint16_t prg32_platform_actor_move(prg32_platform_actor_t *actor, int dx,
                                   int dy);
uint16_t prg32_platform_actor_step(prg32_platform_actor_t *actor,
                                   uint32_t input_mask, int move_speed,
                                   int jump_speed, int gravity, int max_fall);
void prg32_platform_camera_follow(const prg32_platform_actor_t *actor,
                                  int deadzone_x, int deadzone_y);
/** @} */

/** @name Sprites and animation
 * Hitboxes use half-open rectangles and return a boolean intersection.
 * RGB565 sprite functions consume row-major pixels. A pixel equal to the
 * transparent key is skipped. Indexed frame data remains packed in cartridge
 * memory and is expanded at draw time; frame indices wrap by frame_count.
 *
 * PRG32_SPRITE_INDEXED/PRG32_SPRITE_BITPLANES are tagged-pointer adapters for
 * legacy RGB565 sprite entry points. Use only naturally aligned static asset
 * descriptors, never arbitrary or dynamically byte-aligned pointers.
 * @{ */
int prg32_sprite_hitbox(int ax, int ay, int aw, int ah, int bx, int by, int bw,
                        int bh);
void prg32_sprite_draw_8x8(int x, int y, const uint8_t *bits, uint16_t fg,
                           uint16_t bg);
void prg32_sprite_draw_16x16(int x, int y, const uint16_t *rgb565);
void prg32_sprite_draw_24x24(int x, int y, const uint16_t *rgb565);
uint32_t prg32_sprite_anim_frame(uint32_t now_ms, uint32_t frame_count,
                                 uint32_t frame_ms);
void prg32_sprite_draw_frame(int x, int y, int w, int h, const uint16_t *frames,
                             uint32_t frame, uint16_t transparent);
void prg32_sprite_anim_init(prg32_anim_sprite_t *sprite, const uint16_t *frames,
                            uint16_t width, uint16_t height,
                            uint16_t frame_count, uint16_t frame_ms,
                            uint16_t transparent);
void prg32_sprite_anim_update(prg32_anim_sprite_t *sprite, uint32_t now_ms);
void prg32_sprite_anim_draw(const prg32_anim_sprite_t *sprite, int x, int y);
void prg32_sprite_draw_indexed(int x, int y,
                               const prg32_indexed_sprite_t *sprite,
                               uint32_t frame);
void prg32_sprite_draw_bitplanes(int x, int y,
                                 const prg32_indexed_sprite_t *sprite,
                                 uint32_t frame);
/** @} */

/* Assembly demos export per-game init/update/draw symbols selected by main. */

/**
 * @brief Memory statistics for the PRG32 runtime.
 *
 * NOTE: The ESP-IDF API /api/memory also supports retrieving per-task dynamic
 * heap allocations and boot memory checkpoints if you build with tracking
 * enabled: `python3 -m prg32 esp32c6 build --enable-heap-tracking`. That
 * configuration alters the heap allocator struct size and therefore cannot be
 * enabled solely from prg32 code. If enabled, the Python CLI tool will
 * automatically present a detailed dynamic memory breakdown.
 * However this option introduces overhead and should only be enabled during the
 * information collection.
 */
typedef struct {
  /* Values are an instantaneous best-effort snapshot and can change as other
   * FreeRTOS tasks allocate memory. Sizes are bytes. */
  uint32_t static_bss_bytes;
  uint32_t static_data_bytes;
  uint32_t heap_total_bytes;
  uint32_t heap_free_bytes;
  uint32_t heap_allocated_bytes;
  uint32_t heap_largest_free_block;
} prg32_memory_stats_t;

/** Fill caller-owned statistics and optionally emit the same summary to the
 * firmware log. Passing NULL to prg32_memory_get_stats is a no-op. */
void prg32_memory_get_stats(prg32_memory_stats_t *stats);
void prg32_memory_log_stats(void);

/** Return a uniformly distributed integer in the inclusive range [min, max].
 * If max is less than or equal to min, return min.
 */
uint32_t prg32_random_number(uint32_t min, uint32_t max);

/** Print one debug line from a cartridge to the serial console (ABI 1.17).
 * format and the arguments follow the standard C printf(); the line is
 * written at ESP-IDF log level INFO with the tag prg32_cartridge_debug and a
 * newline. Text past 255 bytes is cut and ends with "...". NULL prints
 * nothing.
 */
void prg32_debug(const char *format, ...);

#ifdef __cplusplus
}
#endif
#endif
