/* Golden cartridge storage trace: drives the real cartridge runtime
 * (components/prg32/prg32_cart.c) on a host, over RAM-backed flash.
 *
 * The eight cartridge partitions are RAM buffers with NOR flash rules: an
 * erase sets whole 4 KiB sectors to 0xff, and a write can only clear bits.
 * NVS is an in-memory key/value store. Every flash, NVS, audio, and runtime
 * hook call is written to the trace, with the result and error text of every
 * cartridge call, so the trace freezes both what the runtime answers and
 * which storage operations it issues. Faults (a failing erase, write, map,
 * a full NVS, a missing partition) are injected where the runtime has an
 * error path for them.
 *
 * Cartridge code never runs: the entry points are host addresses of RISC-V
 * code, so only the calls that refuse to run are exercised.
 *
 * Usage: harness_cart <out_dir>
 * Writes <out_dir>/cart_storage.txt. */
#include "prg32.h"
#include "esp_partition.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FILE *g_out;

static void out(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_out, fmt, ap);
    va_end(ap);
    fputc('\n', g_out);
}

/* ---- RAM-backed flash: the partition table of profiles/partitions_prg32.csv ---- */

#define SLOT_SIZE (128u * 1024u)
#define SECTOR_SIZE 4096u

static uint8_t g_flash[PRG32_CART_SLOT_COUNT][SLOT_SIZE];
static esp_partition_t g_parts[PRG32_CART_SLOT_COUNT];
static unsigned g_missing_mask;   /* partitions find_first does not find */
static int g_fail_erase;          /* fail the next N erases */
static int g_fail_write;          /* fail the next N writes */
static int g_fail_mmap;           /* fail the next N maps */
static int g_live_maps;
static uint32_t g_next_map = 1;

/* The maps as ESP-IDF keeps them (spi_flash_mmap, IDF 5.4): mapping a range
 * that an earlier, still live map already covers returns that map's address
 * with a handle that owns nothing, and unmapping the owner removes the flash
 * from every view of it. */
#define MAX_MAPS 64
typedef struct {
    uint32_t handle;
    int slot;
    size_t offset;
    size_t size;
    bool owner;
    bool live;
} map_record_t;
static map_record_t g_maps[MAX_MAPS];

/* The AUDIO block the engine was given, while its assets are loaded. */
static const uint8_t *g_audio_block;
static size_t g_audio_block_size;
static bool g_audio_unmapped; /* set when that block lost its mapping: exit 4 */

static map_record_t *live_owner_covering(int slot, size_t offset, size_t size) {
    for (int m = 0; m < MAX_MAPS; ++m) {
        map_record_t *r = &g_maps[m];
        if (r->live && r->owner && r->slot == slot && offset >= r->offset &&
            offset + size <= r->offset + r->size) {
            return r;
        }
    }
    return NULL;
}

static map_record_t *new_record(void) {
    for (int m = 0; m < MAX_MAPS; ++m) {
        if (!g_maps[m].live) {
            return &g_maps[m];
        }
    }
    fprintf(stderr, "harness_cart: more than %d live maps\n", MAX_MAPS);
    exit(4);
}

static int part_index(const esp_partition_t *part) {
    for (int i = 0; i < PRG32_CART_SLOT_COUNT; ++i) {
        if (part == &g_parts[i]) {
            return i;
        }
    }
    return -1;
}

const esp_partition_t *esp_partition_find_first(esp_partition_type_t type,
                                                esp_partition_subtype_t subtype,
                                                const char *label) {
    for (int i = 0; i < PRG32_CART_SLOT_COUNT; ++i) {
        if (type == ESP_PARTITION_TYPE_DATA && subtype == g_parts[i].subtype &&
            strcmp(label, g_parts[i].label) == 0) {
            int missing = (g_missing_mask >> i) & 1u;
            out("  flash find %s -> %s", label, missing ? "none" : "found");
            return missing ? NULL : &g_parts[i];
        }
    }
    out("  flash find %s -> none", label);
    return NULL;
}

esp_err_t esp_partition_read(const esp_partition_t *part, size_t offset, void *dst, size_t size) {
    int i = part_index(part);
    if (i < 0 || offset > part->size || size > part->size - offset) {
        out("  flash read bad args");
        return ESP_ERR_INVALID_SIZE;
    }
    memcpy(dst, &g_flash[i][offset], size);
    return ESP_OK;
}

esp_err_t esp_partition_write(const esp_partition_t *part, size_t offset, const void *src, size_t size) {
    int i = part_index(part);
    if (i < 0 || offset > part->size || size > part->size - offset) {
        out("  flash write %s bad args", part ? part->label : "?");
        return ESP_ERR_INVALID_SIZE;
    }
    if (g_fail_write > 0) {
        g_fail_write--;
        out("  flash write %s 0x%05zx+%zu -> FAIL", part->label, offset, size);
        return ESP_FAIL;
    }
    const uint8_t *bytes = src;
    size_t cleared_only = 1;
    for (size_t n = 0; n < size; ++n) {
        if ((bytes[n] & ~g_flash[i][offset + n]) != 0) {
            cleared_only = 0;  /* NOR flash cannot set a bit without an erase */
        }
        g_flash[i][offset + n] &= bytes[n];
    }
    out("  flash write %s 0x%05zx+%zu%s", part->label, offset, size,
        cleared_only ? "" : " (over unerased bytes)");
    return ESP_OK;
}

