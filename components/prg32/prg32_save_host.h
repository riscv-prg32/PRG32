/* Save transfers for a host (docs/software/save_abi.md, "Export and Import").
 *
 * The cartridge calls in prg32.h always act on the running application. These
 * calls name the application explicitly, so the device protocol can list,
 * export, import, and delete the saves of any application, with or without a
 * cartridge loaded. They are firmware services: not in the cartridge ABI. */
#pragma once

#include <stdint.h>
#include "prg32.h"

/* The container header size of a `.prg32sav`: an exported save is this many
 * bytes followed by its payload. */
#define PRG32_SAVE_HEADER_SIZE 112u

typedef struct {
    char app_id[PRG32_SAVE_APP_ID_SIZE];   /* NUL-terminated */
    uint32_t slot;
    uint32_t size;        /* payload bytes */
    uint32_t schema;
    uint32_t sequence;
    uint32_t timestamp;
} prg32_save_entry_t;

typedef struct {
    uint32_t count;       /* live saves of all applications */
    uint32_t capacity;    /* bytes the live saves may take together */
    uint32_t used;        /* bytes they take, container headers included */
} prg32_save_usage_t;

/* Number of live saves and the bytes they use; an error when the store is
 * unavailable. */
int prg32_save_host_usage(prg32_save_usage_t *usage);

/* The live save number `index` (0 .. count - 1). The order is stable while no
 * save is written; PRG32_SAVE_ERR_NOT_FOUND past the end. */
int prg32_save_host_entry(uint32_t index, prg32_save_entry_t *entry);

/* Copy up to `capacity` bytes of the save's `.prg32sav` container, from
 * `offset`, into buffer; fill `entry` (the container is
 * PRG32_SAVE_HEADER_SIZE + entry->size bytes). Returns the bytes copied,
 * or an error. */
int prg32_save_host_export(const char *app_id, uint32_t slot, uint32_t offset,
                           void *buffer, uint32_t capacity, prg32_save_entry_t *entry);

/* Check that the first `size` bytes of a container are a well-formed header,
 * leaving the CRC and the payload aside: NULL, or the reason it is refused.
 * `size` must be at least PRG32_SAVE_HEADER_SIZE. */
const char *prg32_save_host_check_header(const void *container, uint32_t size);

/* Store a whole `.prg32sav` container, validated as untrusted input. The save
 * keeps its application, slot, schema, timestamp, and payload; the console
 * gives it the next sequence number. On PRG32_SAVE_ERR_INVALID, *reason (if
 * not NULL) says why. Fills `stored` on success (may be NULL). */
int prg32_save_host_import(const void *container, uint32_t size,
                           prg32_save_entry_t *stored, const char **reason);

/* Delete the save of (app_id, slot). Returns 1 when a save was deleted, 0
 * when there was none, or an error. */
int prg32_save_host_delete(const char *app_id, uint32_t slot);
