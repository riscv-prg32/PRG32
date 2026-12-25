#ifndef PRG32_SD_H
#define PRG32_SD_H

/* The microSD card (docs/hardware/sd_card.md).
 *
 * Built in with CONFIG_PRG32_SD_CARD (the ESP32-P4 waveshare_none_esp32p4devkit_ili9341_es8311 profile). The
 * card holds a FAT file system (FAT12, FAT16 or FAT32), mounted at
 * PRG32_SD_MOUNT_POINT, so that any computer can read and write it:
 *
 *   PRG32/CARTS/        cartridges (*.prg32): listed, run, copied to a slot,
 *                       and the target of Store downloads to the card
 *   PRG32/DATA/<app>/   files a cartridge writes through the prg32_sd_* ABI
 *                       calls of prg32.h, one folder per application
 *
 * Without CONFIG_PRG32_SD_CARD every call here reports that no card is there,
 * and the cartridge ABI calls return PRG32_SD_ERR_UNAVAILABLE, so the same
 * source builds for every target (docs/software/platform_port.md).
 *
 * Firmware-internal: not part of the cartridge ABI. Every call may block on
 * the card for tens of milliseconds; menus and the HTTP API call them, never
 * a per-frame path of the firmware. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PRG32_SD_MOUNT_POINT "/sd"
/* Longest cartridge file name listed, without the NUL. */
#define PRG32_SD_CART_NAME_MAX 63u
/* Cartridges listed from PRG32/CARTS (the first ones in name order). */
#define PRG32_SD_CART_LIST_MAX 64

typedef struct {
    char file[PRG32_SD_CART_NAME_MAX + 1u];  /* name in PRG32/CARTS */
    uint32_t size;                           /* bytes */
} prg32_sd_cart_entry_t;

/* Boot: mount the card when one is in the slot. Never fails the boot. */
void prg32_sd_init(void);

/* True when the firmware was built with microSD support. */
bool prg32_sd_built(void);

/* Mount the card now (after it was inserted). Returns 0 when a card is
 * mounted, already or now, -1 otherwise with prg32_sd_last_error(). */
int prg32_sd_mount(void);

/* Close every file and unmount, so that the card can be taken out. */
void prg32_sd_unmount(void);

bool prg32_sd_mounted(void);

/* Short state for menus: "READY", "NO CARD", "NOT FAT", "NOT BUILT", ... */
const char *prg32_sd_status(void);

/* Text of the last failure of a call of this header. */
const char *prg32_sd_last_error(void);

/* Size of the file system and its free bytes. Returns 0, or -1 without a card. */
int prg32_sd_space(uint64_t *total_bytes, uint64_t *free_bytes);

/* List the cartridge files of PRG32/CARTS, sorted by name: fills up to
 * max entries and returns how many, or -1 without a card. */
int prg32_sd_cart_list(prg32_sd_cart_entry_t *entries, int max);

/* Load PRG32/CARTS/<file> into RAM (PSRAM where the board has it) and run it,
 * checked as an upload is. The cartridge's sound plays from that copy, which
 * the loader frees when another cartridge replaces it (prg32_cart.c). */
int prg32_sd_cart_run(const char *file);

/* Read a cartridge file of PRG32/CARTS into memory the caller frees. Returns
 * 0, or a PRG32_SD_ERR_* value with prg32_sd_last_error(). It does not check
 * that the file is a cartridge this firmware can run. */
int prg32_sd_cart_load(const char *file, void **out, size_t *out_size);

/* Copy PRG32/CARTS/<file> into a cartridge slot, checked as an upload is. */
int prg32_sd_cart_copy(const char *file, uint8_t slot);

/* Write a whole cartridge image to PRG32/CARTS/<file>, replacing a file of
 * that name only once the new one is complete. The image is checked first
 * (prg32_cart_check_image), so the card never holds a cartridge the
 * firmware refuses. */
int prg32_sd_cart_save(const char *file, const void *image, size_t size);

/* Delete PRG32/CARTS/<file>. */
int prg32_sd_cart_delete(const char *file);

/* Close the files the cartridge opened (prg32_sd_open). The loader calls it
 * before another cartridge loads and when one unloads. */
void prg32_sd_files_close_all(void);

#endif