esp_err_t esp_partition_erase_range(const esp_partition_t *part, size_t offset, size_t size) {
    int i = part_index(part);
    if (i < 0 || offset % SECTOR_SIZE || size % SECTOR_SIZE || offset > part->size ||
        size > part->size - offset) {
        out("  flash erase %s 0x%05zx+0x%zx -> INVALID", part ? part->label : "?", offset, size);
        return ESP_ERR_INVALID_ARG;
    }
    if (g_fail_erase > 0) {
        g_fail_erase--;
        out("  flash erase %s 0x%05zx+0x%zx -> FAIL", part->label, offset, size);
        return ESP_FAIL;
    }
    memset(&g_flash[i][offset], 0xff, size);
    out("  flash erase %s 0x%05zx+0x%zx", part->label, offset, size);
    return ESP_OK;
}

esp_err_t esp_partition_mmap(const esp_partition_t *part, size_t offset, size_t size,
                             esp_partition_mmap_memory_t memory, const void **out_ptr,
                             esp_partition_mmap_handle_t *out_handle) {
    int i = part_index(part);
    if (i < 0 || memory != ESP_PARTITION_MMAP_DATA || offset > part->size ||
        size > part->size - offset) {
        out("  flash mmap bad args");
        return ESP_ERR_INVALID_ARG;
    }
    if (g_fail_mmap > 0) {
        g_fail_mmap--;
        out("  flash mmap %s 0x%05zx+%zu -> FAIL", part->label, offset, size);
        return ESP_FAIL;
    }
    *out_ptr = &g_flash[i][offset];
    *out_handle = g_next_map++;
    g_live_maps++;
    map_record_t *covering = live_owner_covering(i, offset, size);
    map_record_t *record = new_record();
    *record = (map_record_t){*out_handle, i, offset, size, covering == NULL, true};
    if (covering) {
        out("  flash mmap %s 0x%05zx+%zu -> map%u (already mapped by map%u: owns nothing)",
            part->label, offset, size, (unsigned)*out_handle, (unsigned)covering->handle);
    } else {
        out("  flash mmap %s 0x%05zx+%zu -> map%u", part->label, offset, size,
            (unsigned)*out_handle);
    }
    return ESP_OK;
}

void esp_partition_munmap(esp_partition_mmap_handle_t handle) {
    g_live_maps--;
    out("  flash munmap map%u", (unsigned)handle);
    for (int m = 0; m < MAX_MAPS; ++m) {
        map_record_t *r = &g_maps[m];
        if (!r->live || r->handle != handle) {
            continue;
        }
        r->live = false;
        const uint8_t *start = &g_flash[r->slot][r->offset];
        if (r->owner && g_audio_block && g_audio_block >= start &&
            g_audio_block < start + r->size &&
            !live_owner_covering(r->slot, (size_t)(g_audio_block - g_flash[r->slot]),
                                 g_audio_block_size)) {
            out("  !! the loaded AUDIO block is no longer mapped");
            g_audio_unmapped = true;
        }
    }
}

/* ---- In-memory NVS ---- */

#define NVS_MAX 8

typedef struct {
    char ns[16];
    char key[16];
    uint8_t value;
    int used;
} nvs_entry_t;

static nvs_entry_t g_nvs[NVS_MAX];
static char g_nvs_namespaces[NVS_MAX][16];
static char g_open_ns[4][16];
static int g_nvs_init_full;   /* the next nvs_flash_init reports a full store */

esp_err_t nvs_flash_init(void) {
    if (g_nvs_init_full) {
        g_nvs_init_full = 0;
        out("  nvs init -> NO_FREE_PAGES");
        return ESP_ERR_NVS_NO_FREE_PAGES;
    }
    out("  nvs init");
    return ESP_OK;
}

esp_err_t nvs_flash_erase(void) {
    memset(g_nvs, 0, sizeof(g_nvs));
    memset(g_nvs_namespaces, 0, sizeof(g_nvs_namespaces));
    out("  nvs erase");
    return ESP_OK;
}

static int namespace_exists(const char *name) {
    for (int i = 0; i < NVS_MAX; ++i) {
        if (strcmp(g_nvs_namespaces[i], name) == 0) {
            return 1;
        }
    }
    return 0;
}

esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *out_handle) {
    /* As in ESP-IDF, a read-only open of a namespace never written fails. */
    if (!namespace_exists(name)) {
        if (mode == NVS_READONLY) {
            out("  nvs open %s ro -> NOT_FOUND", name);
            return ESP_ERR_NVS_NOT_FOUND;
        }
        for (int i = 0; i < NVS_MAX; ++i) {
            if (g_nvs_namespaces[i][0] == '\0') {
                snprintf(g_nvs_namespaces[i], sizeof(g_nvs_namespaces[i]), "%s", name);
                break;
            }
        }
    }
    for (int h = 1; h < 4; ++h) {
        if (g_open_ns[h][0] == '\0') {
            snprintf(g_open_ns[h], sizeof(g_open_ns[h]), "%s", name);
            *out_handle = (nvs_handle_t)h;
            out("  nvs open %s %s", name, mode == NVS_READONLY ? "ro" : "rw");
            return ESP_OK;
        }
    }
    out("  nvs open %s: no free handle", name);
    return ESP_FAIL;
}

static nvs_entry_t *nvs_find(nvs_handle_t handle, const char *key) {
    for (int i = 0; i < NVS_MAX; ++i) {
        if (g_nvs[i].used && strcmp(g_nvs[i].ns, g_open_ns[handle]) == 0 &&
            strcmp(g_nvs[i].key, key) == 0) {
            return &g_nvs[i];
        }
    }
    return NULL;
}

