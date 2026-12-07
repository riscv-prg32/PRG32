/* Golden save trace: drives the real save store (components/prg32/prg32_save.c,
 * over prg32_storage.c) on a host, over a RAM-backed "saves" partition.
 *
 * The partition is 512 KiB of RAM with NOR flash rules: an erase sets whole
 * 4 KiB sectors to 0xff, a write can only clear bits. prg32_save.c is
 * included rather than linked, so the harness can "reboot" the store: it
 * clears the store's RAM state and the next call mounts it from flash again.
 *
 * Power loss is injected by cutting power before the Nth flash operation
 * (each erased sector and each write call is one operation): the operation
 * that is cut does half its work, and nothing after it reaches flash. The
 * sweeps cut at every operation of a write, a delete, a compaction, and the
 * first format, reboot, and check that every save reads as its old or its new
 * value and that the store still accepts writes.
 *
 * The host transfers (prg32_save_host.h: list, export, import, delete, used by
 * the device protocol) have their own trace: an import from a cartridge-less
 * console, export in protocol-sized pieces, every malformed container
 * refused without touching flash, quota and room, a copy of every save to a
 * second console, and power cuts before every flash operation of an import.
 *
 * The store counters (prg32_save_host_stats, Phase F increment 3) have their
 * own trace, save_counters.txt: what each kind of flash work adds to them,
 * on a clock that advances 1 us per flash operation and 1 us per read.
 *
 * A write or import equal to the stored save is taken without a flash write
 * (Phase F increment 11): save_skip.txt checks which saves count as equal,
 * that no flash byte changes for them, and the `skipped` counter.
 *
 * A cartridge's changed write less than PRG32_SAVE_MIN_INTERVAL_MS after the
 * slot's last one is refused (Phase F increment 12): save_interval.txt. The
 * clock here advances a microsecond per flash operation, so the traces
 * before it run with the limit off (g_min_interval_ms = 0), as recorded.
 *
 * Usage: harness_save <out_dir>
 * Writes <out_dir>/save_store.txt, save_container.bin, save_transfer.txt,
 * save_export.bin, save_counters.txt, save_skip.txt, and save_interval.txt. */
#include "../../components/prg32/prg32_save.c"

#include "esp_partition.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

/* No audio output on the host: the store does not wait between sectors. */
bool prg32_audio_wait_output_full(uint32_t max_wait_ms) {
    (void)max_wait_ms;
    return false;
}

static FILE *g_out;
static const char *g_out_dir;

static void out(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_out, fmt, ap);
    va_end(ap);
    fputc('\n', g_out);
}

/* ---- RAM-backed "saves" partition (profiles/partitions_prg32.csv) ---- */

#define REGION_SIZE (512u * 1024u)
#define SECTOR_SIZE 4096u

static uint8_t g_flash[REGION_SIZE];
static uint8_t g_snapshot[REGION_SIZE];
static esp_partition_t g_part = {
    .type = ESP_PARTITION_TYPE_DATA,
    .subtype = 0x50,
    .address = 0x330000u,
    .size = REGION_SIZE,
    .erase_size = SECTOR_SIZE,
    .label = "saves",
};
static int g_present = 1;          /* the partition is in the table */
static uint64_t g_clock_us;        /* prg32_port_time_us(): see power() and reads */
static long g_budget = -1;         /* operations before the power cut, -1: none */
static int g_off;                  /* power is cut: nothing reaches flash */
static long g_ops;                 /* operations since the counter was reset */
static long g_unerased_writes;     /* writes that tried to set a bit: a NOR misuse */
static long g_read_fail_at = -1;   /* reads left before one fails, -1: none (save_skip.txt) */

/* Count one operation and say how much of it reaches flash. */
enum { OP_FULL, OP_HALF, OP_NONE };

static int power(void) {
    g_ops++;
    g_clock_us++;
    if (g_off) {
        return OP_NONE;      /* power is already off */
    }
    if (g_budget == 0) {
        g_off = 1;
        return OP_HALF;      /* the operation the cut interrupts */
    }
    if (g_budget > 0) {
        g_budget--;
    }
    return OP_FULL;
}

const esp_partition_t *esp_partition_find_first(esp_partition_type_t type,
                                                esp_partition_subtype_t subtype,
                                                const char *label) {
    if (g_present && type == ESP_PARTITION_TYPE_DATA && subtype == 0x50 &&
        strcmp(label, "saves") == 0) {
        return &g_part;
    }
    return NULL;
}

esp_err_t esp_partition_read(const esp_partition_t *part, size_t offset, void *dst, size_t size) {
    if (part != &g_part || offset > REGION_SIZE || size > REGION_SIZE - offset) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (g_read_fail_at == 0) {
        g_read_fail_at = -1;
        return ESP_FAIL;
    }
    if (g_read_fail_at > 0) {
        g_read_fail_at--;
    }
    memcpy(dst, &g_flash[offset], size);
    g_clock_us++;
    return ESP_OK;
}

esp_err_t esp_partition_write(const esp_partition_t *part, size_t offset, const void *src, size_t size) {
    if (part != &g_part || offset > REGION_SIZE || size > REGION_SIZE - offset) {
        return ESP_ERR_INVALID_SIZE;
    }
    int how = power();
    if (how == OP_NONE) {
        return ESP_FAIL;
    }
    size_t done = how == OP_HALF ? size / 2u : size;   /* a cut write programs half */
    const uint8_t *bytes = src;
    for (size_t n = 0; n < done; ++n) {
        if ((bytes[n] & ~g_flash[offset + n]) != 0) {
            g_unerased_writes++;
        }
        g_flash[offset + n] &= bytes[n];
    }
    return done == size ? ESP_OK : ESP_FAIL;
}

esp_err_t esp_partition_erase_range(const esp_partition_t *part, size_t offset, size_t size) {
    if (part != &g_part || offset % SECTOR_SIZE || size % SECTOR_SIZE ||
        offset > REGION_SIZE || size > REGION_SIZE - offset) {
        return ESP_ERR_INVALID_ARG;
    }
    for (size_t at = offset; at < offset + size; at += SECTOR_SIZE) {
        int how = power();
        if (how != OP_FULL) {
            if (how == OP_HALF) {
                /* The cut sector is half erased: its first half reads 0xff. */
                memset(&g_flash[at], 0xff, SECTOR_SIZE / 2u);
            }
            return ESP_FAIL;
        }
        memset(&g_flash[at], 0xff, SECTOR_SIZE);
    }
    return ESP_OK;
}

esp_err_t esp_partition_mmap(const esp_partition_t *part, size_t offset, size_t size,
                             esp_partition_mmap_memory_t memory, const void **out_ptr,
                             esp_partition_mmap_handle_t *out_handle) {
    (void)part; (void)offset; (void)size; (void)memory; (void)out_ptr; (void)out_handle;
    return ESP_FAIL;
}
void esp_partition_munmap(esp_partition_mmap_handle_t handle) { (void)handle; }

/* The store's clock (prg32_port.c on the firmware). */
uint64_t prg32_port_time_us(void) { return g_clock_us; }

/* prg32_storage.c also holds the settings store; the save store never uses it. */
esp_err_t nvs_flash_init(void) { return ESP_FAIL; }
esp_err_t nvs_flash_erase(void) { return ESP_FAIL; }
esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *handle) {
    (void)name; (void)mode; (void)handle;
    return ESP_FAIL;
}
esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *v) { (void)h; (void)key; (void)v; return ESP_FAIL; }
esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t v) { (void)h; (void)key; (void)v; return ESP_FAIL; }
esp_err_t nvs_erase_key(nvs_handle_t h, const char *key) { (void)h; (void)key; return ESP_FAIL; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_FAIL; }
void nvs_close(nvs_handle_t h) { (void)h; }

/* ---- FreeRTOS: one task, a plain mutex whose state is checked ---- */

static int g_mutex_token;
static int g_mutex_held;

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &g_mutex_token; }

BaseType_t xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t ticks) {
    (void)mutex; (void)ticks;
    if (g_mutex_held) {
        out("  MUTEX TAKEN TWICE");
    }
    g_mutex_held = 1;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t mutex) {
    (void)mutex;
    g_mutex_held = 0;
    return pdTRUE;
}

/* ---- The running cartridge's identity (prg32_cart.c on the firmware) ---- */

static const char *g_app;   /* NULL: no cartridge loaded */

int prg32_cart_app_id(char *app_out, size_t out_size) {
    if (!g_app || out_size < PRG32_SAVE_APP_ID_SIZE) {
        return -1;
    }
    memset(app_out, 0, out_size);
    strncpy(app_out, g_app, out_size - 1u);
    return 0;
}

/* ---- Helpers ---- */

static uint8_t g_data[PRG32_SAVE_MAX_SIZE + 16];
static uint8_t g_buf[PRG32_SAVE_MAX_SIZE + 16];

