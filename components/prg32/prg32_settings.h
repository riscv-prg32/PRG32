#ifndef PRG32_SETTINGS_H
#define PRG32_SETTINGS_H

/* The settings store: small named values (volume, band choice, joystick
 * calibration, Wi-Fi networks, server addresses, scores), grouped in
 * namespaces. Part of the storage primitives (prg32_storage.h includes this
 * header), so that firmware code does not name the target's key/value API.
 * On ESP32-C6 and QEMU the store is NVS; a host or another target implements
 * this header instead.
 *
 * Firmware-internal: cartridges never see this header, and nothing here is
 * part of the cartridge ABI. Cartridges keep their data with the save ABI
 * (docs/software/save_abi.md), not here.
 *
 * Errors: every int-returning function returns 0 on success and the target's
 * own error code otherwise (esp_err_t on ESP32-C6 and QEMU);
 * prg32_storage_err_name() turns a code into text.
 *
 * Use: open a namespace, read or change values, commit, close. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef uint32_t prg32_settings_t;

/* Make the default store usable; call before every open. A store that is
 * full or was written by a newer format is erased and started again. Calling
 * it again once the store is usable does nothing and returns 0. */
int prg32_settings_init(void);

/* The same for a separate named store (the "scores" partition on ESP32-C6
 * and QEMU), opened with prg32_settings_open_in(). */
int prg32_settings_init_store(const char *store);

/* Give back the RAM a named store uses while it is usable: NVS keeps about
 * 88 bytes per 4 KiB page, about 2.8 KB for the 128 KiB "scores" partition.
 * Close every handle first; prg32_settings_init_store() makes it usable
 * again. */
int prg32_settings_close_store(const char *store);

/* Open a namespace of the default store, or of a named store. */
int prg32_settings_open(const char *name_space, bool writable, prg32_settings_t *settings);
int prg32_settings_open_in(const char *store, const char *name_space, bool writable,
                           prg32_settings_t *settings);

int prg32_settings_get_u8(prg32_settings_t settings, const char *key, uint8_t *value);
int prg32_settings_set_u8(prg32_settings_t settings, const char *key, uint8_t value);
int prg32_settings_get_u16(prg32_settings_t settings, const char *key, uint16_t *value);
int prg32_settings_set_u16(prg32_settings_t settings, const char *key, uint16_t value);

/* Text values. *len is the size of out on entry (terminator included) and
 * the size of the stored text with its terminator on return. A value larger
 * than out fails and leaves out unspecified. */
int prg32_settings_get_str(prg32_settings_t settings, const char *key, char *out, size_t *len);
int prg32_settings_set_str(prg32_settings_t settings, const char *key, const char *value);

/* Byte values, with the same *len rule as text. */
int prg32_settings_get_blob(prg32_settings_t settings, const char *key, void *out, size_t *len);
int prg32_settings_set_blob(prg32_settings_t settings, const char *key, const void *value,
                            size_t len);

/* Erasing a key that is not there succeeds. */
int prg32_settings_erase_key(prg32_settings_t settings, const char *key);

/* Changes are durable only after a successful commit. */
int prg32_settings_commit(prg32_settings_t settings);
void prg32_settings_close(prg32_settings_t settings);

#endif