esp_err_t nvs_get_u8(nvs_handle_t handle, const char *key, uint8_t *value) {
    nvs_entry_t *entry = nvs_find(handle, key);
    if (!entry) {
        out("  nvs get_u8 %s -> NOT_FOUND", key);
        return ESP_ERR_NVS_NOT_FOUND;
    }
    *value = entry->value;
    out("  nvs get_u8 %s -> %u", key, (unsigned)entry->value);
    return ESP_OK;
}

esp_err_t nvs_set_u8(nvs_handle_t handle, const char *key, uint8_t value) {
    nvs_entry_t *entry = nvs_find(handle, key);
    for (int i = 0; !entry && i < NVS_MAX; ++i) {
        if (!g_nvs[i].used) {
            entry = &g_nvs[i];
            entry->used = 1;
            snprintf(entry->ns, sizeof(entry->ns), "%s", g_open_ns[handle]);
            snprintf(entry->key, sizeof(entry->key), "%s", key);
        }
    }
    entry->value = value;
    out("  nvs set_u8 %s %u", key, (unsigned)value);
    return ESP_OK;
}

esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key) {
    nvs_entry_t *entry = nvs_find(handle, key);
    if (!entry) {
        out("  nvs erase_key %s -> NOT_FOUND", key);
        return ESP_ERR_NVS_NOT_FOUND;
    }
    entry->used = 0;
    out("  nvs erase_key %s", key);
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t handle) {
    out("  nvs commit %s", g_open_ns[handle]);
    return ESP_OK;
}

void nvs_close(nvs_handle_t handle) {
    g_open_ns[handle][0] = '\0';
}

/* The controller harness's u16 calls are not used by the cartridge runtime. */
esp_err_t nvs_get_u16(nvs_handle_t handle, const char *key, uint16_t *value) {
    (void)handle; (void)key; (void)value;
    return ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_set_u16(nvs_handle_t handle, const char *key, uint16_t value) {
    (void)handle; (void)key; (void)value;
    return ESP_FAIL;
}

/* ---- FreeRTOS: one task, a recursive lock whose depth is checked ---- */

static int g_lock_depth;
static int g_lock_token;

SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void) { return &g_lock_token; }

BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t mutex, TickType_t ticks) {
    (void)mutex; (void)ticks;
    g_lock_depth++;
    return pdTRUE;
}

BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t mutex) {
    (void)mutex;
    g_lock_depth--;
    return pdTRUE;
}

static int g_main_task;
TaskHandle_t xTaskGetCurrentTaskHandle(void) { return &g_main_task; }

/* ---- Runtime hooks the cartridge runtime calls ---- */

const prg32_abi_table_t prg32_abi_table = {
    .magic = PRG32_ABI_MAGIC,
    .abi_major = PRG32_CART_ABI_MAJOR,
    .abi_hash = PRG32_ABI_HASH,
    .provided_features = PRG32_FEATURE_AUDIO | PRG32_FEATURE_WIFI |
                         PRG32_FEATURE_MULTIPLAYER | PRG32_FEATURE_METRICS |
                         PRG32_FEATURE_AUDIO_PLUS | PRG32_FEATURE_KEYBOARD |
                         PRG32_FEATURE_TILEMAP | PRG32_FEATURE_PLATFORMER |
                         PRG32_FEATURE_SPRITES,
};

void prg32_audio_stop_all(void) { out("  audio stop_all"); }
/* The audio stress test (Phase D increment 17) never runs in the harness;
 * silent, so that the cartridge trace is unchanged. */
void prg32_audio_stress_abort(void) {}
void prg32_audio_clear_assets(void) {
    out("  audio clear_assets");
    g_audio_block = NULL;
}
int prg32_audio_load_block(const void *block, size_t block_size) {
    out("  audio load_block %zu", block_size);
    g_audio_block = block;
    g_audio_block_size = block_size;
    return 0;
}
int prg32_perf_abort(void) { out("  perf abort"); return 0; }
int prg32_multiplayer_leave(void) { out("  multiplayer leave"); return 0; }
void prg32_key_clear(void) { out("  keys clear"); }
void prg32_mouse_clear(void) { out("  mouse clear"); }
void prg32_sd_files_close_all(void) { out("  sd files close"); }
void prg32_port_exec_sync(void *code, size_t size) {
    out("  port exec_sync %s+%zu",
        (uintptr_t)code == prg32_cart_load_addr() ? "exec" : "?", size);
}
void prg32_port_log_caps(void) { out("  port log_caps"); }
/* Not traced: added with ABI 1.21, after the vectors were recorded. No trace
 * runs a cartridge from the card. */
void prg32_web_cancel(void) {}
int prg32_sd_cart_load(const char *file, void **out, size_t *out_size) {
    (void)file; (void)out; (void)out_size;
    return PRG32_SD_ERR_UNAVAILABLE;
}
const char *prg32_sd_last_error(void) { return "no card"; }
/* Not traced: the vectors were recorded before the loader called it
 * (Phase A increment 6), and on ESP32-C6 and QEMU it does nothing. */
void prg32_port_exec_prepare(void *code, size_t size) { (void)code; (void)size; }

/* ---- Cartridge images ---- */

static uint32_t crc32(const uint8_t *data, size_t len) {
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xedb88320u & -(crc & 1u));
        }
    }
    return ~crc;
}

typedef struct {
    const char *name;
    uint32_t code_size;
    uint32_t mem_size;
    uint32_t audio_bytes;   /* AUDIO block size, 0 for none */
    uint32_t meta_bytes;    /* META TLV payload, 0 for no trailer */
    int legacy;             /* legacy v1 header with an absolute load address */
    uint8_t seed;
} image_spec_t;