static void pattern(uint8_t *dst, uint32_t size, uint32_t seed) {
    for (uint32_t i = 0; i < size; ++i) {
        dst[i] = (uint8_t)(seed * 31u + i * 7u + (i >> 8));
    }
}

/* Forget the store's RAM state: the next call mounts from flash. */
static void reboot(void) {
    g_off = 0;
    g_budget = -1;
    g_mounted = false;
    g_bank_size = 0;
    g_index_count = 0;
    g_end = 0;
    g_dirty = false;
    memset(&g_stats, 0, sizeof(g_stats));   /* RAM: lost at a reboot */
}

static void fresh_flash(void) {
    memset(g_flash, 0xff, sizeof(g_flash));
    reboot();
}

static uint32_t flash_digest(void) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < sizeof(g_flash); ++i) {
        hash = (hash ^ g_flash[i]) * 16777619u;
    }
    return hash;
}

static void state(void) {
    out("  store: bank %u generation %lu end %lu saves %lu next_sequence %lu%s",
        (unsigned)g_active, (unsigned long)g_generation, (unsigned long)g_end,
        (unsigned long)g_index_count, (unsigned long)g_next_sequence,
        g_dirty ? " dirty" : "");
}

#define CALL(expr) do { int rc_ = (expr); out("> %-56s -> %d", #expr, rc_); } while (0)

static void heading(const char *name) {
    out("");
    out("## %s", name);
}

/* Write a patterned save and report it. */
static int write_pattern(uint32_t slot, uint32_t size, uint32_t seed) {
    pattern(g_data, size, seed);
    return prg32_save_write(slot, seed, g_data, size);
}

/* 1 when the slot reads back exactly the pattern (size, seed). */
static int reads_pattern(uint32_t slot, uint32_t size, uint32_t seed) {
    pattern(g_data, size, seed);
    int n = prg32_save_read(slot, g_buf, sizeof(g_buf));
    return n == (int)size && memcmp(g_buf, g_data, size) == 0;
}

static void caps(void) {
    prg32_save_caps_t c;
    int rc = prg32_save_caps(&c);
    out("  caps -> %d: slots %lu max %lu quota %lu used %lu free %lu", rc,
        (unsigned long)c.slot_count, (unsigned long)c.max_size,
        (unsigned long)c.app_quota, (unsigned long)c.app_used,
        (unsigned long)c.free_bytes);
}

/* ---- Scenarios ---- */

static void scenario_unavailable(void) {
    heading("no cartridge, then no save partition");
    fresh_flash();
    uint32_t blank = flash_digest();
    g_app = NULL;
    CALL(prg32_save_exists(0));
    CALL(write_pattern(0, 16, 1));
    g_app = "org.example.alpha";
    g_present = 0;
    reboot();
    CALL(prg32_save_exists(0));
    CALL(write_pattern(0, 16, 1));
    g_present = 1;
    reboot();
    out("  flash untouched: %d", flash_digest() == blank);
}

static void scenario_basics(void) {
    heading("first use, write, read, info, sizes, errors");
    fresh_flash();
    g_app = "org.example.alpha";
    CALL(prg32_save_exists(1));
    state();
    CALL(write_pattern(1, 100, 11));
    state();
    /* The container exactly as stored: tests/test_prg32_save.py rebuilds it
     * with the Python writer and compares the recorded hash. */
    char path[1024];
    snprintf(path, sizeof(path), "%s/save_container.bin", g_out_dir);
    FILE *bin = fopen(path, "wb");
    if (bin) {
        fwrite(&g_flash[bank_base(g_active) + BANK_FIRST_CONTAINER], 1,
               sizeof(save_header_t) + 100u, bin);
        fclose(bin);
    }
    CALL(prg32_save_exists(1));
    CALL(prg32_save_size(1));
    out("  read matches: %d", reads_pattern(1, 100, 11));
    prg32_save_info_t info;
    CALL(prg32_save_info(1, &info));
    out("  info: size %lu schema %lu sequence %lu timestamp %lu",
        (unsigned long)info.size, (unsigned long)info.schema,
        (unsigned long)info.sequence, (unsigned long)info.timestamp);
    caps();

    memset(g_buf, 0xaa, sizeof(g_buf));
    CALL(prg32_save_read(1, g_buf, 99));
    int untouched = 1;
    for (size_t i = 0; i < 128; ++i) {
        untouched = untouched && g_buf[i] == 0xaa;
    }
    out("  buffer untouched after TOO_SMALL: %d", untouched);

    CALL(prg32_save_write(0, 5, NULL, 0));
    CALL(prg32_save_size(0));
    CALL(prg32_save_read(0, NULL, 0));
    CALL(prg32_save_exists(2));
    CALL(prg32_save_size(2));
    CALL(prg32_save_read(2, g_buf, sizeof(g_buf)));
    CALL(prg32_save_info(2, &info));

    CALL(prg32_save_write(9, 0, g_data, 4));
    CALL(prg32_save_write(1, 0, NULL, 4));
    CALL(prg32_save_write(1, 0, g_data, PRG32_SAVE_MAX_SIZE + 1u));
    CALL(prg32_save_write(1, 0, (const void *)(uintptr_t)(UINTPTR_MAX - 2u), 8));
    CALL(prg32_save_read(9, g_buf, 4));
    CALL(prg32_save_read(1, NULL, 4));
    CALL(prg32_save_info(1, NULL));
    CALL(prg32_save_caps(NULL));
    CALL(prg32_save_delete(9));

    heading("overwrite, delete, isolation between applications");
    CALL(write_pattern(1, 300, 12));
    out("  read matches new: %d", reads_pattern(1, 300, 12));
    CALL(write_pattern(8, PRG32_SAVE_MAX_SIZE, 13));
    out("  slot 8 full size matches: %d", reads_pattern(8, PRG32_SAVE_MAX_SIZE, 13));
    g_app = "org.example.beta";
    CALL(prg32_save_exists(1));
    CALL(write_pattern(1, 40, 21));
    caps();
    g_app = "org.example.alpha";
    out("  alpha slot 1 still its own: %d", reads_pattern(1, 300, 12));
    CALL(prg32_save_delete(1));
    CALL(prg32_save_exists(1));
    CALL(prg32_save_delete(1));
    CALL(prg32_save_delete(3));
    g_app = "org.example.beta";
    out("  beta slot 1 kept: %d", reads_pattern(1, 40, 21));
    g_app = "name:Untitled";
    CALL(prg32_save_exists(1));
    state();

    heading("reboot: the same saves from flash");
    reboot();
    g_app = "org.example.alpha";
    CALL(prg32_save_exists(1));
    out("  alpha slot 8 matches: %d", reads_pattern(8, PRG32_SAVE_MAX_SIZE, 13));
    CALL(prg32_save_size(0));
    g_app = "org.example.beta";
    out("  beta slot 1 matches: %d", reads_pattern(1, 40, 21));
    state();
    out("  flash digest %08lx", (unsigned long)flash_digest());
}

static void scenario_quota_and_full(void) {
    heading("quota per application");
    fresh_flash();
    g_app = "org.example.alpha";
    for (uint32_t slot = 0; slot < 5; ++slot) {
        CALL(write_pattern(slot, PRG32_SAVE_MAX_SIZE, 30 + slot));
    }
    caps();
    out("  overwrite within the quota:");
    CALL(write_pattern(2, PRG32_SAVE_MAX_SIZE, 40));
    CALL(write_pattern(3, 1000, 41));

    heading("storage full: all applications together");
    fresh_flash();
    static const char *apps[] = {
        "app.one", "app.two", "app.three", "app.four", "app.five", "app.six",
    };
    for (size_t a = 0; a < sizeof(apps) / sizeof(apps[0]); ++a) {
        g_app = apps[a];
        for (uint32_t slot = 0; slot < 3; ++slot) {
            int rc = write_pattern(slot, PRG32_SAVE_MAX_SIZE, (uint32_t)(50 + a * 3 + slot));
            out("> %s slot %lu 16 KiB -> %d", apps[a], (unsigned long)slot, rc);
        }
    }
    caps();
    state();
    g_app = "app.one";
    out("  app.one slot 0 still readable: %d", reads_pattern(0, PRG32_SAVE_MAX_SIZE, 50));
    CALL(prg32_save_delete(0));
    g_app = "app.six";
    CALL(write_pattern(2, PRG32_SAVE_MAX_SIZE, 99));
    state();

    heading("at most 64 saves on one console");
    fresh_flash();
    static char names[8][16];
    int written = 0;
    int first_refusal = 0;
    for (int a = 0; a < 8; ++a) {
        snprintf(names[a], sizeof(names[a]), "app.n%d", a);
        g_app = names[a];
        for (uint32_t slot = 0; slot < PRG32_SAVE_SLOT_COUNT; ++slot) {
            int rc = write_pattern(slot, 8, (uint32_t)(a * 16 + (int)slot));
            if (rc == 0) {
                written++;
            } else if (!first_refusal) {
                first_refusal = rc;
                out("  first refusal: %s slot %lu -> %d", names[a], (unsigned long)slot, rc);
            }
        }
    }
    out("  saves written: %d", written);
    g_app = names[0];
    CALL(write_pattern(0, 8, 200));
    CALL(prg32_save_delete(1));
    g_app = names[7];
    CALL(write_pattern(8, 8, 201));
    state();
}

