/* Cartridge saves (ABI 1.9): one application's data per slot, kept in the save
 * region of prg32_storage.h. Format, limits, and guarantees are in
 * docs/software/save_abi.md; this file follows it section by section.
 *
 * The region is split into two banks. The active bank holds a 32-byte bank
 * header and then `.prg32sav` containers, appended in write order. The newest
 * container of an (application, slot) pair wins; a container with the deleted
 * flag removes the save. When the active bank is full, compaction copies the
 * newest container of every save into the other bank and makes it active.
 *
 * Commit rule: a container's magic is written last, and a bank's header is
 * written after its containers. A power loss therefore leaves every slot with
 * its old or its new save, never a mixture.
 *
 * A RAM index holds the newest container of every pair in the active bank,
 * so no call rescans the bank. It is rebuilt from flash when the store is
 * first used.
 *
 * The prg32_save_host_* calls at the end serve the device protocol: they name
 * the application instead of taking the running cartridge's, so a host can
 * export and import the saves of any application (prg32_save_host.h). */
#include "prg32.h"
#include "prg32_audio_output.h"
#include "prg32_port.h"
#include "prg32_save_host.h"
#include "prg32_storage.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "prg32_save";

/* ---- Container (docs/software/save_abi.md, "The .prg32sav Container") ---- */

#define SAVE_MAGIC "PRG32SAV"
#define SAVE_VERSION 1u
#define SAVE_FLAG_DELETED 1u

typedef struct __attribute__((packed)) {
    char magic[8];
    uint16_t version;
    uint16_t header_size;
    uint32_t length;
    uint32_t crc;        /* CRC-32 of bytes 20..111 and the payload */
    uint32_t flags;
    uint32_t slot;
    uint32_t schema;
    uint32_t sequence;
    uint32_t timestamp;
    uint8_t reserved[8];
    char app_id[PRG32_SAVE_APP_ID_SIZE];
} save_header_t;

_Static_assert(sizeof(save_header_t) == 112, "the .prg32sav header is 112 bytes");

#define SAVE_CRC_START 20u

/* ---- Banks (docs/software/save_abi.md, "On Flash") ---- */

#define BANK_MAGIC "PSAVBANK"

typedef struct __attribute__((packed)) {
    char magic[8];
    uint32_t generation;     /* the valid bank with the larger one is active */
    uint32_t sequence_base;  /* no container in this bank is below it */
    uint8_t reserved[12];
    uint32_t crc;            /* CRC-32 of bytes 8..27 */
} bank_header_t;

_Static_assert(sizeof(bank_header_t) == 32, "the bank header is 32 bytes");

/* Containers start after the bank header and are padded to 4 bytes. */
#define BANK_FIRST_CONTAINER ((uint32_t)sizeof(bank_header_t))

/* Saves on one console, all applications together: the size of the index. */
#define SAVE_INDEX_SIZE 64u
/* During a compaction the store lets the audio output fill its queue again
 * (prg32_audio_wait_output_full) after each sector it erases and after each
 * SAVE_AUDIO_WORK_BYTES it copies, waiting at most SAVE_AUDIO_WAIT_MS each
 * time (Phase F increment 8, docs/software/save_abi.md#audio-during-a-compaction). */
#define SAVE_AUDIO_WAIT_MS 100u
#define SAVE_AUDIO_WORK_BYTES 4096u

typedef struct {
    uint32_t app_hash;   /* FNV-1a of the application identity */
    uint32_t offset;     /* of the newest container, in the active bank */
    uint32_t sequence;
    uint32_t stored;     /* container size on flash, padding included */
    uint32_t length;     /* payload bytes */
    uint8_t slot;
    uint8_t deleted;
    uint8_t written;     /* 1: written_ms holds the slot's last changed
                            cartridge write since boot */
    uint32_t written_ms; /* prg32_port_time_us() / 1000 at that write */
} save_entry_t;

static SemaphoreHandle_t g_lock;
static bool g_mounted;
static uint32_t g_bank_size;      /* 0 when the target has no save region */
static uint8_t g_active;          /* 0 or 1 */
static uint32_t g_generation;
static uint32_t g_end;            /* where the next container goes */
static bool g_dirty;              /* bytes after g_end are not erased */
static uint32_t g_next_sequence;
static save_entry_t g_index[SAVE_INDEX_SIZE];
static uint32_t g_index_count;

/* The shortest time between two changed cartridge writes of one slot
 * (Phase F increment 12, docs/software/save_abi.md#flash-wear). A variable
 * so that the golden harness can run its older traces without the limit. */
static uint32_t g_min_interval_ms = PRG32_SAVE_MIN_INTERVAL_MS;

/* Counters for hosts (prg32_save_host_stats); they never change behaviour. */
static prg32_save_stats_t g_stats;

/* Bounce buffer: cartridge memory is copied through internal RAM, so the
 * flash driver never reads from or writes to the execution window. */
static uint8_t g_chunk[256];

/* ---- Small helpers ---- */

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    /* The cartridge payload CRC (prg32_cart.c): IEEE 802.3, as zlib.crc32. */
    crc = ~crc;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xedb88320u & mask);
        }
    }
    return ~crc;
}

static uint32_t fnv1a(const char *text) {
    uint32_t hash = 2166136261u;
    for (; *text; ++text) {
        hash = (hash ^ (uint8_t)*text) * 16777619u;
    }
    return hash;
}

static uint32_t stored_size(uint32_t length) {
    return ((uint32_t)sizeof(save_header_t) + length + 3u) & ~3u;
}

static uint32_t bank_base(uint8_t bank) {
    return (uint32_t)bank * g_bank_size;
}

static int region_read(uint32_t offset, void *dst, size_t len) {
    if (prg32_storage_saves_read(offset, dst, len) != 0) {
        g_stats.failures++;
        return -1;
    }
    return 0;
}