static uint8_t g_image[PRG32_CART_MAX_SIZE + 64];

/* Build a valid image in g_image and return its size. */
static size_t make_image(const image_spec_t *spec) {
    memset(g_image, 0, sizeof(g_image));
    size_t header_size = spec->legacy ? sizeof(prg32_cart_header_t)
                                      : sizeof(prg32_cart_header_v2_t);
    prg32_cart_header_v2_t *h = (prg32_cart_header_v2_t *)g_image;
    memcpy(h->magic, PRG32_CART_MAGIC, 4);
    h->abi_major = PRG32_CART_ABI_MAJOR;
    h->abi_minor = PRG32_CART_ABI_MINOR;
    h->header_size = (uint16_t)header_size;
    h->code_size = spec->code_size;
    h->mem_size = spec->mem_size;
    h->init_offset = 0;
    h->update_offset = spec->code_size >= 8 ? 4 : 0;
    h->draw_offset = spec->code_size >= 8 ? spec->code_size - 4 : 0;
    snprintf(h->name, sizeof(h->name), "%s", spec->name);
    if (spec->legacy) {
        h->load_addr = (uint32_t)prg32_cart_load_addr();
    } else {
        h->load_addr = PRG32_CART_LOAD_ADDR;
        h->flags = PRG32_CART_FLAG_ABI_TABLE;
        h->abi_hash = PRG32_ABI_HASH;
        h->required_features = PRG32_FEATURE_AUDIO;
        h->import_model = PRG32_IMPORT_MODEL_ABI_TABLE;
    }
    uint8_t *code = g_image + header_size;
    for (uint32_t i = 0; i < spec->code_size; ++i) {
        code[i] = (uint8_t)(spec->seed + i * 7u);
    }
    h->payload_crc32 = crc32(code, spec->code_size);
    size_t size = header_size + spec->code_size;
    if (spec->audio_bytes) {
        prg32_audio_block_header_t *audio = (prg32_audio_block_header_t *)(g_image + size);
        memcpy(audio->magic, PRG32_AUDIO_BLOCK_MAGIC, 4);
        audio->header_size = sizeof(*audio);
        audio->block_size = spec->audio_bytes;
        for (uint32_t i = sizeof(*audio); i < spec->audio_bytes; ++i) {
            g_image[size + i] = (uint8_t)(i * 3u);
        }
        h->flags |= PRG32_CART_FLAG_AUDIO_BLOCK;
        size += spec->audio_bytes;
    }
    if (spec->meta_bytes) {
        uint8_t *meta = g_image + size;
        uint32_t trailer = 16u + 8u + spec->meta_bytes;
        memcpy(meta, PRG32_CART_META_MAGIC, 9);
        meta[9] = PRG32_CART_META_VERSION;
        meta[10] = 1;  /* one entry, little-endian */
        meta[11] = 0;
        memcpy(meta + 12, &trailer, 4);
        memcpy(meta + 16, PRG32_CART_META_BLOCK_META, 4);
        memcpy(meta + 20, &spec->meta_bytes, 4);
        memset(meta + 24, 'm', spec->meta_bytes);
        size += trailer;
    }
    return size;
}

/* ---- Trace helpers ---- */

static void check_lock(void) {
    if (g_lock_depth != 0) {
        out("  LOCK DEPTH %d", g_lock_depth);
        g_lock_depth = 0;
    }
}

static void result(const char *call, int rc) {
    check_lock();
    out("%s -> %d \"%s\"", call, rc, prg32_cart_last_error());
}

static void print_info(const char *label, const prg32_cart_info_t *info) {
    out("%s slot=%u %s name=\"%s\" code=%u mem=%u audio_size=%u flags=0x%x "
        "loaded=%u stored=%u audio=%u gen=%u exec=%s",
        label, (unsigned)info->slot, info->slot_name, info->name,
        (unsigned)info->code_size, (unsigned)info->mem_size,
        (unsigned)info->audio_size, (unsigned)info->flags,
        (unsigned)info->loaded, (unsigned)info->stored, (unsigned)info->audio,
        (unsigned)info->generation,
        info->load_addr == (uint32_t)prg32_cart_load_addr() ? "yes" : "no");
}

static void slot_infos(void) {
    for (uint8_t slot = 0; slot < PRG32_CART_SLOT_COUNT; ++slot) {
        prg32_cart_info_t info;
        int rc = prg32_cart_get_slot_info(slot, &info);
        check_lock();
        if (rc != 0) {
            out("slot_info %u -> %d", (unsigned)slot, rc);
        } else {
            print_info("slot_info", &info);
        }
    }
}

static void current_info(void) {
    prg32_cart_info_t info;
    int rc = prg32_cart_get_info(&info);
    check_lock();
    if (rc != 0) {
        out("info -> %d", rc);
    } else {
        print_info("info", &info);
    }
}

static void summary(void) {
    out("stored_count -> %d", prg32_cart_stored_count());
    out("default_slot -> %d", prg32_cart_default_slot());
    check_lock();
    out("loaded=%d generation=%u live_maps=%d", prg32_cart_is_loaded(),
        (unsigned)prg32_cart_generation(), g_live_maps);
}

/* FNV-1a of each slot, so the bytes left in flash are part of the trace.
 * The header's load_addr is left out: a legacy image holds the host address
 * of the execution window there, which changes from run to run. */