static void scenario_compaction(void) {
    heading("compaction when the bank is full of old versions");
    fresh_flash();
    g_app = "org.example.alpha";
    CALL(write_pattern(7, 500, 70));
    for (uint32_t i = 0; i < 20; ++i) {
        uint32_t generation = g_generation;
        int rc = write_pattern(0, PRG32_SAVE_MAX_SIZE, 100 + i);
        if (rc != 0 || g_generation != generation) {
            out("> write %lu of slot 0 -> %d, generation %lu -> %lu",
                (unsigned long)i, rc, (unsigned long)generation,
                (unsigned long)g_generation);
            state();
        }
    }
    out("  slot 0 is the last write: %d", reads_pattern(0, PRG32_SAVE_MAX_SIZE, 119));
    out("  slot 7 survived: %d", reads_pattern(7, 500, 70));
    reboot();
    out("  after reboot, slot 0: %d, slot 7: %d",
        reads_pattern(0, PRG32_SAVE_MAX_SIZE, 119), reads_pattern(7, 500, 70));
    state();
    out("  flash digest %08lx", (unsigned long)flash_digest());
}

static void scenario_damage(void) {
    heading("a damaged save falls back to its previous version");
    fresh_flash();
    g_app = "org.example.alpha";
    CALL(write_pattern(4, 64, 80));
    uint32_t second = g_end;
    CALL(write_pattern(4, 64, 81));
    g_flash[bank_base(g_active) + second + sizeof(save_header_t) + 10] ^= 0x01u;
    reboot();
    out("  slot 4 reads the older save: %d", reads_pattern(4, 64, 80));
    state();

    heading("an unfinished write is compacted away before the next one");
    fresh_flash();
    CALL(write_pattern(5, 64, 82));
    /* A header without its magic: what a power cut leaves after a write began. */
    save_header_t torn;
    memset(&torn, 0xff, sizeof(torn));
    torn.version = SAVE_VERSION;
    torn.length = 40;
    memcpy(&g_flash[bank_base(g_active) + g_end + 8], (uint8_t *)&torn + 8, sizeof(torn) - 8);
    reboot();
    CALL(prg32_save_exists(5));
    state();
    CALL(write_pattern(6, 64, 83));
    state();
    out("  slot 5: %d, slot 6: %d", reads_pattern(5, 64, 82), reads_pattern(6, 64, 83));

    heading("both bank headers damaged: an empty store");
    g_flash[0] ^= 0xffu;
    g_flash[bank_base(1)] ^= 0xffu;
    reboot();
    CALL(prg32_save_exists(5));
    state();
    out("  NOR misuse (writes over unerased bytes): %ld", g_unerased_writes);
}

/* ---- Power-loss sweeps ---- */

typedef struct {
    const char *app;
    uint32_t slot;
    uint32_t size;
    uint32_t seed;
} save_t;

/* A save that must survive unchanged. */
static const save_t k_kept[] = {
    {"org.example.alpha", 2, 50, 2},
    {"org.example.beta", 1, 70, 3},
    {"org.example.beta", 8, 3000, 4},
};

static int kept_saves_intact(void) {
    for (size_t i = 0; i < sizeof(k_kept) / sizeof(k_kept[0]); ++i) {
        g_app = k_kept[i].app;
        if (!reads_pattern(k_kept[i].slot, k_kept[i].size, k_kept[i].seed)) {
            return 0;
        }
    }
    return 1;
}

static void write_kept(void) {
    for (size_t i = 0; i < sizeof(k_kept) / sizeof(k_kept[0]); ++i) {
        g_app = k_kept[i].app;
        write_pattern(k_kept[i].slot, k_kept[i].size, k_kept[i].seed);
    }
}

typedef enum { OP_WRITE, OP_DELETE } op_kind_t;

/* Cut power before every flash operation of one call on alpha slot 1, from
 * the flash in g_snapshot; after each cut reboot and check that slot 1 is
 * old (old_size/old_seed, or absent when old_size is 0 and old_seed is 0) or
 * new, that the kept saves are intact, and that a later write works. */
static void sweep(const char *name, op_kind_t kind, uint32_t old_size, uint32_t old_seed,
                  uint32_t new_size, uint32_t new_seed, int kept) {
    memcpy(g_flash, g_snapshot, sizeof(g_flash));
    reboot();
    g_app = "org.example.alpha";
    (void)prg32_save_exists(1);   /* mount before counting */
    g_ops = 0;
    int rc = kind == OP_WRITE ? write_pattern(1, new_size, new_seed) : prg32_save_delete(1);
    long total = g_ops;
    out("> %s: uncut -> %d, %ld flash operations", name, rc, total);

    long old_count = 0, new_count = 0, bad = 0, write_after = 0;
    for (long cut = 0; cut < total; ++cut) {
        memcpy(g_flash, g_snapshot, sizeof(g_flash));
        reboot();
        g_app = "org.example.alpha";
        (void)prg32_save_exists(1);
        g_budget = cut;
        g_ops = 0;
        if (kind == OP_WRITE) {
            (void)write_pattern(1, new_size, new_seed);
        } else {
            (void)prg32_save_delete(1);
        }
        reboot();
        g_app = "org.example.alpha";
        int is_new = kind == OP_WRITE ? reads_pattern(1, new_size, new_seed)
                                      : prg32_save_exists(1) == 0;
        int is_old = (old_size == 0 && old_seed == 0) ? prg32_save_exists(1) == 0
                                                     : reads_pattern(1, old_size, old_seed);
        if (is_new) {
            new_count++;
        } else if (is_old) {
            old_count++;
        } else {
            bad++;
            out("  cut %ld: slot 1 is neither old nor new", cut);
        }
        if (kept && !kept_saves_intact()) {
            bad++;
            out("  cut %ld: a kept save changed", cut);
        }
        g_app = "org.example.alpha";
        if (write_pattern(3, 32, 9) == 0 && reads_pattern(3, 32, 9)) {
            write_after++;
        } else {
            out("  cut %ld: no write possible afterwards", cut);
        }
    }
    out("  cuts %ld: old %ld, new %ld, wrong %ld, writes afterwards ok %ld",
        total, old_count, new_count, bad, write_after);
}

static void scenario_power_loss(void) {
    heading("power loss: first use of an empty partition");
    fresh_flash();
    memcpy(g_snapshot, g_flash, sizeof(g_flash));
    /* Count from the very first call: the sweep's mount would format first. */
    g_app = "org.example.alpha";
    g_ops = 0;
    int rc = write_pattern(1, 100, 5);
    long total = g_ops;
    out("> format and write: uncut -> %d, %ld flash operations", rc, total);
    long ok = 0;
    for (long cut = 0; cut < total; ++cut) {
        memcpy(g_flash, g_snapshot, sizeof(g_flash));
        reboot();
        g_budget = cut;
        (void)write_pattern(1, 100, 5);
        reboot();
        int state_ok = reads_pattern(1, 100, 5) || prg32_save_exists(1) == 0;
        int later = write_pattern(2, 16, 6) == 0 && reads_pattern(2, 16, 6);
        ok += state_ok && later;
        if (!(state_ok && later)) {
            out("  cut %ld: state %d, write afterwards %d", cut, state_ok, later);
        }
    }
    out("  cuts %ld: recovered %ld", total, ok);

    heading("power loss: overwrite");
    fresh_flash();
    write_kept();
    g_app = "org.example.alpha";
    write_pattern(1, 100, 10);
    memcpy(g_snapshot, g_flash, sizeof(g_flash));
    sweep("overwrite 100 -> 600 bytes", OP_WRITE, 100, 10, 600, 11, 1);

    heading("power loss: delete");
    sweep("delete", OP_DELETE, 100, 10, 0, 0, 1);

    heading("power loss: overwrite that compacts the bank");
    fresh_flash();
    write_kept();
    g_app = "org.example.alpha";
    write_pattern(1, 100, 10);
    /* Fill the bank with old versions of slot 4 until a 2 KiB write no longer fits. */
    uint32_t seed = 0;
    while (g_bank_size - g_end >= stored_size(PRG32_SAVE_MAX_SIZE) + stored_size(2048)) {
        write_pattern(4, PRG32_SAVE_MAX_SIZE, 200 + seed++);
    }
    while (g_bank_size - g_end >= stored_size(2048)) {
        write_pattern(4, 64, 300 + seed++);
    }
    state();
    memcpy(g_snapshot, g_flash, sizeof(g_flash));
    sweep("overwrite 100 -> 2048 bytes with compaction", OP_WRITE, 100, 10, 2048, 12, 1);
    out("  NOR misuse (writes over unerased bytes): %ld", g_unerased_writes);
}

