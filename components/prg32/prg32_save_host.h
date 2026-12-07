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

/* The store's state and what its flash work cost since boot (Phase F
 * increment 3, docs/software/save_abi.md#store-counters). Times are
 * microseconds of prg32_port_time_us(), measured around the flash calls with
 * the store locked; they include any time other tasks ran meanwhile. */
typedef struct {
    uint32_t bank;            /* active bank, 0 or 1 */
    uint32_t generation;      /* of the active bank; +1 at every compaction */
    uint32_t bank_size;       /* bytes in one bank, its header included */
    uint32_t bank_end;        /* where the next container goes in the bank */
    uint32_t dirty;           /* 1: the next write compacts first */
    uint32_t mounts;          /* mounts since boot (0 or 1 unless one failed) */
    uint32_t mount_us;        /* the last mount: header reads and the scan */
    uint32_t formats;         /* first-use formats of bank 0 */
    uint32_t appends;         /* containers committed (writes, deletes, imports) */
    uint32_t append_last_us;  /* programming one container, magic included */
    uint32_t append_max_us;
    uint32_t compactions;     /* compactions completed */
    uint32_t compact_last_us; /* erase, copy, and bank header of the last one */
    uint32_t compact_max_us;
    uint32_t erase_last_us;   /* erasing one bank (formats and compactions) */
    uint32_t erase_max_us;
    uint32_t copied_last;     /* bytes the last compaction copied */
    uint32_t failures;        /* flash operations that reported an error */
    uint32_t skipped;         /* writes and imports equal to the stored save,
                                 taken without a flash write (Phase F
                                 increment 11) */
    uint32_t busy;            /* cartridge writes refused with
                                 PRG32_SAVE_ERR_BUSY (Phase F increment 12) */
    uint32_t full_deletes;    /* deletes from a store with no room for a
                                 deletion record, done by a compaction
                                 that leaves the save out (Phase F
                                 increment 15) */
} prg32_save_stats_t;

/* Number of live saves and the bytes they use; an error when the store is
 * unavailable. */
int prg32_save_host_usage(prg32_save_usage_t *usage);

/* The store's counters (mounts the store first); an error when the store is
 * unavailable. */
int prg32_save_host_stats(prg32_save_stats_t *stats);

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