static void flash_digest(void) {
    const size_t addr_at = offsetof(prg32_cart_header_t, load_addr);
    for (int i = 0; i < PRG32_CART_SLOT_COUNT; ++i) {
        uint64_t hash = 0xcbf29ce484222325ull;
        size_t used = 0;
        for (size_t n = 0; n < SLOT_SIZE; ++n) {
            if (n < addr_at || n >= addr_at + sizeof(uint32_t)) {
                hash = (hash ^ g_flash[i][n]) * 0x100000001b3ull;
            }
            if (g_flash[i][n] != 0xff) {
                used = n + 1;
            }
        }
        out("flash %s fnv1a=%016llx last_written=%zu", g_parts[i].label,
            (unsigned long long)hash, used);
    }
}

#define CALL(expr) do { out("> " #expr); result(#expr, (expr)); } while (0)

static void heading(const char *name) {
    out("");
    out("== %s", name);
}

/* ---- Scenarios ---- */

static const image_spec_t k_small = {"small", 64, 256, 0, 0, 0, 0x10};
static const image_spec_t k_meta = {"with-meta", 1000, 2048, 0, 40, 0, 0x20};
static const image_spec_t k_audio = {"with-audio", 2048, 4096, 600, 24, 0, 0x30};
static const image_spec_t k_large = {"large", 60000, 65536, 0, 0, 0, 0x40};
static const image_spec_t k_legacy = {"legacy", 128, 128, 0, 0, 1, 0x50};

typedef void (*corrupt_t)(size_t *size);

static prg32_cart_header_v2_t *hdr(void) { return (prg32_cart_header_v2_t *)g_image; }
static void bad_magic(size_t *s) { (void)s; hdr()->magic[0] = 'X'; }
static void bad_abi_major(size_t *s) { (void)s; hdr()->abi_major = 9; }
static void bad_header_size(size_t *s) { (void)s; hdr()->header_size = 8; }
static void bad_hash(size_t *s) { (void)s; hdr()->abi_hash = 0x12345678u; }
static void bad_feature(size_t *s) { (void)s; hdr()->required_features = 1u << 30; }
static void bad_import(size_t *s) { (void)s; hdr()->import_model = 7; }
static void bad_abi_flag(size_t *s) { (void)s; hdr()->flags &= (uint16_t)~PRG32_CART_FLAG_ABI_TABLE; }
static void bad_legacy_addr(size_t *s) { (void)s; hdr()->header_size = sizeof(prg32_cart_header_t); }
static void too_large(size_t *s) { *s = PRG32_CART_MAX_SIZE + 16u; }
static void bad_mem(size_t *s) { (void)s; hdr()->mem_size = hdr()->code_size - 1; }
static void truncated(size_t *s) { *s = hdr()->header_size + hdr()->code_size - 1; }
static void bad_offset(size_t *s) { (void)s; hdr()->draw_offset = hdr()->code_size; }
static void odd_offset(size_t *s) { (void)s; hdr()->update_offset = 5; }
static void bad_crc(size_t *s) { (void)s; g_image[hdr()->header_size + 3] ^= 0x01; }
static void audio_cut(size_t *s) { *s = hdr()->header_size + hdr()->code_size + 8; }
static void audio_magic(size_t *s) { (void)s; g_image[hdr()->header_size + hdr()->code_size] = 'X'; }
static void tiny(size_t *s) { *s = 16; }

static const struct {
    const char *name;
    const image_spec_t *spec;
    corrupt_t corrupt;
} k_invalid[] = {
    {"image smaller than a header", &k_small, tiny},
    {"bad magic", &k_small, bad_magic},
    {"ABI major", &k_small, bad_abi_major},
    {"header size", &k_small, bad_header_size},
    {"ABI hash", &k_small, bad_hash},
    {"missing feature", &k_small, bad_feature},
    {"import model", &k_small, bad_import},
    {"ABI flag", &k_small, bad_abi_flag},
    {"legacy absolute load address", &k_small, bad_legacy_addr},
    {"too large", &k_small, too_large},
    {"code larger than memory", &k_small, bad_mem},
    {"truncated payload", &k_small, truncated},
    {"entry offset outside code", &k_small, bad_offset},
    {"odd entry offset", &k_small, odd_offset},
    {"payload CRC", &k_small, bad_crc},
    {"AUDIO block truncated", &k_audio, audio_cut},
    {"AUDIO block magic", &k_audio, audio_magic},
};

static void scenario_boot(void) {
    heading("boot: cart7 partition missing, empty flash, empty NVS");
    g_missing_mask = 1u << 7;
    out("> prg32_cart_init()");
    prg32_cart_init();
    result("prg32_cart_init()", 0);
    summary();
    current_info();
    CALL(prg32_cart_select_stored());
    CALL(prg32_cart_select_default());
    CALL(prg32_cart_load_stored());
    CALL(prg32_cart_call_init());
    CALL(prg32_cart_call_update());
    CALL(prg32_cart_call_draw());
}

static void scenario_store(void) {
    heading("store into slots");
    size_t size = make_image(&k_meta);
    CALL(prg32_cart_store_slot(0, g_image, size));
    size = make_image(&k_audio);
    CALL(prg32_cart_store_slot(1, g_image, size));
    size = make_image(&k_legacy);
    CALL(prg32_cart_store_slot(4, g_image, size));
    size = make_image(&k_small);
    CALL(prg32_cart_store_slot(8, g_image, size));
    CALL(prg32_cart_store_slot(7, g_image, size));
    CALL(prg32_cart_store_slot(3, NULL, size));
    CALL(prg32_cart_store_slot(3, g_image, 8));
    summary();
    slot_infos();

    heading("store refuses invalid images");
    for (size_t i = 0; i < sizeof(k_invalid) / sizeof(k_invalid[0]); ++i) {
        size = make_image(k_invalid[i].spec);
        k_invalid[i].corrupt(&size);
        out("> store_slot(5, %s)", k_invalid[i].name);
        result("store_slot", prg32_cart_store_slot(5, g_image, size));
    }
    summary();
}

