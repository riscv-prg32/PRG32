#include "prg32.h"

/* Save data demo (ABI 1.9): slot 0 counts how many times the cartridge has
 * started, slot 1 keeps a coin counter that A increases and B deletes.
 * Everything survives a power cycle. See docs/software/save_abi.md. */

#define SAVE_SCHEMA 1u   /* this demo's own data version */

typedef struct {
    uint32_t starts;
} boot_record_t;

static boot_record_t boot;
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

static void read_coins(void) {
    has_coins = prg32_save_read(1, &coins, sizeof(coins)) == (int)sizeof(coins);
}

static void read_free_space(void) {
    prg32_save_caps_t caps;
    free_bytes = prg32_save_caps(&caps) == 0 ? caps.free_bytes : 0;
}

void save_data_c_init(void) {
    /* A missing save reads as PRG32_SAVE_ERR_NOT_FOUND: start counting at 0. */
    if (prg32_save_read(0, &boot, sizeof(boot)) != (int)sizeof(boot)) {
        boot.starts = 0;
    }
    boot.starts++;
    last_result = prg32_save_write(0, SAVE_SCHEMA, &boot, sizeof(boot));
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
        last_result = prg32_save_write(1, SAVE_SCHEMA, &coins, sizeof(coins));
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
    number_text("STARTS ", (int32_t)boot.starts);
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
