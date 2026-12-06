#include "prg32.h"
#include "prg32_save_data.h"

/* Save data demo (ABI 1.9): slot 0 counts how many times the cartridge has
 * started, slot 1 keeps a coin counter that A increases and B deletes.
 * Everything survives a power cycle. See docs/software/save_abi.md.
 *
 * Each save is written field by field with the save data helpers
 * (prg32_save_data.h): a little-endian uint32_t, the same 4 bytes on every
 * target, instead of the bytes of a C variable or struct. */

#define SAVE_SCHEMA 1u   /* this demo's own data version */
#define SAVE_BYTES 4u    /* the largest save this demo writes */

static uint32_t starts;
static uint32_t coins;
static int has_coins;
static int last_result;
static uint32_t free_bytes;
static uint32_t previous_buttons;
static char line[40];

static void number_text(const char *label, int32_t value) {
    /* "LABEL value" without printf: cartridges have no C library. */
    char digits[12];
    int n = 0;
    uint32_t magnitude = value < 0 ? (uint32_t)(-value) : (uint32_t)value;
    do {
        digits[n++] = (char)('0' + magnitude % 10u);
        magnitude /= 10u;
    } while (magnitude && n < 11);
    int pos = 0;
    while (*label && pos < 24) {
        line[pos++] = *label++;
    }
    if (value < 0) {
        line[pos++] = '-';
    }
    while (n > 0) {
        line[pos++] = digits[--n];
    }
    line[pos] = '\0';
}

/* Reads one uint32_t save; 0 (and *found = 0) when the slot is empty or
 * holds something else. */
static uint32_t read_counter(uint32_t slot, int *found) {
    uint8_t bytes[SAVE_BYTES];
    prg32_save_reader_t r;
    prg32_save_reader_load(&r, slot, bytes, sizeof(bytes));
    uint32_t value = prg32_save_get_u32(&r);
    *found = prg32_save_reader_ok(&r);
    return *found ? value : 0u;
}

static int write_counter(uint32_t slot, uint32_t value) {
    uint8_t bytes[SAVE_BYTES];
    prg32_save_writer_t w;
    prg32_save_writer_init(&w, bytes, sizeof(bytes));
    prg32_save_put_u32(&w, value);
    return prg32_save_writer_commit(&w, slot, SAVE_SCHEMA);
}

static void read_coins(void) {
    coins = read_counter(1, &has_coins);
}

static void read_free_space(void) {
    prg32_save_caps_t caps;
    free_bytes = prg32_save_caps(&caps) == 0 ? caps.free_bytes : 0;
}

void save_data_c_init(void) {
    /* A missing save reads as PRG32_SAVE_ERR_NOT_FOUND: start counting at 0. */
    int found;
    starts = read_counter(0, &found) + 1u;
    last_result = write_counter(0, starts);
    read_coins();
    read_free_space();
    previous_buttons = prg32_input_read();
}

void save_data_c_update(void) {
    uint32_t buttons = prg32_input_read();
    uint32_t pressed = buttons & ~previous_buttons;
    previous_buttons = buttons;
    if (pressed & PRG32_BTN_A) {
        coins = has_coins ? coins + 1u : 1u;
        last_result = write_counter(1, coins);
        read_coins();
        read_free_space();
    }
    if (pressed & PRG32_BTN_B) {
        last_result = prg32_save_delete(1);
        read_coins();
        read_free_space();
    }
}

void save_data_c_draw(void) {
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "SAVE DATA", PRG32_COLOR_WHITE, 0);
    number_text("STARTS ", (int32_t)starts);
    prg32_gfx_text8(8, 30, line, PRG32_COLOR_YELLOW, 0);
    if (has_coins) {
        number_text("COINS ", (int32_t)coins);
        prg32_gfx_text8(8, 46, line, PRG32_COLOR_GREEN, 0);
    } else {
        prg32_gfx_text8(8, 46, "COINS (no save)", PRG32_COLOR_GREEN, 0);
    }
    number_text("LAST RESULT ", last_result);
    prg32_gfx_text8(8, 70, line, PRG32_COLOR_CYAN, 0);
    number_text("FREE BYTES ", (int32_t)free_bytes);
    prg32_gfx_text8(8, 86, line, PRG32_COLOR_CYAN, 0);
    prg32_gfx_text8(8, 110, "A: add a coin   B: delete coins", PRG32_COLOR_WHITE, 0);
}