static void scenario_faults(void) {
    heading("store with flash faults");
    size_t size = make_image(&k_small);
    g_fail_erase = 1;
    CALL(prg32_cart_store_slot(5, g_image, size));
    g_fail_write = 1;
    CALL(prg32_cart_store_slot(5, g_image, size));
    summary();
    g_fail_erase = 1;
    CALL(prg32_cart_erase_slot(5));
}

static void scenario_select(void) {
    heading("select and load from flash");
    CALL(prg32_cart_select_slot(1));
    current_info();
    CALL(prg32_cart_select_slot(0));
    current_info();
    CALL(prg32_cart_select_slot(4));
    CALL(prg32_cart_select_slot(2));
    current_info();
    CALL(prg32_cart_select_slot(8));
    g_fail_mmap = 1;
    CALL(prg32_cart_select_slot(1));
    CALL(prg32_cart_select_stored());
    summary();
    slot_infos();

    heading("run the loaded slot again (its flash is mapped already)");
    CALL(prg32_cart_select_slot(1));
    CALL(prg32_cart_select_slot(1));
    current_info();

    heading("rewrite the slot the loaded cartridge is mapped from");
    CALL(prg32_cart_select_slot(1));
    size_t size = make_image(&k_small);
    CALL(prg32_cart_store_slot(1, g_image, size));
    current_info();
    summary();
}

static void scenario_stream(void) {
    heading("stream a large image into slot 2");
    size_t size = make_image(&k_large);
    CALL(prg32_cart_stream_begin(2, size));
    for (size_t offset = 0; offset < size; offset += 16384) {
        size_t len = size - offset < 16384 ? size - offset : 16384;
        out("> stream_write(2, 0x%zx, %zu)", offset, len);
        result("stream_write", prg32_cart_stream_write(2, offset, g_image + offset, len));
    }
    CALL(prg32_cart_stream_end(2, size));
    summary();

    heading("stream a small image over it: partial erase");
    size = make_image(&k_meta);
    CALL(prg32_cart_stream_begin(2, size));
    CALL(prg32_cart_stream_write(2, 0, g_image, size));
    CALL(prg32_cart_stream_end(2, size));
    CALL(prg32_cart_stream_end(2, size + 4));

    heading("stream errors");
    CALL(prg32_cart_stream_begin(8, 100));
    CALL(prg32_cart_stream_begin(7, 100));
    CALL(prg32_cart_stream_begin(3, 0));
    CALL(prg32_cart_stream_begin(3, SLOT_SIZE + 1));
    CALL(prg32_cart_stream_write(3, 0, NULL, 4));
    CALL(prg32_cart_stream_write(3, SLOT_SIZE - 2, g_image, 4));
    CALL(prg32_cart_stream_write(7, 0, g_image, 4));
    g_fail_erase = 1;
    CALL(prg32_cart_stream_begin(3, size));
    CALL(prg32_cart_stream_begin(3, size));
    g_fail_write = 1;
    CALL(prg32_cart_stream_write(3, 0, g_image, size));
    CALL(prg32_cart_stream_end(3, size));

    heading("an upload that stops halfway reads as an empty slot");
    size = make_image(&k_meta);
    CALL(prg32_cart_stream_begin(5, size));
    CALL(prg32_cart_stream_write(5, 0, g_image, 600));
    summary();
    {
        prg32_cart_info_t info;
        prg32_cart_get_slot_info(5, &info);
        check_lock();
        print_info("slot_info", &info);
    }

    heading("stream an image whose payload CRC is wrong");
    size = make_image(&k_small);
    bad_crc(&size);
    CALL(prg32_cart_stream_begin(3, size));
    CALL(prg32_cart_stream_write(3, 0, g_image, size));
    CALL(prg32_cart_stream_end(3, size));
    g_fail_mmap = 1;
    size = make_image(&k_small);
    CALL(prg32_cart_stream_begin(6, size));
    CALL(prg32_cart_stream_write(6, 0, g_image, size));
    CALL(prg32_cart_stream_end(6, size));
    summary();
}

static void scenario_default(void) {
    heading("default slot");
    CALL(prg32_cart_set_default_slot(2));
    out("default_slot -> %d", prg32_cart_default_slot());
    CALL(prg32_cart_select_default());
    current_info();
    CALL(prg32_cart_set_default_slot(8));
    CALL(prg32_cart_set_default_slot(5));
    CALL(prg32_cart_set_default_slot(-1));
    out("default_slot -> %d", prg32_cart_default_slot());
    CALL(prg32_cart_set_default_slot(-1));
    CALL(prg32_cart_set_default_slot(0));
    CALL(prg32_cart_erase_slot(0));
    out("default_slot -> %d", prg32_cart_default_slot());
    CALL(prg32_cart_erase_slot(8));
    CALL(prg32_cart_erase_slot(7));

    heading("full NVS is erased and initialized again");
    g_nvs_init_full = 1;
    CALL(prg32_cart_set_default_slot(2));
    out("default_slot -> %d", prg32_cart_default_slot());
    summary();
}

