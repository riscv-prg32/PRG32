#ifndef PRG32_STORAGE_H
#define PRG32_STORAGE_H

/* Storage primitives: the cartridge slots and the small settings store,
 * behind one interface so that the common runtime (prg32_cart.c) does not
 * name the target's flash or key/value API. New storage back ends (ESP32-P4
 * flash, an SD card, or a host sandbox directory for PRG32-QT and PRG32-iOS,
 * as the unified platform plan describes in docs/roadmap/unified_platform_plan.md)
 * implement this header instead of changing the runtime.
 *
 * Firmware-internal: cartridges never see this header, and nothing here is
 * part of the cartridge ABI.
 *
 * Errors: every int-returning function returns 0 on success and the target's
 * own error code otherwise; prg32_storage_err_name() turns a code into text.
 * On ESP32-C6 and QEMU the codes are esp_err_t values. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- Cartridge slots ----
 *
 * Slot n (0..PRG32_CART_SLOT_COUNT-1) is one flash region, partition "cartN"
 * of profiles/partitions_prg32.csv on ESP32-C6 and QEMU. The region behaves
 * like NOR flash: erase before write, in whole erase units. */

/* Size of the slot's region in bytes, or 0 when the slot has no region
 * (out of range, or the partition is missing from the table). */
size_t prg32_storage_slot_size(uint8_t slot);

/* The smallest erasable unit of the slot's region, in bytes. */
size_t prg32_storage_slot_erase_unit(uint8_t slot);

int prg32_storage_slot_read(uint8_t slot, size_t offset, void *dst, size_t len);

/* offset and len must be multiples of prg32_storage_slot_erase_unit(). */
int prg32_storage_slot_erase(uint8_t slot, size_t offset, size_t len);

/* Write into erased bytes only. */
int prg32_storage_slot_write(uint8_t slot, size_t offset, const void *src, size_t len);

/* A read-only view of len bytes of the slot, valid until it is unmapped.
 * The runtime keeps the view of the loaded cartridge open, because its AUDIO
 * block is played straight from it. */
typedef uint32_t prg32_storage_map_t;

int prg32_storage_slot_map(uint8_t slot, size_t offset, size_t len,
                           const void **data, prg32_storage_map_t *map);
void prg32_storage_unmap(prg32_storage_map_t map);

const char *prg32_storage_err_name(int err);

/* ---- Save region ----
 *
 * One flash region for the cartridge saves (prg32_save.c, docs/software/save_abi.md),
 * partition "saves" on ESP32-C6 and QEMU. Same NOR rules as the slots. */

/* Size of the save region in bytes, or 0 when there is none. */
size_t prg32_storage_saves_size(void);
size_t prg32_storage_saves_erase_unit(void);
int prg32_storage_saves_read(size_t offset, void *dst, size_t len);
/* offset and len must be multiples of prg32_storage_saves_erase_unit(). */
int prg32_storage_saves_erase(size_t offset, size_t len);
/* Write into erased bytes only. */
int prg32_storage_saves_write(size_t offset, const void *src, size_t len);

/* ---- Settings ----
 *
 * Small named values, grouped in namespaces (NVS on ESP32-C6 and QEMU).
 * Open a namespace, read or change values, commit, close. */

typedef uint32_t prg32_settings_t;

/* Make the settings store usable; call before every open. A store that is
 * full or was written by a newer format is erased and started again. */
int prg32_settings_init(void);

int prg32_settings_open(const char *name_space, bool writable, prg32_settings_t *settings);
int prg32_settings_get_u8(prg32_settings_t settings, const char *key, uint8_t *value);
int prg32_settings_set_u8(prg32_settings_t settings, const char *key, uint8_t value);

/* Erasing a key that is not there succeeds. */
int prg32_settings_erase_key(prg32_settings_t settings, const char *key);

int prg32_settings_commit(prg32_settings_t settings);
void prg32_settings_close(prg32_settings_t settings);

#endif