/* ---- Host transfers (prg32_save_host.h) ---- */

/* A container as a host would send it, with a correct CRC. */
static uint32_t make_container(uint8_t *out_buf, const char *app, uint32_t slot,
                               uint32_t schema, uint32_t sequence, uint32_t timestamp,
                               uint32_t size, uint32_t seed) {
    save_header_t h;
    memset(&h, 0, sizeof(h));
    memcpy(h.magic, SAVE_MAGIC, sizeof(h.magic));
    h.version = SAVE_VERSION;
    h.header_size = sizeof(h);
    h.length = size;
    h.slot = slot;
    h.schema = schema;
    h.sequence = sequence;
    h.timestamp = timestamp;
    strncpy(h.app_id, app, sizeof(h.app_id) - 1u);
    memcpy(out_buf, &h, sizeof(h));
    pattern(out_buf + sizeof(h), size, seed);
    uint32_t crc = crc32_update(0, out_buf + SAVE_CRC_START, sizeof(h) - SAVE_CRC_START + size);
    memcpy(out_buf + 16, &crc, sizeof(crc));
    return (uint32_t)sizeof(h) + size;
}

static void fix_crc(uint8_t *buf, uint32_t total) {
    uint32_t crc = crc32_update(0, buf + SAVE_CRC_START, total - SAVE_CRC_START);
    memcpy(buf + 16, &crc, sizeof(crc));
}

static uint8_t g_container[PRG32_SAVE_HEADER_SIZE + PRG32_SAVE_MAX_SIZE + 16];
static uint8_t g_export[PRG32_SAVE_HEADER_SIZE + PRG32_SAVE_MAX_SIZE + 16];

/* Export a whole container the way the protocol does, in 960-byte pieces.
 * Returns its size, or a negative error. */
static int export_all(const char *app, uint32_t slot, prg32_save_entry_t *entry, int *pieces) {
    uint32_t offset = 0;
    *pieces = 0;
    while (1) {
        int n = prg32_save_host_export(app, slot, offset, g_export + offset, 960, entry);
        if (n < 0) {
            return n;
        }
        ++*pieces;
        offset += (uint32_t)n;
        if (offset == PRG32_SAVE_HEADER_SIZE + entry->size) {
            return (int)offset;
        }
        if (n == 0) {
            return PRG32_SAVE_ERR_IO;
        }
    }
}

static void print_entry(const char *label, const prg32_save_entry_t *e) {
    out("  %s: app %s slot %lu size %lu schema %lu sequence %lu timestamp %lu", label,
        e->app_id, (unsigned long)e->slot, (unsigned long)e->size,
        (unsigned long)e->schema, (unsigned long)e->sequence, (unsigned long)e->timestamp);
}

static void list_saves(void) {
    prg32_save_usage_t usage;
    int rc = prg32_save_host_usage(&usage);
    out("  usage -> %d: count %lu capacity %lu used %lu", rc, (unsigned long)usage.count,
        (unsigned long)usage.capacity, (unsigned long)usage.used);
    for (uint32_t i = 0; rc == 0 && i <= usage.count; ++i) {
        prg32_save_entry_t e;
        int r = prg32_save_host_entry(i, &e);
        if (r != 0) {
            out("  entry %lu -> %d", (unsigned long)i, r);
        } else {
            /* "entry " and up to 20 digits of an unsigned long, as GCC's
             * -Wformat-truncation counts them. */
            char label[32];
            snprintf(label, sizeof(label), "entry %lu", (unsigned long)i);
            print_entry(label, &e);
        }
    }
}

static void import_case(const char *name, const uint8_t *buf, uint32_t size) {
    uint32_t before = flash_digest();
    const char *why = NULL;
    prg32_save_entry_t e;
    int rc = prg32_save_host_import(buf, size, &e, &why);
    out("> import %-40s -> %d (%s), flash unchanged %d", name, rc, why ? why : "-",
        flash_digest() == before);
}

/* prg32_storage.c keeps the partition once it found it, as the firmware may:
 * the table never changes while it runs. This runs before any lookup. */
static void scenario_transfer_no_partition(void) {
    heading("no save partition");
    fresh_flash();
    uint32_t blank = flash_digest();
    g_present = 0;
    reboot();
    prg32_save_usage_t usage;
    prg32_save_entry_t e;
    CALL(prg32_save_host_usage(&usage));
    CALL(prg32_save_host_entry(0, &e));
    CALL(prg32_save_host_export("org.example.alpha", 1, 0, g_export, 960, &e));
    CALL(prg32_save_host_delete("org.example.alpha", 1));
    uint32_t size = make_container(g_container, "org.example.alpha", 1, 3, 9, 0, 16, 1);
    CALL(prg32_save_host_import(g_container, size, &e, NULL));
    g_present = 1;
    reboot();
    out("  flash untouched: %d", flash_digest() == blank);
}

static void scenario_transfer_basics(void) {
    heading("import on a console with no cartridge loaded");
    fresh_flash();
    g_app = NULL;
    prg32_save_entry_t e;
    uint32_t size;
    list_saves();
    /* A save made elsewhere: sequence 77 there, timestamp from a host clock. */
    size = make_container(g_container, "org.example.alpha", 2, 7, 77, 1764720000u, 2000, 61);
    const char *why = NULL;
    CALL(prg32_save_host_import(g_container, size, &e, &why));
    print_entry("stored", &e);
    size = make_container(g_container, "name:Untitled", 0, 1, 5, 0, 0, 0);
    CALL(prg32_save_host_import(g_container, size, &e, &why));
    print_entry("stored", &e);
    list_saves();
    state();

    heading("the cartridge reads the imported save");
    g_app = "org.example.alpha";
    CALL(prg32_save_exists(2));
    out("  read matches: %d", reads_pattern(2, 2000, 61));
    prg32_save_info_t info;
    CALL(prg32_save_info(2, &info));
    out("  info: size %lu schema %lu sequence %lu timestamp %lu", (unsigned long)info.size,
        (unsigned long)info.schema, (unsigned long)info.sequence, (unsigned long)info.timestamp);
    g_app = "name:Untitled";
    CALL(prg32_save_size(0));

    heading("export in 960-byte pieces");
    g_app = NULL;
    int pieces = 0;
    int total = export_all("org.example.alpha", 2, &e, &pieces);
    out("> export org.example.alpha slot 2 -> %d bytes in %d pieces", total, pieces);
    print_entry("exported", &e);
    out("  exported bytes are the stored container: %d",
        total > 0 && memcmp(g_export, &g_flash[bank_base(g_active) + BANK_FIRST_CONTAINER],
                            (size_t)total) == 0);
    /* The same save as sent, except the console's sequence and its CRC. */
    size = make_container(g_container, "org.example.alpha", 2, 7, 1, 1764720000u, 2000, 61);
    out("  equals the sent save with the console's sequence: %d",
        total == (int)size && memcmp(g_export, g_container, size) == 0);
    char path[1024];
    snprintf(path, sizeof(path), "%s/save_export.bin", g_out_dir);
    FILE *bin = fopen(path, "wb");
    if (bin && total > 0) {
        fwrite(g_export, 1, (size_t)total, bin);
    }
    if (bin) {
        fclose(bin);
    }
    out("  piece at the end -> %d", prg32_save_host_export("org.example.alpha", 2, (uint32_t)total,
                                                          g_export, 960, &e));
    out("  piece past the end -> %d", prg32_save_host_export("org.example.alpha", 2,
                                                            (uint32_t)total + 1u, g_export, 960, &e));
    out("  empty save -> %d", export_all("name:Untitled", 0, &e, &pieces));
    out("  missing save -> %d", prg32_save_host_export("org.example.alpha", 3, 0, g_export, 960, &e));
    out("  other application -> %d", prg32_save_host_export("org.example.beta", 2, 0, g_export, 960, &e));
    out("  slot 9 -> %d", prg32_save_host_export("org.example.alpha", 9, 0, g_export, 960, &e));
    out("  empty identity -> %d", prg32_save_host_export("", 2, 0, g_export, 960, &e));
    out("  NULL identity -> %d", prg32_save_host_export(NULL, 2, 0, g_export, 960, &e));

    heading("delete by a host");
    CALL(prg32_save_host_delete("name:Untitled", 0));
    CALL(prg32_save_host_delete("name:Untitled", 0));
    CALL(prg32_save_host_delete("org.example.alpha", 9));
    CALL(prg32_save_host_delete("bad\x7fid", 0));
    g_app = "name:Untitled";
    CALL(prg32_save_exists(0));
    g_app = NULL;
    list_saves();

    heading("reboot: the imported save from flash");
    reboot();
    list_saves();
    g_app = "org.example.alpha";
    out("  read matches: %d", reads_pattern(2, 2000, 61));
}