static int region_write(uint32_t offset, const void *src, size_t len) {
    if (prg32_storage_saves_write(offset, src, len) != 0) {
        g_stats.failures++;
        return -1;
    }
    return 0;
}

/* Microseconds since `start`, kept in 32 bits (71 minutes). */
static uint32_t elapsed_us(uint64_t start) {
    uint64_t us = prg32_port_time_us() - start;
    return us > UINT32_MAX ? UINT32_MAX : (uint32_t)us;
}

static void note_time(uint32_t us, uint32_t *last, uint32_t *max) {
    *last = us;
    if (us > *max) {
        *max = us;
    }
}

static int lock_saves(void) {
    if (!g_lock) {
        return -1;
    }
    return xSemaphoreTake(g_lock, portMAX_DELAY) == pdTRUE ? 0 : -1;
}

static void unlock_saves(void) {
    xSemaphoreGive(g_lock);
}

/* CRC of a container at offset (absolute), payload read from flash. */
static int container_crc(uint32_t offset, const save_header_t *h, uint32_t *crc) {
    uint32_t value = crc32_update(0, (const uint8_t *)h + SAVE_CRC_START,
                                  sizeof(*h) - SAVE_CRC_START);
    uint32_t done = 0;
    while (done < h->length) {
        uint32_t n = h->length - done;
        if (n > sizeof(g_chunk)) {
            n = sizeof(g_chunk);
        }
        if (region_read(offset + (uint32_t)sizeof(*h) + done, g_chunk, n) != 0) {
            return -1;
        }
        value = crc32_update(value, g_chunk, n);
        done += n;
    }
    *crc = value;
    return 0;
}

static bool header_is_erased(const save_header_t *h) {
    const uint8_t *bytes = (const uint8_t *)h;
    for (size_t i = 0; i < sizeof(*h); ++i) {
        if (bytes[i] != 0xffu) {
            return false;
        }
    }
    return true;
}

static bool header_is_well_formed(const save_header_t *h, uint32_t offset_in_bank) {
    return h->version == SAVE_VERSION &&
           h->header_size == sizeof(save_header_t) &&
           h->length <= PRG32_SAVE_MAX_SIZE &&
           h->slot < PRG32_SAVE_SLOT_COUNT &&
           memchr(h->app_id, '\0', sizeof(h->app_id)) != NULL &&
           stored_size(h->length) <= g_bank_size - offset_in_bank;
}

static bool bank_header_valid(const bank_header_t *b) {
    return memcmp(b->magic, BANK_MAGIC, sizeof(b->magic)) == 0 &&
           b->crc == crc32_update(0, (const uint8_t *)b + 8, sizeof(*b) - 12);
}

/* ---- Index ---- */

/* The entry of (app, slot), or NULL. Hash matches are confirmed by reading
 * the identity from the entry's container. */
static save_entry_t *find_entry(const char *app_id, uint32_t app_hash, uint32_t slot) {
    for (uint32_t i = 0; i < g_index_count; ++i) {
        save_entry_t *e = &g_index[i];
        if (e->app_hash != app_hash || e->slot != slot) {
            continue;
        }
        save_header_t h;
        if (region_read(bank_base(g_active) + e->offset, &h, sizeof(h)) == 0 &&
            strncmp(h.app_id, app_id, sizeof(h.app_id)) == 0) {
            return e;
        }
    }
    return NULL;
}

/* Bytes stored by live saves, of one application (app_id) or of all (NULL). */
static uint32_t live_bytes(const char *app_id, uint32_t app_hash) {
    uint32_t total = 0;
    for (uint32_t i = 0; i < g_index_count; ++i) {
        const save_entry_t *e = &g_index[i];
        if (e->deleted) {
            continue;
        }
        if (app_id) {
            save_header_t h;
            if (e->app_hash != app_hash ||
                region_read(bank_base(g_active) + e->offset, &h, sizeof(h)) != 0 ||
                strncmp(h.app_id, app_id, sizeof(h.app_id)) != 0) {
                continue;
            }
        }
        total += e->stored;
    }
    return total;
}

/* Record the container at offset_in_bank in the index. Returns -1 when the
 * index is full. */
static int index_container(const save_header_t *h, uint32_t offset_in_bank) {
    uint32_t app_hash = fnv1a(h->app_id);
    save_entry_t *e = find_entry(h->app_id, app_hash, h->slot);
    if (!e) {
        if (g_index_count >= SAVE_INDEX_SIZE) {
            return -1;
        }
        e = &g_index[g_index_count++];
        memset(e, 0, sizeof(*e));   /* no write time yet */
    } else if (e->sequence > h->sequence) {
        return 0;
    }
    e->app_hash = app_hash;
    e->offset = offset_in_bank;
    e->sequence = h->sequence;
    e->stored = stored_size(h->length);
    e->length = h->length;
    e->slot = (uint8_t)h->slot;
    e->deleted = (h->flags & SAVE_FLAG_DELETED) != 0u;
    return 0;
}

/* ---- Mount ---- */

/* One erase unit (a 4 KiB sector) per call (Phase F increment 4). Given the
 * whole bank, the flash driver erases it in 64 KiB blocks; the flash is busy
 * about 90 ms for each, and while it is, nothing that runs from flash runs on
 * either core: on the ESP32-C6 the audio task missed its DMA queue (23 ms)
 * four times per compaction and the output played old sound for about 65 ms
 * each time (docs/software/save_abi.md#audio-during-a-compaction). Between
 * two sector erases the store waits one tick (10 ms), so that the audio task
 * refills its queue: on one core it would preempt the saving task anyway, but
 * on the ESP32-P4 it runs on the other core, and back-to-back erases left it
 * a few hundred microseconds, so two erases added up (about 78 ms). A sector
 * erase must still fit in the queue: the ESP32-P4's takes about 45 ms, so its
 * profile deepens the queue (CONFIG_PRG32_AUDIO_QUEUE_MIN_MS,
 * components/prg32_audio). */
