#ifndef PRG32_INPUT_COMMON_H
#define PRG32_INPUT_COMMON_H

/* Input rules shared by every input source (docs/software/platform_port.md).
 *
 * These functions turn readings into the PRG32 button mask and axes. They do
 * no I/O and take no lock, so drivers for new sources (USB and BLE HID on the
 * ESP32-P4, host input on Qt and iOS) can reuse them, and the golden
 * controller traces (tests/golden/) check them on a computer. Reading GPIO,
 * the ADC, or a HID report stays in the drivers; locking stays with the
 * caller. */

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

#endif
