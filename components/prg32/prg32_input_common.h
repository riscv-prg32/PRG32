#ifndef PRG32_INPUT_COMMON_H
#define PRG32_INPUT_COMMON_H

/* Input rules shared by every input source (docs/software/platform_port.md).
 *
 * These functions turn readings into the PRG32 button mask and axes. They do
 * no I/O and take no lock, so drivers for new sources (USB HID on the
 * ESP32-P4, host input on Qt and iOS) can reuse them, and the golden
 * controller traces (tests/golden/) check them on a computer. Reading GPIO,
 * the ADC, or a HID report stays in the drivers; locking stays with the
 * caller. */

#include <stddef.h>
#include <stdint.h>
#include "prg32.h"

/* Full deflection of an axis: axes run from -127 to 127. */
#define PRG32_INPUT_AXIS_FULL 127

/* ---- Held keys (remote KEY messages) ------------------------------------- */

/* One slot per button bit, LEFT (bit 0) to R (bit 10). */
#define PRG32_INPUT_HOLD_KEYS PRG32_REMOTE_KEY_COUNT

/* A main loop reads the controller once per frame, so a held key must
 * survive this many reads for the cartridge to see it once. */
#define PRG32_INPUT_HOLD_MIN_READS 2u

/* Keys pressed for a time by someone who cannot hold a button: a key stays
 * down until its hold time has passed AND it has been read
 * PRG32_INPUT_HOLD_MIN_READS times, so a press is never lost between two
 * frames. Bits above R are kept until released. */
typedef struct {
    volatile uint32_t active;   /* may be read without the caller's lock */
    uint8_t reads[PRG32_INPUT_HOLD_KEYS];
    uint32_t release_ms[PRG32_INPUT_HOLD_KEYS];
} prg32_input_hold_t;

/* Buttons that act only when held on purpose, such as the restart hotkey. */
typedef struct {
    bool down;          /* held at the last read */
    uint32_t since_ms;  /* first read of this hold */
    uint32_t last_ms;   /* latest read of this hold */
} prg32_input_long_press_t;

/* Longest time between two reads that still counts as one hold: across a
 * longer gap the buttons could have been released and pressed again. */
#define PRG32_INPUT_LONG_PRESS_GAP_MS 1000u

/* Call on every read with whether the buttons are down. True once they have
 * been down on every read for hold_ms; then the count starts again. */
bool prg32_input_long_press(prg32_input_long_press_t *press, bool down,
                            uint32_t now_ms, uint32_t hold_ms);

/* Press the keys in mask until now_ms + hold_ms (wrapping milliseconds). */
void prg32_input_hold_press(prg32_input_hold_t *hold, uint32_t mask,
                            uint32_t now_ms, uint32_t hold_ms);

/* Release the keys in mask at once. */
void prg32_input_hold_release(prg32_input_hold_t *hold, uint32_t mask);

/* One controller read at now_ms: count the read, drop expired keys, and
 * return the keys still down. */
uint32_t prg32_input_hold_read(prg32_input_hold_t *hold, uint32_t now_ms);

/* ---- Axes ---------------------------------------------------------------- */

/* Map a reading to -127..127 around its rest point. Each side is scaled on
 * its own travel (min..center, center..max), positions within deadzone of the
 * rest point read 0, and the remaining travel is rescaled so full deflection
 * still reads 127. Readings past min or max read +/-127. */
int prg32_input_scale_axis(int raw, int min, int center, int max, int deadzone);

/* LEFT/RIGHT/UP/DOWN from axes (-127 = left/up). A direction turns on at
 * threshold and, once on (held), turns off only below three fifths of it, so
 * a stick near the threshold does not flicker. Diagonals set two bits. */
uint32_t prg32_input_direction_bits(int x, int y, uint32_t held, int threshold);

/* One axis from two digital directions: -127, 0, or 127. Pressing both
 * directions, or neither, gives 0. */
int32_t prg32_input_digital_axis(uint32_t buttons, uint32_t negative, uint32_t positive);

/* ---- Arbitration between sources (Phase E increment 6) -------------------- */

/* Opposing directions cancel: LEFT with RIGHT reads as neither, and UP with
 * DOWN reads as neither, whichever sources pressed them. Applied once, to
 * the joined button register, so the result does not depend on the order
 * the sources are read in. Other bits are kept. */
uint32_t prg32_input_cancel_opposing(uint32_t buttons);

/* One analog device drives both axes at a time. A source is at rest when
 * both its axes read 0 (inside its dead zone). The active source keeps the
 * axes until it is back at rest; then the first source, in the caller's
 * priority order, that is off rest takes them. A device that disconnects
 * reads as at rest, so the axes pass on. Zero-initialize. */