static void scenario_transfer_invalid(void) {
    heading("malformed containers are refused before any flash operation");
    fresh_flash();
    g_app = NULL;
    prg32_save_usage_t usage;
    (void)prg32_save_host_usage(&usage);   /* mount (format) before the digests */
    uint32_t size = make_container(g_container, "org.example.alpha", 1, 1, 1, 0, 64, 5);
    import_case("NULL", NULL, size);
    import_case("111 bytes", g_container, 111);
    import_case("header only, payload missing", g_container, PRG32_SAVE_HEADER_SIZE);
    import_case("one byte too many", g_container, size + 1u);

    struct {
        const char *name;
        uint32_t at;
        uint8_t value;
        int fix;   /* recompute the CRC, so only the field is wrong */
    } k_cases[] = {
        {"bad magic", 0, 'X', 1},
        {"version 2", 8, 2, 1},
        {"header size 113", 10, 113, 1},
        {"slot 9", 24, 9, 1},
        {"deleted flag", 20, 1, 1},
        {"flag bit 31", 23, 0x80, 1},
        {"reserved byte", 40, 1, 1},
        {"empty identity", 48, 0, 1},
        {"identity with DEL", 49, 0x7f, 1},
        {"identity with a newline", 49, '\n', 1},
        {"byte after the identity's NUL", 100, 'x', 1},
        {"payload byte changed", 112 + 10, 0x55, 0},
        {"header byte changed (schema)", 28, 0x42, 0},
    };
    for (size_t i = 0; i < sizeof(k_cases) / sizeof(k_cases[0]); ++i) {
        memcpy(g_export, g_container, size);
        g_export[k_cases[i].at] = k_cases[i].value;
        if (k_cases[i].fix) {
            fix_crc(g_export, size);
        }
        import_case(k_cases[i].name, g_export, size);
    }
    /* 64 identity bytes and no NUL. */
    memcpy(g_export, g_container, size);
    memset(g_export + 48, 'a', PRG32_SAVE_APP_ID_SIZE);
    fix_crc(g_export, size);
    import_case("identity without a NUL", g_export, size);
    /* A length over the maximum, with a buffer that large. */
    uint32_t big = make_container(g_export, "org.example.alpha", 1, 1, 1, 0, PRG32_SAVE_MAX_SIZE, 6);
    uint32_t over = PRG32_SAVE_MAX_SIZE + 1u;
    memcpy(g_export + 12, &over, sizeof(over));
    g_export[big] = 0x11;
    fix_crc(g_export, big + 1u);
    import_case("length 16385", g_export, big + 1u);
    /* A length that does not match the bytes sent. */
    memcpy(g_export, g_container, size);
    uint32_t wrong = 63;
    memcpy(g_export + 12, &wrong, sizeof(wrong));
    fix_crc(g_export, size);
    import_case("length 63 for 64 bytes", g_export, size);
    out("  header check, short buffer: %s", prg32_save_host_check_header(g_container, 100));
    out("  header check, valid header: %s",
        prg32_save_host_check_header(g_container, PRG32_SAVE_HEADER_SIZE) ? "refused" : "accepted");
    import_case("the valid container", g_container, size);
    list_saves();
}

static void scenario_transfer_limits(void) {
    heading("import: quota per application and room");
    fresh_flash();
    g_app = NULL;
    for (uint32_t slot = 0; slot < 5; ++slot) {
        uint32_t size = make_container(g_container, "org.example.alpha", slot, 1, 1, 0,
                                       PRG32_SAVE_MAX_SIZE, 30 + slot);
        int rc = prg32_save_host_import(g_container, size, NULL, NULL);
        out("> import alpha slot %lu 16 KiB -> %d", (unsigned long)slot, rc);
    }
    uint32_t size = make_container(g_container, "org.example.alpha", 2, 1, 1, 0, 1000, 40);
    CALL(prg32_save_host_import(g_container, size, NULL, NULL));
    static const char *apps[] = {"app.one", "app.two", "app.three", "app.four", "app.five"};
    for (size_t a = 0; a < sizeof(apps) / sizeof(apps[0]); ++a) {
        for (uint32_t slot = 0; slot < 3; ++slot) {
            size = make_container(g_container, apps[a], slot, 1, 1, 0, PRG32_SAVE_MAX_SIZE,
                                  (uint32_t)(50 + a * 3 + slot));
            int rc = prg32_save_host_import(g_container, size, NULL, NULL);
            if (rc != 0) {
                out("> import %s slot %lu 16 KiB -> %d", apps[a], (unsigned long)slot, rc);
            }
        }
    }
    prg32_save_usage_t usage;
    CALL(prg32_save_host_usage(&usage));
    out("  count %lu capacity %lu used %lu", (unsigned long)usage.count,
        (unsigned long)usage.capacity, (unsigned long)usage.used);
    state();
}

/* Console A's saves, copied to console B through export and import. */
static void scenario_transfer_copy(void) {
    heading("copy every save to a second console");
    fresh_flash();
    static const save_t k_saves[] = {
        {"org.example.alpha", 0, 4, 1},
        {"org.example.alpha", 8, PRG32_SAVE_MAX_SIZE, 2},
        {"org.example.beta", 1, 0, 3},
        {"name:Pong", 3, 999, 4},
    };
    for (size_t i = 0; i < sizeof(k_saves) / sizeof(k_saves[0]); ++i) {
        g_app = k_saves[i].app;
        write_pattern(k_saves[i].slot, k_saves[i].size, k_saves[i].seed);
    }
    g_app = "org.example.alpha";
    write_pattern(0, 4, 5);   /* a second version: only the newest is exported */
    static uint8_t copies[4][PRG32_SAVE_HEADER_SIZE + PRG32_SAVE_MAX_SIZE];
    static int sizes[4];
    prg32_save_usage_t usage;
    (void)prg32_save_host_usage(&usage);
    out("  console A: %lu saves", (unsigned long)usage.count);
    for (uint32_t i = 0; i < usage.count && i < 4; ++i) {
        prg32_save_entry_t e;
        int pieces = 0;
        (void)prg32_save_host_entry(i, &e);
        sizes[i] = export_all(e.app_id, e.slot, &e, &pieces);
        memcpy(copies[i], g_export, sizes[i] > 0 ? (size_t)sizes[i] : 0u);
        out("  exported %s slot %lu: %d bytes, %d pieces", e.app_id, (unsigned long)e.slot,
            sizes[i], pieces);
    }
    fresh_flash();
    for (uint32_t i = 0; i < usage.count && i < 4; ++i) {
        prg32_save_entry_t e;
        int rc = prg32_save_host_import(copies[i], (uint32_t)sizes[i], &e, NULL);
        out("> import on console B -> %d, sequence %lu", rc, (unsigned long)e.sequence);
    }
    int same = 1;
    for (size_t i = 0; i < sizeof(k_saves) / sizeof(k_saves[0]); ++i) {
        g_app = k_saves[i].app;
        uint32_t seed = (i == 0) ? 5u : k_saves[i].seed;
        same = same && reads_pattern(k_saves[i].slot, k_saves[i].size, seed);
    }
    out("  console B reads every save as console A: %d", same);
    /* Exported again from B, each container differs from A's only in the
     * sequence and the CRC. */
    int equal_payloads = 1;
    for (uint32_t i = 0; i < usage.count && i < 4; ++i) {
        save_header_t a;
        memcpy(&a, copies[i], sizeof(a));
        prg32_save_entry_t e;
        int pieces = 0;
        int n = export_all(a.app_id, a.slot, &e, &pieces);
        equal_payloads = equal_payloads && n == sizes[i] &&
                         memcmp(g_export, copies[i], 16) == 0 &&
                         memcmp(g_export + 20, copies[i] + 20, 12) == 0 &&
                         memcmp(g_export + 36, copies[i] + 36, (size_t)n - 36u) == 0;
    }
    out("  re-exported containers differ only in sequence and CRC: %d", equal_payloads);
}