static int erase_bank(uint8_t bank) {
    uint64_t start = prg32_port_time_us();
    size_t unit = prg32_storage_saves_erase_unit();
    if (unit == 0 || g_bank_size % unit != 0) {
        unit = g_bank_size;
    }
    for (size_t offset = 0; offset < g_bank_size; offset += unit) {
        if (prg32_storage_saves_erase(bank_base(bank) + offset, unit) != 0) {
            g_stats.failures++;
            return -1;
        }
        if (offset + unit < g_bank_size) {
            /* The erase stopped the audio task on every core; let it fill its
             * I2S DMA queue again before the next sector stops it once more
             * (Phase F increment 8; increment 5 slept one tick here, which
             * left the ESP32-P4's queue short when every voice was busy).
             * Bounded, so that saving never waits on the audio for long; it
             * returns at once when no I2S output runs. */
            prg32_audio_wait_output_full(SAVE_AUDIO_WAIT_MS);
        }
    }
    note_time(elapsed_us(start), &g_stats.erase_last_us, &g_stats.erase_max_us);
    return 0;
}

static int write_bank_header(uint8_t bank, uint32_t generation, uint32_t sequence_base) {
    bank_header_t b;
    memset(&b, 0, sizeof(b));
    memcpy(b.magic, BANK_MAGIC, sizeof(b.magic));
    b.generation = generation;
    b.sequence_base = sequence_base;
    b.crc = crc32_update(0, (const uint8_t *)&b + 8, sizeof(b) - 12);
    /* Magic last: a bank without it is not valid. */
    if (region_write(bank_base(bank) + 8, (const uint8_t *)&b + 8, sizeof(b) - 8) != 0) {
        return -1;
    }
    return region_write(bank_base(bank), b.magic, sizeof(b.magic));
}

/* Scan the active bank: fill the index, find g_end and g_next_sequence. */
static void scan_active_bank(uint32_t sequence_base) {
    g_index_count = 0;
    g_next_sequence = sequence_base;
    g_dirty = false;
    uint32_t pos = BANK_FIRST_CONTAINER;
    while (pos + sizeof(save_header_t) <= g_bank_size) {
        save_header_t h;
        uint32_t at = bank_base(g_active) + pos;
        if (region_read(at, &h, sizeof(h)) != 0) {
            g_dirty = true;
            break;
        }
        if (memcmp(h.magic, SAVE_MAGIC, sizeof(h.magic)) != 0) {
            /* Erased: the end. Anything else: a write that never committed;
             * its length cannot be trusted, so the rest of the bank is left
             * to the next compaction. */
            g_dirty = !header_is_erased(&h);
            break;
        }
        if (!header_is_well_formed(&h, pos)) {
            g_dirty = true;
            break;
        }
        uint32_t crc = 0;
        if (container_crc(at, &h, &crc) == 0 && crc == h.crc) {
            if (index_container(&h, pos) != 0) {
                ESP_LOGW(TAG, "save index full at bank offset %lu", (unsigned long)pos);
            }
        } else {
            ESP_LOGW(TAG, "damaged save skipped at bank offset %lu", (unsigned long)pos);
        }
        if (h.sequence >= g_next_sequence) {
            g_next_sequence = h.sequence + 1u;
        }
        pos += stored_size(h.length);
    }
    g_end = pos;
}

static int mount_locked(void) {
    if (g_mounted) {
        return g_bank_size ? 0 : -1;
    }
    size_t region = prg32_storage_saves_size();
    size_t unit = prg32_storage_saves_erase_unit();
    g_bank_size = 0;
    if (region == 0 || unit == 0 || (region / 2u) % unit != 0 ||
        region / 2u < BANK_FIRST_CONTAINER + sizeof(save_header_t)) {
        ESP_LOGW(TAG, "no save region");
        g_mounted = true;
        return -1;
    }
    g_bank_size = (uint32_t)(region / 2u);
    uint64_t start = prg32_port_time_us();

    bank_header_t banks[2];
    bool valid[2];
    for (uint8_t b = 0; b < 2; ++b) {
        valid[b] = region_read(bank_base(b), &banks[b], sizeof(banks[b])) == 0 &&
                   bank_header_valid(&banks[b]);
    }
    if (!valid[0] && !valid[1]) {
        /* First use, or both banks damaged: start an empty store in bank 0. */
        if (erase_bank(0) != 0 || write_bank_header(0, 1, 1) != 0) {
            ESP_LOGE(TAG, "failed to format the save region");
            g_bank_size = 0;
            return -1;   /* not mounted: the next call tries again */
        }
        g_stats.formats++;
        valid[0] = true;
        memset(&banks[0], 0, sizeof(banks[0]));
        banks[0].generation = 1;
        banks[0].sequence_base = 1;
    }
    g_active = (valid[1] && (!valid[0] || banks[1].generation > banks[0].generation)) ? 1 : 0;
    g_generation = banks[g_active].generation;
    scan_active_bank(banks[g_active].sequence_base);
    g_mounted = true;
    g_stats.mounts++;
    g_stats.mount_us = elapsed_us(start);
    ESP_LOGI(TAG, "saves: bank %u, generation %lu, %lu saves, %lu bytes used%s",
             (unsigned)g_active, (unsigned long)g_generation,
             (unsigned long)g_index_count, (unsigned long)g_end,
             g_dirty ? ", compaction pending" : "");
    return 0;
}

/* ---- Compaction ---- */

/* Bytes copied since the store last let the audio output refill (compaction). */
static uint32_t g_copied_since_wait;