typedef struct {
    uint8_t active;   /* source index + 1; 0 when no source is active */
} prg32_input_analog_arbiter_t;

/* Choose the active source among `count` (x[i], y[i]) readings and return
 * its index, or -1 when every source is at rest. */
int prg32_input_analog_select(prg32_input_analog_arbiter_t *arbiter, const int *x,
                              const int *y, int count);

/* ---- Typed keys (prg32_read_key) ----------------------------------------- */

/* Characters typed and not yet read, oldest first. A full queue drops new
 * characters and counts them: a cartridge that never reads keys loses
 * nothing it wanted, and one that reads every frame never fills it. */
#define PRG32_INPUT_KEY_QUEUE 32

typedef struct {
    uint16_t keys[PRG32_INPUT_KEY_QUEUE];
    uint8_t head;           /* index of the oldest key */
    uint8_t count;
    uint32_t dropped;       /* keys lost to a full queue */
} prg32_input_key_queue_t;

/* Add a key; returns 0 when the queue was full and the key was dropped.
 * Key 0 is not a key and is ignored. */
int prg32_input_key_push(prg32_input_key_queue_t *queue, uint16_t key);

/* Take the oldest key, or 0 when the queue is empty. */
uint16_t prg32_input_key_pop(prg32_input_key_queue_t *queue);

/* Forget every key not yet read. */
void prg32_input_key_clear(prg32_input_key_queue_t *queue);

/* Add `count` keys in order, or none of them when they do not all fit (the
 * device protocol's TYPE message: a text is typed whole or refused, never
 * cut). Returns 1 when they were added and 0 when the queue had too little
 * room; a refusal is not counted in `dropped`. Keys 0 are skipped. */
int prg32_input_key_push_all(prg32_input_key_queue_t *queue, const uint16_t *keys,
                             size_t count);

/* A byte of a TYPE text as a typed key: printable ASCII (32 to 126) as it is,
 * newline as PRG32_KEY_ENTER, and backspace (8), tab (9), escape (27), and
 * delete (127) as their keys. Any other byte, carriage return and bytes of
 * non-ASCII UTF-8 included, cannot be typed and gives 0. */
uint16_t prg32_input_type_char(uint8_t byte);

/* ---- Mouse movement (prg32_read_mouse) ----------------------------------- */

/* Movement added and not yet taken. Each total saturates at
 * PRG32_INPUT_MOUSE_LIMIT counts, far more than a mouse moves between two
 * frames, so the sums never overflow. */
#define PRG32_INPUT_MOUSE_LIMIT 1000000

typedef struct {
    int32_t dx;
    int32_t dy;
    int32_t wheel;
} prg32_input_mouse_motion_t;

/* Add the movement of one report. */
void prg32_input_mouse_add(prg32_input_mouse_motion_t *motion,
                           int32_t dx, int32_t dy, int32_t wheel);

/* Take the movement: as much as fits in -32767..32767 (dx, dy) and
 * -127..127 (wheel); the rest stays for the next take. */
void prg32_input_mouse_take(prg32_input_mouse_motion_t *motion,
                            int16_t *dx, int16_t *dy, int8_t *wheel);

/* ---- Latency histograms (input timing) ----------------------------------- */

/* Times in buckets of bucket_us: bucket i holds i * bucket_us up to
 * (i + 1) * bucket_us - 1; longer times only count as overflow. Counts
 * saturate. 128 buckets keep one histogram near half a kilobyte. */
#define PRG32_INPUT_LATENCY_BUCKETS 128

typedef struct {
    uint32_t bucket_us;
    uint32_t counts[PRG32_INPUT_LATENCY_BUCKETS];
    uint32_t overflow;      /* times past the last bucket */
    uint32_t count;         /* every time added */
    uint32_t max_us;
    uint64_t total_us;
} prg32_input_latency_t;

/* Empty histogram with the given bucket width (1 us or more). */
void prg32_input_latency_init(prg32_input_latency_t *latency, uint32_t bucket_us);

/* Add one time. */
void prg32_input_latency_add(prg32_input_latency_t *latency, uint32_t us);

/* The time below which percent (1..100) of the times fall, at bucket
 * resolution: the upper edge of the bucket that holds it, or max_us when it
 * falls in the overflow; 0 for an empty histogram. */
uint32_t prg32_input_latency_percentile(const prg32_input_latency_t *latency,
                                        uint32_t percent);

#endif