static void scenario_transfer_power_loss(void) {
    heading("power loss: import over an existing save");
    fresh_flash();
    write_kept();
    g_app = "org.example.alpha";
    write_pattern(1, 100, 10);
    memcpy(g_snapshot, g_flash, sizeof(g_flash));
    uint32_t size = make_container(g_container, "org.example.alpha", 1, 2, 500, 0, 600, 11);
    g_app = NULL;
    reboot();
    prg32_save_usage_t usage;
    (void)prg32_save_host_usage(&usage);
    g_ops = 0;
    int rc = prg32_save_host_import(g_container, size, NULL, NULL);
    long total = g_ops;
    out("> import 600 bytes over 100: uncut -> %d, %ld flash operations", rc, total);
    long old_count = 0, new_count = 0, bad = 0, write_after = 0;
    for (long cut = 0; cut < total; ++cut) {
        memcpy(g_flash, g_snapshot, sizeof(g_flash));
        reboot();
        g_app = NULL;
        (void)prg32_save_host_usage(&usage);
        g_budget = cut;
        (void)prg32_save_host_import(g_container, size, NULL, NULL);
        reboot();
        g_app = "org.example.alpha";
        if (reads_pattern(1, 600, 11)) {
            new_count++;
        } else if (reads_pattern(1, 100, 10)) {
            old_count++;
        } else {
            bad++;
            out("  cut %ld: slot 1 is neither old nor new", cut);
        }
        if (!kept_saves_intact()) {
            bad++;
            out("  cut %ld: a kept save changed", cut);
        }
        g_app = "org.example.alpha";
        if (write_pattern(3, 32, 9) == 0 && reads_pattern(3, 32, 9)) {
            write_after++;
        }
    }
    out("  cuts %ld: old %ld, new %ld, wrong %ld, writes afterwards ok %ld",
        total, old_count, new_count, bad, write_after);
    out("  NOR misuse (writes over unerased bytes): %ld", g_unerased_writes);
}

/* ---- Store counters (save_counters.txt) ---- */

static void counters(const char *label) {
    prg32_save_stats_t s;
    int rc = prg32_save_host_stats(&s);
    if (rc != 0) {
        out("  %s: stats -> %d", label, rc);
        return;
    }
    out("  %s: bank %lu gen %lu size %lu end %lu dirty %lu | mounts %lu mount_us %lu formats %lu",
        label, (unsigned long)s.bank, (unsigned long)s.generation, (unsigned long)s.bank_size,
        (unsigned long)s.bank_end, (unsigned long)s.dirty, (unsigned long)s.mounts,
        (unsigned long)s.mount_us, (unsigned long)s.formats);
    out("    appends %lu (last %lu max %lu us) compactions %lu (last %lu max %lu us, copied %lu)"
        " erase last %lu max %lu us failures %lu",
        (unsigned long)s.appends, (unsigned long)s.append_last_us, (unsigned long)s.append_max_us,
        (unsigned long)s.compactions, (unsigned long)s.compact_last_us,
        (unsigned long)s.compact_max_us, (unsigned long)s.copied_last,
        (unsigned long)s.erase_last_us, (unsigned long)s.erase_max_us,
        (unsigned long)s.failures);
}

static void scenario_counters(void) {
    /* "No partition" is in save_transfer.txt: prg32_storage.c keeps the
     * partition once found, so it cannot be taken away here. */
    heading("a NULL result is refused");
    CALL(prg32_save_host_stats(NULL));

    heading("first use formats bank 0; each commit is one append");
    fresh_flash();
    g_app = "org.example.alpha";
    counters("after mount");
    CALL(write_pattern(0, 1000, 1));
    CALL(write_pattern(1, PRG32_SAVE_MAX_SIZE, 2));
    CALL(prg32_save_delete(0));
    counters("2 writes and a delete");

    heading("overwrites until a compaction; it copies the live saves only");
    uint32_t refused = 0;
    for (uint32_t i = 0; i < 20; ++i) {
        refused += write_pattern(1, PRG32_SAVE_MAX_SIZE, 10 + i) != 0 ? 1u : 0u;
    }
    out("  20 overwrites of slot 1 at 16 KiB, %lu refused", (unsigned long)refused);
    counters("20 overwrites of slot 1");
    out("  slot 1 is the last write: %d", reads_pattern(1, PRG32_SAVE_MAX_SIZE, 29));

    heading("a reboot mounts again without formatting and keeps the bank");
    reboot();
    counters("after reboot");

    heading("a power cut before the magic leaves the bank dirty");
    g_budget = 3;
    (void)write_pattern(2, 2000, 40);
    reboot();
    counters("after the cut");
    CALL(write_pattern(2, 2000, 41));
    counters("the next write compacts first");
    out("  slot 1: %d, slot 2: %d", reads_pattern(1, PRG32_SAVE_MAX_SIZE, 29),
        reads_pattern(2, 2000, 41));

    heading("a failing flash write is counted and the save refused");
    g_budget = 0;
    CALL(write_pattern(3, 100, 50));
    g_off = 0;
    g_budget = -1;
    counters("after the failed write");
}

/* ---- The minimum time between changed writes (save_interval.txt) ---- */

static void interval_case(const char *label, int rc) {
    prg32_save_stats_t s;
    (void)prg32_save_host_stats(&s);
    out("  t=%10llu ms %-48s -> %d | appends %lu skipped %lu busy %lu",
        (unsigned long long)(g_clock_us / 1000u), label, rc, (unsigned long)s.appends,
        (unsigned long)s.skipped, (unsigned long)s.busy);
}

#define AT_MS(ms) (g_clock_us = (uint64_t)(ms) * 1000u)

static void scenario_interval(void) {
    static uint8_t container[sizeof(save_header_t) + PRG32_SAVE_MAX_SIZE];
    g_min_interval_ms = PRG32_SAVE_MIN_INTERVAL_MS;
    out("  limit %lu ms (PRG32_SAVE_MIN_INTERVAL_MS)", (unsigned long)g_min_interval_ms);

    heading("a changed write within the limit is refused, the old save kept");
    fresh_flash();
    g_app = "org.example.interval";
    AT_MS(10000);
    interval_case("write slot 0, pattern 1 (first since boot)", write_pattern(0, 500, 1));
    AT_MS(10016);
    uint32_t before = flash_digest();
    interval_case("16 ms later, pattern 2", write_pattern(0, 500, 2));
    out("    flash unchanged %d, slot 0 reads pattern 1: %d", flash_digest() == before,
        reads_pattern(0, 500, 1));
    AT_MS(10999);
    interval_case("999 ms after the write, pattern 2", write_pattern(0, 500, 2));
    AT_MS(11000);
    interval_case("1000 ms after the write, pattern 2", write_pattern(0, 500, 2));
    out("    slot 0 reads pattern 2: %d", reads_pattern(0, 500, 2));

    heading("a write equal to the stored save is never refused");
    AT_MS(11001);
    interval_case("1 ms later, pattern 2 again", write_pattern(0, 500, 2));
    AT_MS(11500);
    interval_case("a refused write does not restart the time", write_pattern(0, 500, 3));
    AT_MS(12000);
    interval_case("1000 ms after the last commit, pattern 3", write_pattern(0, 500, 3));

    heading("slots and applications have their own time");
    AT_MS(12001);
    interval_case("slot 1, pattern 4", write_pattern(1, 500, 4));
    interval_case("slot 2, pattern 5, same moment", write_pattern(2, 500, 5));
    g_app = "org.example.interval2";
    interval_case("another application's slot 0", write_pattern(0, 500, 6));
    g_app = "org.example.interval";
    interval_case("slot 1 again, pattern 7", write_pattern(1, 500, 7));

    heading("a delete is not limited, and keeps the slot's time");
    AT_MS(12100);
    interval_case("delete slot 1", prg32_save_delete(1));
    interval_case("write slot 1 right after the delete", write_pattern(1, 500, 8));
    AT_MS(13001);
    interval_case("1000 ms after slot 1's write", write_pattern(1, 500, 8));

    heading("host imports are not limited and do not start the time");
    AT_MS(13002);
    save_header_t h;
    memset(&h, 0, sizeof(h));
    memcpy(h.magic, SAVE_MAGIC, sizeof(h.magic));
    h.version = SAVE_VERSION;
    h.header_size = (uint16_t)sizeof(h);
    h.length = 500;
    h.slot = 3;
    h.schema = 9;
    strncpy(h.app_id, g_app, sizeof(h.app_id) - 1u);
    for (uint32_t i = 0; i < 3; ++i) {
        memcpy(container, &h, sizeof(h));
        pattern(container + sizeof(h), 500, 20 + i);
        fix_crc(container, (uint32_t)sizeof(h) + 500u);
        int rc = prg32_save_host_import(container, (uint32_t)sizeof(h) + 500u, NULL, NULL);
        interval_case("import slot 3 (the same moment)", rc);
    }
    interval_case("a cartridge write of slot 3 at once", write_pattern(3, 500, 30));
    interval_case("and again at once", write_pattern(3, 500, 31));

    heading("the time survives a compaction and is lost at a reboot");
    AT_MS(20000);
    uint32_t refused = 0;
    for (uint32_t i = 0; i < 20; ++i) {
        AT_MS(20000 + 1000 * i);
        refused += write_pattern(4, PRG32_SAVE_MAX_SIZE, 40 + i) != 0 ? 1u : 0u;
    }
    out("  20 writes of 16 KiB to slot 4, 1000 ms apart: %lu refused", (unsigned long)refused);
    interval_case("after them", 0);
    prg32_save_stats_t s;
    (void)prg32_save_host_stats(&s);
    out("  compactions %lu", (unsigned long)s.compactions);
    interval_case("slot 4 at once after the last, pattern 99", write_pattern(4, PRG32_SAVE_MAX_SIZE, 99));
    reboot();
    AT_MS(39001);
    interval_case("after a reboot, at once", write_pattern(4, PRG32_SAVE_MAX_SIZE, 99));
    AT_MS(39002);
    interval_case("1 ms later, pattern 100", write_pattern(4, PRG32_SAVE_MAX_SIZE, 100));

    heading("the clock's 32-bit millisecond wrap");
    fresh_flash();
    g_clock_us = ((uint64_t)UINT32_MAX - 499u) * 1000u;
    interval_case("write slot 0 just before the wrap", write_pattern(0, 100, 1));
    g_clock_us = ((uint64_t)UINT32_MAX + 1u + 499u) * 1000u;
    interval_case("999 ms later, across the wrap", write_pattern(0, 100, 2));
    g_clock_us = ((uint64_t)UINT32_MAX + 1u + 500u) * 1000u;
    interval_case("1000 ms later, across the wrap", write_pattern(0, 100, 2));
    g_min_interval_ms = 0;
}