static void scenario_install(void) {
    heading("install from RAM");
    size_t size = make_image(&k_small);
    CALL(prg32_cart_install(g_image, size, 0));
    current_info();
    size = make_image(&k_audio);
    CALL(prg32_cart_install_slot(3, g_image, size, 1));
    current_info();
    size = make_image(&k_small);
    bad_crc(&size);
    CALL(prg32_cart_install_slot(6, g_image, size, 1));
    current_info();
    CALL(prg32_cart_install_slot(8, g_image, size, 1));
    CALL(prg32_cart_install(NULL, size, 1));
    size = make_image(&k_small);
    CALL(prg32_cart_install_slot(7, g_image, size, 1));
    current_info();
    g_fail_erase = 1;
    CALL(prg32_cart_install_slot(6, g_image, size, 1));
    current_info();
    CALL(prg32_cart_install_slot(6, g_image, size, 1));
    current_info();
    summary();
}

static void scenario_corrupt_flash(void) {
    heading("damaged flash: a slot with a bad metadata trailer reads as empty");
    size_t size = make_image(&k_meta);
    CALL(prg32_cart_store_slot(5, g_image, size));
    size_t trailer = size - (16u + 8u + k_meta.meta_bytes);
    g_flash[5][trailer + 20] = 0x00;  /* TLV length shorter than the trailer */
    g_flash[5][trailer + 21] = 0x00;
    summary();
    CALL(prg32_cart_select_slot(5));
    CALL(prg32_cart_set_default_slot(5));

    heading("unload");
    out("> prg32_cart_unload()");
    prg32_cart_unload();
    result("prg32_cart_unload()", 0);
    current_info();
    CALL(prg32_cart_call_init());
    summary();
    slot_infos();
    flash_digest();
}

/* Append a metadata trailer with the given blocks to the image in g_image. */
static size_t add_trailer(size_t size, const char *const *types,
                          const char *const *values, int count) {
    uint8_t *meta = g_image + size;
    uint32_t trailer = 16u;
    for (int i = 0; i < count; ++i) {
        trailer += 8u + (uint32_t)strlen(values[i]);
    }
    memcpy(meta, PRG32_CART_META_MAGIC, 9);
    meta[9] = PRG32_CART_META_VERSION;
    meta[10] = (uint8_t)count;
    meta[11] = 0;
    memcpy(meta + 12, &trailer, 4);
    size_t pos = 16;
    for (int i = 0; i < count; ++i) {
        uint32_t len = (uint32_t)strlen(values[i]);
        memcpy(meta + pos, types[i], 4);
        memcpy(meta + pos + 4, &len, 4);
        memcpy(meta + pos + 8, values[i], len);
        pos += 8u + len;
    }
    return size + trailer;
}

static void print_app_id(void) {
    char id[PRG32_SAVE_APP_ID_SIZE];
    memset(id, 0, sizeof(id));
    int rc = prg32_cart_app_id(id, sizeof(id));
    out("  app_id -> %d '%s'", rc, rc == 0 ? id : "");
}

static void install_with_meta(const char *label, const char *json) {
    static const char *const types[] = {"META"};
    const char *values[] = {json};
    size_t size = make_image(&k_small);
    size = add_trailer(size, types, values, 1);
    out("> install, META %s", label);
    result("prg32_cart_install", prg32_cart_install(g_image, size, 0));
    print_app_id();
}

/* The application identity that keys saves (docs/software/save_abi.md). */
static void scenario_identity(void) {
    heading("application identity for saves");
    print_app_id();
    size_t size = make_image(&k_small);
    CALL(prg32_cart_install(g_image, size, 0));
    print_app_id();
    install_with_meta("with nested ids",
        "{\"abi\":\"prg32-metadata-1.0\",\"authors\":[{\"id\":\"a1\",\"name\":\"A\"}],"
        "\"colophon\":{\"id\":\"nested\"},\"id\":\"org.example.game\",\"title\":\"T\"}");
    install_with_meta("with spaces and an escaped title",
        "{ \"title\" : \"say \\\"hi\\\"\" ,\n \"id\" : \"org.example.spaced\" }");
    install_with_meta("id with an escape", "{\"id\":\"org\\u0041\"}");
    install_with_meta("empty id", "{\"id\":\"\"}");
    install_with_meta("numeric id", "{\"id\":42}");
    install_with_meta("no id", "{\"title\":\"T\",\"x\":{\"id\":\"inner\"}}");
    install_with_meta("63-byte id",
        "{\"id\":\"a23456789b123456789c123456789d123456789e123456789f123456789g123\"}");
    install_with_meta("64-byte id",
        "{\"id\":\"a23456789b123456789c123456789d123456789e123456789f123456789g1234\"}");
    install_with_meta("not JSON", "mmmmmmmm");

    static const char *const types[] = {"ICON", "META"};
    static const char *const values[] = {"\x89PNG....", "{\"id\":\"org.example.second\"}"};
    size = add_trailer(make_image(&k_small), types, values, 2);
    out("> store in cart2, META after an ICON block, select cart2");
    result("prg32_cart_store_slot", prg32_cart_store_slot(2, g_image, size));
    CALL(prg32_cart_select_slot(2));
    print_app_id();
    out("> prg32_cart_unload()");
    prg32_cart_unload();
    print_app_id();
}

/* A cartridge run from RAM, as setup runs one from the microSD card
 * (prg32_sd.c): the loader owns the copy and frees it at the next load or
 * unload, or at once when the load fails. Run under AddressSanitizer, a
 * double free or a read of a freed image stops the harness. */
static uint8_t *copy_image(size_t size) {
    uint8_t *copy = malloc(size);
    if (!copy) {
        abort();
    }
    memcpy(copy, g_image, size);
    return copy;
}

