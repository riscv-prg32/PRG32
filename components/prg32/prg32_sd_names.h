#ifndef PRG32_SD_NAMES_H
#define PRG32_SD_NAMES_H

/* Names on the microSD card (docs/hardware/sd_card.md).
 *
 * The card holds a FAT file system, so that every computer can read and write
 * it. These rules turn the names PRG32 uses (a cartridge's file name, its
 * application identity, a Store id) into names that FAT and the computers'
 * own rules accept. They need no ESP-IDF, so tests/sd_names/sd_names_test.c
 * builds this file on a computer.
 *
 * Firmware-internal: the cartridge ABI gives cartridges the constants of
 * prg32.h, not this header. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Folders on the card, below the mount point. The firmware creates them when
 * it mounts a card. */
#define PRG32_SD_ROOT_DIR "PRG32"
#define PRG32_SD_CARTS_DIR "PRG32/CARTS"  /* cartridges: *.prg32 */
#define PRG32_SD_DATA_DIR "PRG32/DATA"    /* one folder per application */

/* Longest folder name made from an application identity, without the NUL. */
#define PRG32_SD_FOLDER_MAX 63u

/* A cartridge's own file name: 1 to 31 bytes of A-Z, a-z, 0-9, '.', '_' and
 * '-', not starting with '.', and not a name Windows keeps for a device
 * (CON, PRN, AUX, NUL, COM1-COM9, LPT1-LPT9, with or without an extension).
 * The limit counts the bytes before the NUL; max_size is the size of the
 * buffer that holds the name, PRG32_SD_NAME_MAX in prg32.h. */
bool prg32_sd_name_valid(const char *name, size_t max_size);

/* The folder of an application's files: every byte of app_id outside A-Z,
 * a-z, 0-9, '.', '_' and '-' becomes '_' (so "name:Poing" becomes
 * "name_Poing"), a leading '.' becomes '_', trailing dots are removed
 * because FAT drops them, and the first byte of a Windows device name
 * becomes '_' ("CON" gives "_ON"). An empty result is "_". At most
 * PRG32_SD_FOLDER_MAX bytes are kept. Returns 0, or -1 when out is NULL or
 * too small for the result and its NUL. */
int prg32_sd_app_folder(const char *app_id, char *out, size_t out_size);

/* The cartridge file name a download from the Store gets: the folder rule
 * above applied to the Store id, then ".prg32". Returns 0, or -1 when the
 * result does not fit. */
int prg32_sd_cart_file_name(const char *store_id, char *out, size_t out_size);

/* True when a directory entry is a cartridge file: it ends with ".prg32" in
 * any case and has at least one byte before it. */
bool prg32_sd_is_cart_file(const char *name);

/* The fopen() mode for a PRG32_SD_READ, PRG32_SD_WRITE or PRG32_SD_APPEND
 * mode (values 0, 1 and 2), or NULL for any other value. Files are opened in
 * binary mode. */
const char *prg32_sd_fopen_mode(uint32_t mode);

#endif