/* ---- Writes equal to the stored save (save_skip.txt) ---- */

/* One write, with what it did to flash and to the counters. */
static void skip_case(const char *label, int rc) {
    prg32_save_stats_t s;
    (void)prg32_save_host_stats(&s);
    out("  %-58s -> %d | appends %lu skipped %lu compactions %lu", label, rc,
        (unsigned long)s.appends, (unsigned long)s.skipped, (unsigned long)s.compactions);
}

#define SKIP(label, expr) do { uint32_t before_ = flash_digest(); int rc_ = (expr); \
    skip_case(label, rc_); out("    flash unchanged %d", flash_digest() == before_); } while (0)

/* A container for g_app's slot from the pattern (size, seed), with a timestamp. */
static uint32_t skip_container(uint8_t *buf, uint32_t slot, uint32_t schema, uint32_t timestamp,
                               uint32_t size, uint32_t seed) {
    save_header_t h;
    memset(&h, 0, sizeof(h));
    memcpy(h.magic, SAVE_MAGIC, sizeof(h.magic));
    h.version = SAVE_VERSION;
    h.header_size = (uint16_t)sizeof(h);
    h.length = size;
    h.slot = slot;
    h.schema = schema;
    h.timestamp = timestamp;
    strncpy(h.app_id, g_app, sizeof(h.app_id) - 1u);
    memcpy(buf, &h, sizeof(h));
    pattern(buf + sizeof(h), size, seed);
    uint32_t total = (uint32_t)sizeof(h) + size;
    fix_crc(buf, total);
    return total;
}

/* ---- A full store (Phase F increment 15) ---- */

/* The saves of the full-store scenario: application, slot, size, seed. */
typedef struct {
    const char *app;
    uint32_t slot;
    uint32_t size;
    uint32_t seed;
    int live;
} full_save_t;

static full_save_t g_full[20];
static int g_full_count;

static int full_write(const char *app, uint32_t slot, uint32_t size, uint32_t seed) {
    g_app = app;
    int rc = write_pattern(slot, size, seed);
    if (rc == 0) {
        for (int i = 0; i < g_full_count; ++i) {
            if (strcmp(g_full[i].app, app) == 0 && g_full[i].slot == slot) {
                g_full[i].size = size;
                g_full[i].seed = seed;
                g_full[i].live = 1;
                return rc;
            }
        }
        g_full[g_full_count++] = (full_save_t){app, slot, size, seed, 1};
    }
    return rc;
}

/* Every save the table says is live reads back; every other one is gone. */
static int full_all_intact(const full_save_t *skip) {
    for (int i = 0; i < g_full_count; ++i) {
        const full_save_t *f = &g_full[i];
        if (f == skip) {
            continue;
        }
        g_app = f->app;
        int ok = f->live ? reads_pattern(f->slot, f->size, f->seed)
                         : prg32_save_exists(f->slot) == 0;
        if (!ok) {
            return 0;
        }
    }
    return 1;
}

static void full_mark_deleted(const char *app, uint32_t slot) {
    for (int i = 0; i < g_full_count; ++i) {
        if (strcmp(g_full[i].app, app) == 0 && g_full[i].slot == slot) {
            g_full[i].live = 0;
        }
    }
}

/* Fill the bank to the byte: a save for `app` slot `slot` of exactly the free
 * bytes less its header. Returns its write's result. */
static int full_fill(const char *app, uint32_t slot, uint32_t seed) {
    prg32_save_usage_t usage;
    prg32_save_host_usage(&usage);
    uint32_t free_bytes = usage.capacity - usage.used;
    out("  free before the fill: %lu bytes", (unsigned long)free_bytes);
    return full_write(app, slot, free_bytes - PRG32_SAVE_HEADER_SIZE, seed);
}

static void full_usage(void) {
    prg32_save_usage_t usage;
    prg32_save_stats_t st;
    prg32_save_host_usage(&usage);
    prg32_save_host_stats(&st);
    out("  usage: count %lu used %lu free %lu | compactions %lu full_deletes %lu",
        (unsigned long)usage.count, (unsigned long)usage.used,
        (unsigned long)(usage.capacity - usage.used), (unsigned long)st.compactions,
        (unsigned long)st.full_deletes);
}

static void scenario_full(void) {
    static const char *apps[] = {"app.one", "app.two", "app.three", "app.four", "app.five"};
    g_min_interval_ms = 0;   /* every write here is to another slot or a later one */

    heading("a store full to the byte");
    fresh_flash();
    g_full_count = 0;
    for (size_t a = 0; a < sizeof(apps) / sizeof(apps[0]); ++a) {
        for (uint32_t slot = 0; slot < 3; ++slot) {
            full_write(apps[a], slot, PRG32_SAVE_MAX_SIZE, (uint32_t)(10 + a * 3 + slot));
        }
    }
    CALL(full_fill("app.six", 0, 60));
    full_usage();
    state();
    g_app = "app.six";
    out("  a 0-byte save in a new slot:");
    CALL(prg32_save_write(1, 1, NULL, 0));
    out("  a smaller overwrite (the old save stays until the new one is committed):");
    g_app = "app.one";
    CALL(write_pattern(0, 10, 61));
    out("  every save intact: %d", full_all_intact(NULL));

    heading("a cartridge deletes from the full store");
    g_app = "app.one";
    CALL(prg32_save_delete(0));
    full_mark_deleted("app.one", 0);
    full_usage();
    state();
    out("  every other save intact: %d", full_all_intact(NULL));
    out("  the freed room takes a 16 KiB save:");
    CALL(full_write("app.one", 0, PRG32_SAVE_MAX_SIZE, 62));
    full_usage();

    heading("a host deletes from the full store");
    CALL(prg32_save_host_delete("app.two", 1));
    full_mark_deleted("app.two", 1);
    full_usage();
    out("  every other save intact: %d", full_all_intact(NULL));
    out("  a store with room deletes as before, with a deletion record:");
    CALL(prg32_save_host_delete("app.two", 2));
    full_mark_deleted("app.two", 2);
    full_usage();

    heading("the full store across a reboot");
    CALL(full_write("app.two", 1, PRG32_SAVE_MAX_SIZE, 63));
    CALL(full_fill("app.two", 2, 64));
    full_usage();
    reboot();
    out("  after a reboot every save intact: %d", full_all_intact(NULL));
    g_app = "app.three";
    CALL(prg32_save_delete(2));
    full_mark_deleted("app.three", 2);
    reboot();
    out("  deleted after the reboot, and again after the next: every save intact %d",
        full_all_intact(NULL));
    full_usage();

    heading("power loss: a delete from the full store");
    CALL(full_write("app.three", 2, PRG32_SAVE_MAX_SIZE, 65));
    full_usage();
    memcpy(g_snapshot, g_flash, sizeof(g_flash));
    full_save_t saved[20];
    memcpy(saved, g_full, sizeof(saved));
    g_app = "app.four";
    g_ops = 0;
    int rc = prg32_save_delete(1);
    long total = g_ops;
    out("> delete app.four slot 1: uncut -> %d, %ld flash operations", rc, total);
    long ok = 0;
    long gone = 0;
    for (long cut = 0; cut < total; ++cut) {
        memcpy(g_flash, g_snapshot, sizeof(g_flash));
        memcpy(g_full, saved, sizeof(saved));
        reboot();
        g_budget = cut;
        g_app = "app.four";
        (void)prg32_save_delete(1);
        reboot();
        full_save_t *target = NULL;
        for (int i = 0; i < g_full_count; ++i) {
            if (strcmp(g_full[i].app, "app.four") == 0 && g_full[i].slot == 1) {
                target = &g_full[i];
            }
        }
        g_app = "app.four";
        int old = reads_pattern(1, target->size, target->seed);
        int deleted = prg32_save_exists(1) == 0;
        int others = full_all_intact(target);
        /* The store works afterwards: the slot deletes (if still there) and
         * takes a save again. full_all_intact() changed the application. */
        g_app = "app.four";
        int later = (deleted || prg32_save_delete(1) == 0) &&
                    write_pattern(1, 100, 66) == 0 && reads_pattern(1, 100, 66);
        gone += deleted;
        ok += (old || deleted) && others && later;
        if (!((old || deleted) && others && later)) {
            out("  cut %ld: old %d deleted %d others %d later %d", cut, old, deleted, others, later);
        }
    }
    out("  cuts %ld: recovered %ld; the save kept after %ld, gone after %ld (the new bank's"
        " header is the last operation)", total, ok, total - gone, gone);
    out("  NOR misuse (writes over unerased bytes): %ld", g_unerased_writes);
}