static void scenario_owned(void) {
    heading("check an image without loading it");
    size_t size = make_image(&k_audio);
    CALL(prg32_cart_check_image(g_image, size));
    current_info();
    bad_crc(&size);
    CALL(prg32_cart_check_image(g_image, size));
    CALL(prg32_cart_check_image(NULL, 64));

    heading("run an owned image (a cartridge from the microSD card)");
    size = make_image(&k_audio);
    CALL(prg32_cart_run_owned_image(copy_image(size), size));
    current_info();
    slot_infos();
    print_app_id();
    size = make_image(&k_small);
    CALL(prg32_cart_run_owned_image(copy_image(size), size));
    current_info();
    CALL(prg32_cart_select_slot(2));
    current_info();
    size = make_image(&k_small);
    bad_crc(&size);
    CALL(prg32_cart_run_owned_image(copy_image(size), size));
    current_info();
    CALL(prg32_cart_run_owned_image(NULL, 0));
    size = make_image(&k_audio);
    CALL(prg32_cart_run_owned_image(copy_image(size), size));
    out("> prg32_cart_unload()");
    prg32_cart_unload();
    current_info();
}

/* One read of a slot's icon: what it returns and which bytes it writes. */
static void read_icon(uint8_t slot, uint32_t offset, uint32_t size) {
    uint8_t got[16];
    char text[2 * sizeof(got) + 1];
    memset(got, 0xee, sizeof(got));
    int rc = prg32_cart_icon_read(slot, offset, got, size);
    check_lock();
    for (size_t i = 0; i < sizeof(got); ++i) {
        snprintf(text + 2 * i, 3, "%02x", got[i]);
    }
    out("icon_read(%u, %u, %u) -> %d %s", (unsigned)slot, (unsigned)offset, (unsigned)size, rc, text);
}

/* The icon packaged with a stored cartridge (ABI 1.22). */
static void scenario_icon(void) {
    static const char *const types[] = {"META", "ICON", "SCRN"};
    static const char *const values[] = {"{\"id\":\"org.example.icon\"}", "\x89PNG 0123", "shot"};
    heading("the icon of a stored cartridge");
    image_spec_t audio = k_audio;
    audio.meta_bytes = 0;   /* the trailer below instead of its own */
    size_t size = add_trailer(make_image(&audio), types, values, 3);
    CALL(prg32_cart_store_slot(2, g_image, size));
    read_icon(2, 0, 16);
    read_icon(2, 0, 4);
    read_icon(2, 6, 3);
    read_icon(2, 8, 16);
    read_icon(2, 9, 16);
    read_icon(2, 0xfffffff0u, 16);
    read_icon(2, 0, 0);
    out("no buffer -> %d", prg32_cart_icon_read(2, 0, NULL, 4));
    out("> while the cartridge in the slot is loaded");
    CALL(prg32_cart_select_slot(2));
    read_icon(2, 0, 4);
    out("> META only, no metadata, an empty slot, a missing partition, no such slot");
    size = add_trailer(make_image(&k_small), types, values, 1);
    CALL(prg32_cart_store_slot(3, g_image, size));
    read_icon(3, 0, 4);
    size = make_image(&k_small);
    CALL(prg32_cart_store_slot(3, g_image, size));
    read_icon(3, 0, 4);
    CALL(prg32_cart_erase_slot(3));
    read_icon(3, 0, 4);
    read_icon(7, 0, 4);
    read_icon(8, 0, 4);
    out("> an upload that has not ended");
    size = add_trailer(make_image(&k_small), types, values, 3);
    CALL(prg32_cart_stream_begin(3, size));
    CALL(prg32_cart_stream_write(3, 0, g_image, size));
    read_icon(3, 0, 4);
    CALL(prg32_cart_stream_end(3, size));
    read_icon(3, 0, 4);
    out("> a block that says it is longer than the trailer");
    g_flash[3][size - 4 - 8 - 9 - 4 + 2] = 0x7f;
    read_icon(3, 0, 4);
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s <out_dir>\n", argv[0]);
        return 2;
    }
    char path[1024];
    snprintf(path, sizeof(path), "%s/cart_storage.txt", argv[1]);
    g_out = fopen(path, "w");
    if (!g_out) {
        perror(path);
        return 1;
    }
    for (int i = 0; i < PRG32_CART_SLOT_COUNT; ++i) {
        g_parts[i].type = ESP_PARTITION_TYPE_DATA;
        g_parts[i].subtype = 0x40 + i;
        g_parts[i].address = 0x210000u + (uint32_t)i * SLOT_SIZE;
        g_parts[i].size = SLOT_SIZE;
        g_parts[i].erase_size = SECTOR_SIZE;
        snprintf(g_parts[i].label, sizeof(g_parts[i].label), "cart%d", i);
    }
    memset(g_flash, 0xff, sizeof(g_flash));

    out("# Golden cartridge storage trace (tests/golden/harness_cart.c)");
    out("# Cartridge partitions: 8 x 128 KiB, 4 KiB sectors; cart7 is missing.");
    scenario_boot();
    scenario_store();
    scenario_faults();
    scenario_select();
    scenario_stream();
    scenario_default();
    scenario_install();
    scenario_corrupt_flash();
    scenario_identity();
    scenario_owned();
    scenario_icon();
    fclose(g_out);
    if (g_audio_unmapped) {
        fprintf(stderr, "harness_cart: a loaded AUDIO block lost its flash mapping\n");
        return 4;
    }
    return 0;
}