static int copy_container(uint32_t from, uint32_t to, uint32_t size) {
    for (uint32_t done = 0; done < size; done += sizeof(g_chunk)) {
        uint32_t n = size - done < sizeof(g_chunk) ? size - done : sizeof(g_chunk);
        if (region_read(from + done, g_chunk, n) != 0 ||
            region_write(to + done, g_chunk, n) != 0) {
            return -1;
        }
        /* Each page programmed stops the audio task too: 99 KiB copied back
         * to back emptied the ESP32-P4's queue with every voice busy. */
        g_copied_since_wait += n;
        if (g_copied_since_wait >= SAVE_AUDIO_WORK_BYTES) {
            g_copied_since_wait = 0;
            prg32_audio_wait_output_full(SAVE_AUDIO_WAIT_MS);
        }
    }
    return 0;
}

/* Copy every live save into the other bank, oldest first, and make it the
 * active bank. On failure the active bank is unchanged.
 *
 * Only the 256-byte order table is on the stack: the device protocol task
 * also compacts (save import), and its stack is small. */
static int compact_locked(void) {
    uint8_t target = (uint8_t)(1u - g_active);
    ESP_LOGI(TAG, "compacting saves into bank %u", (unsigned)target);
    uint64_t start = prg32_port_time_us();
    if (erase_bank(target) != 0) {
        g_dirty = true;   /* the active bank is untouched; retry later */
        return -1;
    }
    /* Entries in container order keep sequences ascending in the new bank. */
    uint32_t order[SAVE_INDEX_SIZE];
    g_copied_since_wait = 0;
    uint32_t live = 0;
    for (uint32_t i = 0; i < g_index_count; ++i) {
        if (g_index[i].deleted) {
            continue;
        }
        uint32_t j = live++;
        while (j > 0 && g_index[order[j - 1]].offset > g_index[i].offset) {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = i;
    }
    uint32_t pos = BANK_FIRST_CONTAINER;
    for (uint32_t k = 0; k < live; ++k) {
        const save_entry_t *e = &g_index[order[k]];
        if (copy_container(bank_base(g_active) + e->offset,
                           bank_base(target) + pos, e->stored) != 0) {
            return -1;
        }
        pos += e->stored;
    }
    if (write_bank_header(target, g_generation + 1u, g_next_sequence) != 0) {
        return -1;
    }
    /* The new bank is active from here on. Its containers were laid out in
     * `order`, so walking it again gives each entry its new offset. */
    uint32_t at = BANK_FIRST_CONTAINER;
    for (uint32_t k = 0; k < live; ++k) {
        save_entry_t *e = &g_index[order[k]];
        e->offset = at;
        at += e->stored;
    }
    /* Drop the deleted entries; the order of the rest does not matter. */
    uint32_t kept = 0;
    for (uint32_t i = 0; i < g_index_count; ++i) {
        if (!g_index[i].deleted) {
            g_index[kept++] = g_index[i];
        }
    }
    g_index_count = kept;
    g_active = target;
    g_generation++;
    g_end = pos;
    g_dirty = false;
    g_stats.compactions++;
    g_stats.copied_last = pos - BANK_FIRST_CONTAINER;
    note_time(elapsed_us(start), &g_stats.compact_last_us, &g_stats.compact_max_us);
    ESP_LOGI(TAG, "compacted %lu bytes in %lu us (erase %lu us)",
             (unsigned long)g_stats.copied_last, (unsigned long)g_stats.compact_last_us,
             (unsigned long)g_stats.erase_last_us);
    return 0;
}

/* ---- Appending one container ---- */

/* Append a container and index it. The caller checked the room. data may be
 * NULL when length is 0. */
static int append_locked(const char *app_id, uint32_t slot, uint32_t schema,
                         uint32_t timestamp, uint32_t flags,
                         const uint8_t *data, uint32_t length) {
    save_header_t h;
    memset(&h, 0, sizeof(h));
    memcpy(h.magic, SAVE_MAGIC, sizeof(h.magic));
    h.version = SAVE_VERSION;
    h.header_size = sizeof(h);
    h.length = length;
    h.flags = flags;
    h.slot = slot;
    h.schema = schema;
    h.sequence = g_next_sequence;
    h.timestamp = timestamp;
    strncpy(h.app_id, app_id, sizeof(h.app_id) - 1u);

    uint32_t crc = crc32_update(0, (const uint8_t *)&h + SAVE_CRC_START,
                                sizeof(h) - SAVE_CRC_START);
    for (uint32_t done = 0; done < length; done += sizeof(g_chunk)) {
        uint32_t n = length - done < sizeof(g_chunk) ? length - done : sizeof(g_chunk);
        memcpy(g_chunk, data + done, n);
        crc = crc32_update(crc, g_chunk, n);
    }
    h.crc = crc;

    uint32_t at = bank_base(g_active) + g_end;
    uint64_t start = prg32_port_time_us();
    /* From the first byte written on, the space is used whatever happens. */
    g_dirty = true;
    if (region_write(at + sizeof(h.magic), (const uint8_t *)&h + sizeof(h.magic),
                     sizeof(h) - sizeof(h.magic)) != 0) {
        return -1;
    }
    for (uint32_t done = 0; done < length; done += sizeof(g_chunk)) {
        uint32_t n = length - done < sizeof(g_chunk) ? length - done : sizeof(g_chunk);
        memcpy(g_chunk, data + done, n);
        if (region_write(at + (uint32_t)sizeof(h) + done, g_chunk, n) != 0) {
            return -1;
        }
    }
    /* The commit. */
    if (region_write(at, h.magic, sizeof(h.magic)) != 0) {
        return -1;
    }
    g_dirty = false;
    g_stats.appends++;
    note_time(elapsed_us(start), &g_stats.append_last_us, &g_stats.append_max_us);
    uint32_t offset = g_end;
    g_end += stored_size(length);
    g_next_sequence++;
    return index_container(&h, offset);
}

/* Make room for a container of `length` payload bytes for (app, slot), then
 * append it. `replaced` is the entry it supersedes, or NULL. */
static int write_container_locked(const char *app_id, uint32_t app_hash, uint32_t slot,
                                  uint32_t schema, uint32_t timestamp, uint32_t flags,
                                  const uint8_t *data, uint32_t length) {
    uint32_t need = stored_size(length);
    bool new_entry = find_entry(app_id, app_hash, slot) == NULL;
    bool fits = !g_dirty && need <= g_bank_size - g_end &&
                (!new_entry || g_index_count < SAVE_INDEX_SIZE);
    if (!fits) {
        /* Compaction keeps the live saves only. If even that leaves no room,
         * refuse now: erasing a bank for nothing wears the flash. */
        uint32_t live_count = 0;
        for (uint32_t i = 0; i < g_index_count; ++i) {
            live_count += g_index[i].deleted ? 0u : 1u;
        }
        if (need > g_bank_size - BANK_FIRST_CONTAINER - live_bytes(NULL, 0) ||
            (new_entry && live_count >= SAVE_INDEX_SIZE)) {
            return PRG32_SAVE_ERR_FULL;
        }
        if (compact_locked() != 0) {
            return PRG32_SAVE_ERR_IO;
        }
        new_entry = find_entry(app_id, app_hash, slot) == NULL;
        if (need > g_bank_size - g_end ||
            (new_entry && g_index_count >= SAVE_INDEX_SIZE)) {
            return PRG32_SAVE_ERR_FULL;
        }
    }
    return append_locked(app_id, slot, schema, timestamp, flags, data, length) == 0
               ? 0 : PRG32_SAVE_ERR_IO;
}

/* Delete the live save (app, slot) `old`: append a deletion record, the
 * usual commit. A store full to within one record (112 bytes) has no room
 * for it even after a compaction, which would leave every save undeletable
 * for good (Phase F increment 15, docs/software/save_abi.md#a-full-store).
 * The save is then left out of a compaction instead: the new bank holds every
 * other live save and becomes active only when its header is written, so a
 * power loss leaves the save there or gone, never half. compact_locked()
 * fails only before that header, with the index unchanged, so the entry is
 * marked live again. */
static int delete_live_locked(const char *app_id, uint32_t app_hash, uint32_t slot,
                              save_entry_t *old) {
    int rc = write_container_locked(app_id, app_hash, slot, 0, 0, SAVE_FLAG_DELETED, NULL, 0);
    if (rc != PRG32_SAVE_ERR_FULL) {
        return rc;
    }
    old->deleted = true;
    if (compact_locked() != 0) {
        old->deleted = false;
        return PRG32_SAVE_ERR_IO;
    }
    g_stats.full_deletes++;
    return 0;
}

/* True when the live save `old` already holds this schema, timestamp and
 * payload: writing it again would program the same bytes under a new
 * sequence and bring the next compaction, which erases a bank, nearer
 * (Phase F increment 11, docs/software/save_abi.md#flash-wear). The payload
 * is read back from flash a chunk at a time and compared with the caller's
 * bytes; a read error counts as different, so the write goes ahead. */
static bool same_as_stored(const save_entry_t *old, uint32_t schema, uint32_t timestamp,
                           const uint8_t *data, uint32_t size) {
    if (!old || old->deleted || old->length != size) {
        return false;
    }
    uint32_t at = bank_base(g_active) + old->offset;
    save_header_t h;
    if (region_read(at, &h, sizeof(h)) != 0 || h.schema != schema || h.timestamp != timestamp) {
        return false;
    }
    for (uint32_t done = 0; done < size; done += sizeof(g_chunk)) {
        uint32_t n = size - done < sizeof(g_chunk) ? size - done : sizeof(g_chunk);
        if (region_read(at + (uint32_t)sizeof(h) + done, g_chunk, n) != 0 ||
            memcmp(g_chunk, data + done, n) != 0) {
            return false;
        }
    }
    return true;
}

/* Store a changed save for (app, slot) after the quota and room checks,
 * keeping the previous save until the new one is committed. */
static int store_changed_locked(const char *app_id, uint32_t app_hash, uint32_t slot,
                                uint32_t schema, uint32_t timestamp,
                                const uint8_t *data, uint32_t size) {
    const save_entry_t *old = find_entry(app_id, app_hash, slot);
    uint32_t old_stored = (old && !old->deleted) ? old->stored : 0;
    uint32_t need = stored_size(size);
    if (live_bytes(app_id, app_hash) - old_stored + need > PRG32_SAVE_APP_QUOTA) {
        return PRG32_SAVE_ERR_QUOTA;
    }
    if (live_bytes(NULL, 0) + need > g_bank_size - BANK_FIRST_CONTAINER) {
        /* The old save stays until the new one is committed, so both must fit. */
        return PRG32_SAVE_ERR_FULL;
    }
    return write_container_locked(app_id, app_hash, slot, schema, timestamp, 0,
                                  data, size);
}

/* Store a save for (app, slot): called with the store locked and mounted, by
 * a host import. A save equal to the stored one is already committed: it
 * returns 0 without a flash write. */
static int store_locked(const char *app_id, uint32_t app_hash, uint32_t slot,
                        uint32_t schema, uint32_t timestamp,
                        const uint8_t *data, uint32_t size) {
    const save_entry_t *old = find_entry(app_id, app_hash, slot);
    if (same_as_stored(old, schema, timestamp, data, size)) {
        g_stats.skipped++;
        return 0;
    }
    return store_changed_locked(app_id, app_hash, slot, schema, timestamp, data, size);
}

static uint32_t now_ms(void) {
    return (uint32_t)(prg32_port_time_us() / 1000u);
}

/* A cartridge's write: as an import, and a changed write less than
 * g_min_interval_ms after the slot's last changed write is refused with
 * PRG32_SAVE_ERR_BUSY before any flash work (Phase F increment 12). The time
 * is kept in RAM, so the first write after a boot is never refused; it is
 * kept across a delete of the slot and a compaction. Host imports are not
 * limited: they come from a person or a test, not from a game loop. */
static int cartridge_write_locked(const char *app_id, uint32_t app_hash, uint32_t slot,
                                  uint32_t schema, const uint8_t *data, uint32_t size) {
    const save_entry_t *old = find_entry(app_id, app_hash, slot);
    /* The firmware keeps no wall-clock time yet: timestamp 0. */
    if (same_as_stored(old, schema, 0, data, size)) {
        g_stats.skipped++;
        return 0;
    }
    uint32_t now = now_ms();
    if (old && old->written && now - old->written_ms < g_min_interval_ms) {
        g_stats.busy++;
        return PRG32_SAVE_ERR_BUSY;
    }
    int rc = store_changed_locked(app_id, app_hash, slot, schema, 0, data, size);
    if (rc == 0) {
        save_entry_t *e = find_entry(app_id, app_hash, slot);
        if (e) {
            e->written = 1u;
            e->written_ms = now;
        }
    }
    return rc;
}

/* ---- Calls ---- */

void prg32_save_init(void) {
    if (!g_lock) {
        g_lock = xSemaphoreCreateMutex();
    }
}

/* Lock the store, mount it, and read the running application's identity. */
static int begin_call(char *app_id, uint32_t *app_hash) {
    if (prg32_cart_app_id(app_id, PRG32_SAVE_APP_ID_SIZE) != 0) {
        return PRG32_SAVE_ERR_UNAVAILABLE;
    }
    if (lock_saves() != 0) {
        return PRG32_SAVE_ERR_UNAVAILABLE;
    }
    if (mount_locked() != 0) {
        unlock_saves();
        return PRG32_SAVE_ERR_UNAVAILABLE;
    }
    *app_hash = fnv1a(app_id);
    return 0;
}

static bool range_ok(const void *ptr, uint32_t size) {
    if (size == 0) {
        return true;
    }
    return ptr != NULL && (uintptr_t)ptr + size - 1u >= (uintptr_t)ptr;
}

int prg32_save_write(uint32_t slot, uint32_t schema, const void *data, uint32_t size) {
    if (slot >= PRG32_SAVE_SLOT_COUNT || size > PRG32_SAVE_MAX_SIZE || !range_ok(data, size)) {
        return PRG32_SAVE_ERR_INVALID;
    }
    char app_id[PRG32_SAVE_APP_ID_SIZE];
    uint32_t app_hash = 0;
    int rc = begin_call(app_id, &app_hash);
    if (rc != 0) {
        return rc;
    }
    rc = cartridge_write_locked(app_id, app_hash, slot, schema, (const uint8_t *)data, size);
    unlock_saves();
    return rc;
}

int prg32_save_delete(uint32_t slot) {
    if (slot >= PRG32_SAVE_SLOT_COUNT) {
        return PRG32_SAVE_ERR_INVALID;
    }
    char app_id[PRG32_SAVE_APP_ID_SIZE];
    uint32_t app_hash = 0;
    int rc = begin_call(app_id, &app_hash);
    if (rc != 0) {
        return rc;
    }
    save_entry_t *old = find_entry(app_id, app_hash, slot);
    if (old && !old->deleted) {
        rc = delete_live_locked(app_id, app_hash, slot, old);
    }
    unlock_saves();
    return rc;
}

/* The live entry of the running application's slot, or an error. Called
 * with the store locked. */
static int live_entry(const char *app_id, uint32_t app_hash, uint32_t slot,
                      const save_entry_t **entry) {
    const save_entry_t *e = find_entry(app_id, app_hash, slot);
    if (!e || e->deleted) {
        return PRG32_SAVE_ERR_NOT_FOUND;
    }
    *entry = e;
    return 0;
}

int prg32_save_read(uint32_t slot, void *buffer, uint32_t capacity) {
    if (slot >= PRG32_SAVE_SLOT_COUNT || !range_ok(buffer, capacity)) {
        return PRG32_SAVE_ERR_INVALID;
    }
    char app_id[PRG32_SAVE_APP_ID_SIZE];
    uint32_t app_hash = 0;
    int rc = begin_call(app_id, &app_hash);
    if (rc != 0) {
        return rc;
    }
    const save_entry_t *e = NULL;
    rc = live_entry(app_id, app_hash, slot, &e);
    if (rc == 0 && e->length > capacity) {
        rc = PRG32_SAVE_ERR_TOO_SMALL;   /* nothing is copied */
    }
    if (rc == 0) {
        uint32_t at = bank_base(g_active) + e->offset + (uint32_t)sizeof(save_header_t);
        uint8_t *out = (uint8_t *)buffer;
        for (uint32_t done = 0; done < e->length && rc == 0; done += sizeof(g_chunk)) {
            uint32_t n = e->length - done < sizeof(g_chunk) ? e->length - done : sizeof(g_chunk);
            if (region_read(at + done, g_chunk, n) != 0) {
                rc = PRG32_SAVE_ERR_IO;
            } else {
                memcpy(out + done, g_chunk, n);
            }
        }
        if (rc == 0) {
            rc = (int)e->length;
        }
    }
    unlock_saves();
    return rc;
}

int prg32_save_exists(uint32_t slot) {
    if (slot >= PRG32_SAVE_SLOT_COUNT) {
        return PRG32_SAVE_ERR_INVALID;
    }
    char app_id[PRG32_SAVE_APP_ID_SIZE];
    uint32_t app_hash = 0;
    int rc = begin_call(app_id, &app_hash);
    if (rc != 0) {
        return rc;
    }
    const save_entry_t *e = NULL;
    rc = live_entry(app_id, app_hash, slot, &e) == 0 ? 1 : 0;
    unlock_saves();
    return rc;
}

int prg32_save_size(uint32_t slot) {
    if (slot >= PRG32_SAVE_SLOT_COUNT) {
        return PRG32_SAVE_ERR_INVALID;
    }
    char app_id[PRG32_SAVE_APP_ID_SIZE];
    uint32_t app_hash = 0;
    int rc = begin_call(app_id, &app_hash);
    if (rc != 0) {
        return rc;
    }
    const save_entry_t *e = NULL;
    rc = live_entry(app_id, app_hash, slot, &e);
    if (rc == 0) {
        rc = (int)e->length;
    }
    unlock_saves();
    return rc;
}

int prg32_save_info(uint32_t slot, prg32_save_info_t *info) {
    if (slot >= PRG32_SAVE_SLOT_COUNT || !info) {
        return PRG32_SAVE_ERR_INVALID;
    }
    char app_id[PRG32_SAVE_APP_ID_SIZE];
    uint32_t app_hash = 0;
    int rc = begin_call(app_id, &app_hash);
    if (rc != 0) {
        return rc;
    }
    const save_entry_t *e = NULL;
    save_header_t h;
    rc = live_entry(app_id, app_hash, slot, &e);
    if (rc == 0 && region_read(bank_base(g_active) + e->offset, &h, sizeof(h)) != 0) {
        rc = PRG32_SAVE_ERR_IO;
    }
    if (rc == 0) {
        prg32_save_info_t out = {
            .size = h.length,
            .schema = h.schema,
            .sequence = h.sequence,
            .timestamp = h.timestamp,
        };
        memcpy(info, &out, sizeof(out));
    }
    unlock_saves();
    return rc;
}

int prg32_save_caps(prg32_save_caps_t *caps) {
    if (!caps) {
        return PRG32_SAVE_ERR_INVALID;
    }
    char app_id[PRG32_SAVE_APP_ID_SIZE];
    uint32_t app_hash = 0;
    int rc = begin_call(app_id, &app_hash);
    if (rc != 0) {
        return rc;
    }
    uint32_t capacity = g_bank_size - BANK_FIRST_CONTAINER;
    uint32_t used = live_bytes(NULL, 0);
    prg32_save_caps_t out = {
        .slot_count = PRG32_SAVE_SLOT_COUNT,
        .max_size = PRG32_SAVE_MAX_SIZE,
        .app_quota = PRG32_SAVE_APP_QUOTA,
        .app_used = live_bytes(app_id, app_hash),
        .free_bytes = used < capacity ? capacity - used : 0,
    };
    memcpy(caps, &out, sizeof(out));
    unlock_saves();
    return 0;
}

/* ---- Host transfers (prg32_save_host.h) ---- */

_Static_assert(sizeof(save_header_t) == PRG32_SAVE_HEADER_SIZE,
               "prg32_save_host.h names the container header size");

/* Lock and mount the store without a running cartridge. */
static int begin_host_call(void) {
    if (lock_saves() != 0) {
        return PRG32_SAVE_ERR_UNAVAILABLE;
    }
    if (mount_locked() != 0) {
        unlock_saves();
        return PRG32_SAVE_ERR_UNAVAILABLE;
    }
    return 0;
}

/* 1 to 63 printable ASCII bytes: the identity rule of the container. */
static bool app_id_valid(const char *app_id) {
    if (!app_id || !app_id[0]) {
        return false;
    }
    size_t n = 0;
    for (; app_id[n]; ++n) {
        uint8_t ch = (uint8_t)app_id[n];
        if (n + 1u >= PRG32_SAVE_APP_ID_SIZE || ch < 0x20u || ch > 0x7eu) {
            return false;
        }
    }
    return true;
}

static void entry_from_header(const save_header_t *h, prg32_save_entry_t *entry) {
    memset(entry, 0, sizeof(*entry));
    memcpy(entry->app_id, h->app_id, sizeof(entry->app_id));
    entry->app_id[sizeof(entry->app_id) - 1u] = '\0';
    entry->slot = h->slot;
    entry->size = h->length;
    entry->schema = h->schema;
    entry->sequence = h->sequence;
    entry->timestamp = h->timestamp;
}

int prg32_save_host_usage(prg32_save_usage_t *usage) {
    if (!usage) {
        return PRG32_SAVE_ERR_INVALID;
    }
    int rc = begin_host_call();
    if (rc != 0) {
        return rc;
    }
    uint32_t count = 0;
    for (uint32_t i = 0; i < g_index_count; ++i) {
        count += g_index[i].deleted ? 0u : 1u;
    }
    prg32_save_usage_t out = {
        .count = count,
        .capacity = g_bank_size - BANK_FIRST_CONTAINER,
        .used = live_bytes(NULL, 0),
    };
    *usage = out;
    unlock_saves();
    return 0;
}

int prg32_save_host_stats(prg32_save_stats_t *stats) {
    if (!stats) {
        return PRG32_SAVE_ERR_INVALID;
    }
    int rc = begin_host_call();
    if (rc != 0) {
        return rc;
    }
    prg32_save_stats_t out = g_stats;
    out.bank = g_active;
    out.generation = g_generation;
    out.bank_size = g_bank_size;
    out.bank_end = g_end;
    out.dirty = g_dirty ? 1u : 0u;
    *stats = out;
    unlock_saves();
    return 0;
}

int prg32_save_host_entry(uint32_t index, prg32_save_entry_t *entry) {
    if (!entry) {
        return PRG32_SAVE_ERR_INVALID;
    }
    int rc = begin_host_call();
    if (rc != 0) {
        return rc;
    }
    rc = PRG32_SAVE_ERR_NOT_FOUND;
    uint32_t seen = 0;
    for (uint32_t i = 0; i < g_index_count; ++i) {
        if (g_index[i].deleted) {
            continue;
        }
        if (seen++ != index) {
            continue;
        }
        save_header_t h;
        if (region_read(bank_base(g_active) + g_index[i].offset, &h, sizeof(h)) != 0) {
            rc = PRG32_SAVE_ERR_IO;
        } else {
            entry_from_header(&h, entry);
            rc = 0;
        }
        break;
    }
    unlock_saves();
    return rc;
}

int prg32_save_host_export(const char *app_id, uint32_t slot, uint32_t offset,
                           void *buffer, uint32_t capacity, prg32_save_entry_t *entry) {
    if (!app_id_valid(app_id) || slot >= PRG32_SAVE_SLOT_COUNT || !entry ||
        (capacity > 0 && !buffer)) {
        return PRG32_SAVE_ERR_INVALID;
    }
    int rc = begin_host_call();
    if (rc != 0) {
        return rc;
    }
    const save_entry_t *e = NULL;
    save_header_t h;
    rc = live_entry(app_id, fnv1a(app_id), slot, &e);
    uint32_t at = 0;
    if (rc == 0) {
        at = bank_base(g_active) + e->offset;
        if (region_read(at, &h, sizeof(h)) != 0) {
            rc = PRG32_SAVE_ERR_IO;
        }
    }
    if (rc == 0) {
        entry_from_header(&h, entry);
        uint32_t total = (uint32_t)sizeof(h) + h.length;
        if (offset > total) {
            rc = PRG32_SAVE_ERR_INVALID;
        } else {
            uint32_t n = total - offset < capacity ? total - offset : capacity;
            /* The stored container is the exported file: a live save has no
             * flags, so the bytes are copied unchanged. */
            if (n > 0 && region_read(at + offset, buffer, n) != 0) {
                rc = PRG32_SAVE_ERR_IO;
            } else {
                rc = (int)n;
            }
        }
    }
    unlock_saves();
    return rc;
}

const char *prg32_save_host_check_header(const void *container, uint32_t size) {
    if (!container || size < sizeof(save_header_t)) {
        return "shorter than a save header";
    }
    save_header_t h;
    memcpy(&h, container, sizeof(h));
    if (memcmp(h.magic, SAVE_MAGIC, sizeof(h.magic)) != 0) {
        return "not a .prg32sav container";
    }
    if (h.version != SAVE_VERSION || h.header_size != sizeof(save_header_t)) {
        return "unsupported save container version";
    }
    if (h.length > PRG32_SAVE_MAX_SIZE) {
        return "save is larger than 16 KiB";
    }
    if (h.slot >= PRG32_SAVE_SLOT_COUNT) {
        return "save slot out of range";
    }
    if (h.flags != 0u) {
        return "save flags are not zero";
    }
    for (size_t i = 0; i < sizeof(h.reserved); ++i) {
        if (h.reserved[i] != 0u) {
            return "reserved bytes are not zero";
        }
    }
    /* The identity is NUL-terminated and NUL-padded, so the bytes after it
     * cannot hide anything. */
    const char *end = memchr(h.app_id, '\0', sizeof(h.app_id));
    if (!end || !app_id_valid(h.app_id)) {
        return "invalid application identity";
    }
    for (const char *p = end; p < h.app_id + sizeof(h.app_id); ++p) {
        if (*p != '\0') {
            return "invalid application identity";
        }
    }
    return NULL;
}

int prg32_save_host_import(const void *container, uint32_t size,
                           prg32_save_entry_t *stored, const char **reason) {
    const char *why = prg32_save_host_check_header(container, size);
    save_header_t h;
    if (!why) {
        memcpy(&h, container, sizeof(h));
        if (size != (uint32_t)sizeof(h) + h.length) {
            why = "save length does not match the container";
        } else {
            const uint8_t *bytes = (const uint8_t *)container;
            uint32_t crc = crc32_update(0, bytes + SAVE_CRC_START, size - SAVE_CRC_START);
            if (crc != h.crc) {
                why = "save CRC mismatch";
            }
        }
    }
    if (reason) {
        *reason = why;
    }
    if (why) {
        return PRG32_SAVE_ERR_INVALID;
    }
    int rc = begin_host_call();
    if (rc != 0) {
        return rc;
    }
    uint32_t app_hash = fnv1a(h.app_id);
    rc = store_locked(h.app_id, app_hash, h.slot, h.schema, h.timestamp,
                      (const uint8_t *)container + sizeof(h), h.length);
    if (rc == 0 && stored) {
        const save_entry_t *e = find_entry(h.app_id, app_hash, h.slot);
        save_header_t written;
        if (e && region_read(bank_base(g_active) + e->offset, &written, sizeof(written)) == 0) {
            entry_from_header(&written, stored);
        } else {
            entry_from_header(&h, stored);
        }
    }
    unlock_saves();
    return rc;
}

int prg32_save_host_delete(const char *app_id, uint32_t slot) {
    if (!app_id_valid(app_id) || slot >= PRG32_SAVE_SLOT_COUNT) {
        return PRG32_SAVE_ERR_INVALID;
    }
    int rc = begin_host_call();
    if (rc != 0) {
        return rc;
    }
    uint32_t app_hash = fnv1a(app_id);
    save_entry_t *old = find_entry(app_id, app_hash, slot);
    if (old && !old->deleted) {
        rc = delete_live_locked(app_id, app_hash, slot, old);
        rc = rc == 0 ? 1 : rc;
    }
    unlock_saves();
    return rc;
}