static void scenario_skip(void) {
    static uint8_t container[sizeof(save_header_t) + PRG32_SAVE_MAX_SIZE];
    uint32_t n;

    heading("a write equal to the stored save programs nothing");
    fresh_flash();
    g_app = "org.example.skip";
    SKIP("write slot 0 (1000 bytes, schema 5, pattern 5)", write_pattern(0, 1000, 5));
    SKIP("the same write again", write_pattern(0, 1000, 5));
    SKIP("and again", write_pattern(0, 1000, 5));
    out("  slot 0 reads the pattern: %d", reads_pattern(0, 1000, 5));
    prg32_save_info_t info;
    CALL(prg32_save_info(0, &info));
    out("  slot 0: size %lu schema %lu sequence %lu", (unsigned long)info.size,
        (unsigned long)info.schema, (unsigned long)info.sequence);

    heading("any difference writes");
    pattern(g_data, 1000, 5);
    g_data[999] ^= 1u;
    SKIP("the last byte changed", prg32_save_write(0, 5, g_data, 1000));
    pattern(g_data, 1000, 5);
    SKIP("the original bytes again (stored: the changed ones)", prg32_save_write(0, 5, g_data, 1000));
    SKIP("the same bytes under schema 6", prg32_save_write(0, 6, g_data, 1000));
    SKIP("one byte shorter", prg32_save_write(0, 6, g_data, 999));
    SKIP("the same 999 bytes in slot 1", prg32_save_write(1, 6, g_data, 999));
    SKIP("slot 1 again", prg32_save_write(1, 6, g_data, 999));

    heading("an empty save");
    SKIP("write slot 2 empty", prg32_save_write(2, 1, NULL, 0));
    SKIP("write slot 2 empty again", prg32_save_write(2, 1, NULL, 0));
    SKIP("empty, schema 2", prg32_save_write(2, 2, NULL, 0));

    heading("a deleted save is written again");
    SKIP("delete slot 2", prg32_save_delete(2));
    SKIP("write slot 2 empty, schema 2, after the delete", prg32_save_write(2, 2, NULL, 0));

    heading("the largest save");
    SKIP("write slot 3 (16 KiB, pattern 9)", write_pattern(3, PRG32_SAVE_MAX_SIZE, 9));
    SKIP("the same 16 KiB again", write_pattern(3, PRG32_SAVE_MAX_SIZE, 9));
    pattern(g_data, PRG32_SAVE_MAX_SIZE, 9);
    g_data[PRG32_SAVE_MAX_SIZE / 2u] ^= 0x80u;
    SKIP("one bit changed in the middle", prg32_save_write(3, 9, g_data, PRG32_SAVE_MAX_SIZE));

    heading("other applications are told apart");
    g_app = "org.example.skip2";
    SKIP("another application writes slot 0, pattern 5", write_pattern(0, 1000, 5));
    SKIP("and again", write_pattern(0, 1000, 5));
    g_app = "org.example.skip";

    heading("imports: equal schema, timestamp and payload are skipped");
    n = skip_container(container, 4, 7, 1234, 500, 11);
    import_case("slot 4, timestamp 1234", container, n);
    skip_case("after the import", 0);
    import_case("the same container again", container, n);
    skip_case("after the second import", 0);
    n = skip_container(container, 4, 7, 1235, 500, 11);
    import_case("the same payload, timestamp 1235", container, n);
    skip_case("after the third import", 0);
    pattern(g_data, 500, 11);
    SKIP("a cartridge write of that payload (timestamp 0)", prg32_save_write(4, 7, g_data, 500));

    heading("a repeated write never compacts");
    uint32_t refused = 0;
    for (uint32_t i = 0; i < 200; ++i) {
        refused += write_pattern(5, PRG32_SAVE_MAX_SIZE, 77) != 0 ? 1u : 0u;
    }
    out("  200 writes of the same 16 KiB to slot 5, %lu refused", (unsigned long)refused);
    skip_case("after them", 0);
    out("  slot 5 reads the pattern: %d", reads_pattern(5, PRG32_SAVE_MAX_SIZE, 77));

    heading("after a reboot the stored save is still compared");
    reboot();
    SKIP("slot 5 again, after the reboot", write_pattern(5, PRG32_SAVE_MAX_SIZE, 77));

    heading("a failing read counts as different: the write goes ahead");
    /* The write reads the slot's header to find it, then the header and the
     * payload to compare: the third read, the payload's first chunk, fails. */
    g_read_fail_at = 2;
    SKIP("slot 5 again, the comparison's payload read failing", write_pattern(5, PRG32_SAVE_MAX_SIZE, 77));
    g_read_fail_at = -1;
    out("  slot 5 reads the pattern: %d", reads_pattern(5, PRG32_SAVE_MAX_SIZE, 77));
    state();
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s <out_dir>\n", argv[0]);
        return 2;
    }
    g_out_dir = argv[1];
    char path[1024];
    snprintf(path, sizeof(path), "%s/save_transfer.txt", argv[1]);
    FILE *transfer = fopen(path, "w");
    snprintf(path, sizeof(path), "%s/save_store.txt", argv[1]);
    g_out = fopen(path, "w");
    if (!g_out || !transfer) {
        perror(path);
        return 1;
    }
    prg32_save_init();
    g_min_interval_ms = 0;   /* the traces before increment 12 */

    FILE *store = g_out;
    g_out = transfer;
    out("# Golden save transfer trace (tests/golden/harness_save.c): prg32_save_host.h,");
    out("# the calls behind the device protocol's SAVE_LIST, SAVE_EXPORT, SAVE_IMPORT, SAVE_DELETE.");
    scenario_transfer_no_partition();
    g_out = store;

    out("# Golden save trace (tests/golden/harness_save.c)");
    out("# Partition \"saves\": 512 KiB, 4 KiB sectors, two banks of 256 KiB.");
    scenario_unavailable();
    scenario_basics();
    scenario_quota_and_full();
    scenario_compaction();
    scenario_damage();
    scenario_power_loss();
    fclose(store);

    g_out = transfer;
    scenario_transfer_basics();
    scenario_transfer_invalid();
    scenario_transfer_limits();
    scenario_transfer_copy();
    scenario_transfer_power_loss();
    fclose(g_out);

    snprintf(path, sizeof(path), "%s/save_counters.txt", argv[1]);
    g_out = fopen(path, "w");
    if (!g_out) {
        perror(path);
        return 1;
    }
    out("# Golden save counter trace (tests/golden/harness_save.c): prg32_save_host_stats(),");
    out("# the store counters behind SAVE_LIST's \"store\" and GET /api/saves. Clock: 1 us per");
    out("# flash operation and per read.");
    scenario_counters();
    fclose(g_out);

    snprintf(path, sizeof(path), "%s/save_skip.txt", argv[1]);
    g_out = fopen(path, "w");
    if (!g_out) {
        perror(path);
        return 1;
    }
    out("# Golden trace of writes equal to the stored save (tests/golden/harness_save.c,");
    out("# Phase F increment 11): taken without a flash write, counted as `skipped`.");
    scenario_skip();
    fclose(g_out);

    snprintf(path, sizeof(path), "%s/save_interval.txt", argv[1]);
    g_out = fopen(path, "w");
    if (!g_out) {
        perror(path);
        return 1;
    }
    out("# Golden trace of the minimum time between a cartridge's changed writes of a slot");
    out("# (tests/golden/harness_save.c, Phase F increment 12): PRG32_SAVE_ERR_BUSY and `busy`.");
    scenario_interval();
    fclose(g_out);

    snprintf(path, sizeof(path), "%s/save_full.txt", argv[1]);
    g_out = fopen(path, "w");
    if (!g_out) {
        perror(path);
        return 1;
    }
    out("# Golden trace of a store full to the byte (tests/golden/harness_save.c, Phase F");
    out("# increment 15): a delete with no room for its record leaves the save out of a");
    out("# compaction, counted as `full_deletes`, and a power cut leaves the save or none.");
    scenario_full();
    fclose(g_out);
    return 0;
}
