#include "prg32.h"
#include "prg32_config.h"
#include "prg32_port.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define PRG32_CART_HEADER_MIN_SIZE ((size_t)sizeof(prg32_cart_header_t))
#define PRG32_CART_META_MAGIC_LEN 9

typedef void (*prg32_cart_entry_t)(void);
typedef void (*prg32_cart_abi_entry_t)(const prg32_abi_table_t *abi);

typedef struct __attribute__((packed)) {
    char magic[PRG32_CART_META_MAGIC_LEN];
    uint8_t version;
    uint16_t entry_count;
    uint32_t trailer_size;
} prg32_cart_meta_header_t;

typedef struct __attribute__((packed)) {
    char block_type[4];
    uint32_t length;
} prg32_cart_meta_tlv_header_t;

static const char *TAG = "prg32_cart";

uint8_t prg32_cart_exec[PRG32_CART_RAM_SIZE] __attribute__((section(".iram1.data"))) __attribute__((aligned(16)));

static const char *const g_cart_labels[PRG32_CART_SLOT_COUNT] = {
    "cart0",
    "cart1",
    "cart2",
    "cart3",
    "cart4",
    "cart5",
    "cart6",
    "cart7",
};
static const uint8_t g_cart_subtypes[PRG32_CART_SLOT_COUNT] = {
    0x40,
    0x41,
    0x42,
    0x43,
    0x44,
    0x45,
    0x46,
    0x47,
};

static const esp_partition_t *g_cart_partitions[PRG32_CART_SLOT_COUNT];
static SemaphoreHandle_t g_cart_lock;
static prg32_cart_header_t g_header;
static uint32_t g_import_model;
static prg32_cart_entry_t g_init;
static prg32_cart_entry_t g_update;
static prg32_cart_entry_t g_draw;
static uint32_t g_audio_size;
static uint32_t g_generation;
static uint8_t g_current_slot;
static bool g_loaded;
static bool g_stored;
static char g_error[96] = "no cartridge loaded";

/* The task running cartridge code, or NULL. While it is set that task holds the
 * cartridge lock, and firmware functions it calls were called by the cartridge. */
static TaskHandle_t g_entry_task;
/* A slot the running cartridge selected, loaded once its entry point returns. */
static bool g_switch_requested;
static uint8_t g_switch_slot;
/* The generation whose init was called. A cartridge can be loaded by another
 * task between two calls of the main loop, and must not update or draw yet. */
static uint32_t g_init_generation;

/* A stored cartridge is read through a flash memory mapping instead of a heap
 * copy. The mapping stays open while the cartridge is loaded because the
 * AUDIO block's samples and tracker events are played directly from it. */
static esp_partition_mmap_handle_t g_image_map;
static bool g_image_mapped;
static uint8_t g_image_map_slot;

static esp_err_t cart_nvs_init(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
        err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    return err;
}

static void set_error(const char *msg) {
    if (!msg) {
        msg = "unknown cartridge error";
    }
    snprintf(g_error, sizeof(g_error), "%s", msg);
#if PRG32_DEBUG
    ESP_LOGW(TAG, "%s", g_error);
#endif
}

static void set_errorf(const char *fmt, ...) {
    if (!fmt) {
        set_error("unknown cartridge error");
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_error, sizeof(g_error), fmt, ap);
    va_end(ap);
#if PRG32_DEBUG
    ESP_LOGW(TAG, "%s", g_error);
#endif
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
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

/* Recursive because cartridge code runs with the lock held and may call back
 * into functions that take it: prg32_cart_get_slot_info() through the ABI, and
 * prg32_cart_get_info() from a status band while it presents a frame. */
static int lock_cart(void) {
    if (!g_cart_lock) {
        return 0;
    }
    return xSemaphoreTakeRecursive(g_cart_lock, portMAX_DELAY) == pdTRUE ? 0 : -1;
}

static void unlock_cart(void) {
    if (g_cart_lock) {
        xSemaphoreGiveRecursive(g_cart_lock);
    }
}

/* Tasks waiting for the lock in order to unload or replace the running
 * cartridge (an upload, RUN, /api/games/select). The lock is held for a whole
 * update or draw call, so a cartridge sitting in a modal firmware screen
 * (scoreboard, keyboard, Wi-Fi setup) would make them wait for a button press,
 * with the device protocol stopped meanwhile. Those screens leave while this is
 * nonzero; see prg32_setup_interrupted(). */
static volatile uint32_t g_takeover_waiters;
static portMUX_TYPE g_takeover_mux = portMUX_INITIALIZER_UNLOCKED;

static int lock_cart_for_takeover(void) {
    portENTER_CRITICAL(&g_takeover_mux);
    g_takeover_waiters++;
    portEXIT_CRITICAL(&g_takeover_mux);
    int rc = lock_cart();
    portENTER_CRITICAL(&g_takeover_mux);
    g_takeover_waiters--;
    portEXIT_CRITICAL(&g_takeover_mux);
    return rc;
}

bool prg32_cart_takeover_pending(void) {
    return g_takeover_waiters > 0;
}

static const char *slot_name(uint8_t slot) {
    if (slot >= PRG32_CART_SLOT_COUNT) {
        return "cart?";
    }
    return g_cart_labels[slot];
}

static const esp_partition_t *cart_partition_by_slot(uint8_t slot) {
    if (slot >= PRG32_CART_SLOT_COUNT) {
        return NULL;
    }
    if (!g_cart_partitions[slot]) {
        g_cart_partitions[slot] = esp_partition_find_first(
            ESP_PARTITION_TYPE_DATA,
            (esp_partition_subtype_t)g_cart_subtypes[slot],
            g_cart_labels[slot]);
    }
    return g_cart_partitions[slot];
}

static const esp_partition_t *cart_partition(void) {
    return cart_partition_by_slot(g_current_slot);
}

/* Called with the cartridge lock held before a slot is erased or rewritten.
 * The audio assets of a cartridge loaded from that slot point into its flash
 * mapping, so they are cleared before the flash under them changes. */
static void release_image_map_for_slot(uint8_t slot) {
    if (!g_image_mapped || g_image_map_slot != slot) {
        return;
    }
    prg32_audio_stop_all();
    prg32_audio_clear_assets();
    g_audio_size = 0;
    esp_partition_munmap(g_image_map);
    g_image_mapped = false;
}

static int read_metadata_trailer_size(const esp_partition_t *part,
                                      size_t offset,
                                      uint32_t *trailer_size) {
    if (!part || !trailer_size) {
        return -1;
    }
    *trailer_size = 0;
    if (offset + sizeof(prg32_cart_meta_header_t) > part->size) {
        return 0;
    }

    prg32_cart_meta_header_t header;
    if (esp_partition_read(part, offset, &header, sizeof(header)) != ESP_OK) {
        return -1;
    }
    if (memcmp(header.magic,
               PRG32_CART_META_MAGIC,
               PRG32_CART_META_MAGIC_LEN) != 0) {
        return 0;
    }
    if (header.version != PRG32_CART_META_VERSION ||
        header.trailer_size < sizeof(header) ||
        offset + header.trailer_size > part->size) {
        return -1;
    }

    size_t pos = sizeof(header);
    for (uint16_t i = 0; i < header.entry_count; ++i) {
        prg32_cart_meta_tlv_header_t tlv;
        if (pos + sizeof(tlv) > header.trailer_size ||
            esp_partition_read(part, offset + pos, &tlv, sizeof(tlv)) != ESP_OK) {
            return -1;
        }
        pos += sizeof(tlv);
        if (tlv.length > header.trailer_size - pos) {
            return -1;
        }
        pos += tlv.length;
    }
    if (pos != header.trailer_size) {
        return -1;
    }
    *trailer_size = header.trailer_size;
    return 1;
}

static int read_stored_header(uint8_t slot,
                              prg32_cart_header_t *header,
                              size_t *image_size,
                              uint32_t *audio_size) {
    const esp_partition_t *part = cart_partition_by_slot(slot);
    if (!part || !header) {
        return -1;
    }
    esp_err_t err = esp_partition_read(part, 0, header, sizeof(*header));
    if (err != ESP_OK ||
        memcmp(header->magic, PRG32_CART_MAGIC, sizeof(header->magic)) != 0 ||
        header->header_size < PRG32_CART_HEADER_MIN_SIZE ||
        header->code_size == 0 ||
        (size_t)header->header_size + header->code_size > part->size) {
        return -1;
    }

    size_t total = header->header_size + header->code_size;
    uint32_t audio = 0;
    if ((header->flags & PRG32_CART_FLAG_AUDIO_BLOCK) != 0u) {
        prg32_audio_block_header_t block;
        if (total + sizeof(block) > part->size ||
            esp_partition_read(part, total, &block, sizeof(block)) != ESP_OK ||
            memcmp(block.magic, PRG32_AUDIO_BLOCK_MAGIC, 4) != 0 ||
            block.block_size < sizeof(block) ||
            total + block.block_size > part->size) {
            return -1;
        }
        audio = block.block_size;
        total += block.block_size;
    }
    uint32_t metadata_size = 0;
    int meta = read_metadata_trailer_size(part, total, &metadata_size);
    if (meta < 0) {
        return -1;
    }
    if (meta > 0) {
        total += metadata_size;
    }
    if (image_size) {
        *image_size = total;
    }
    if (audio_size) {
        *audio_size = audio;
    }
    return 0;
}

static int validate_header(const prg32_cart_header_t *h,
                           size_t image_size,
                           const uint8_t **payload,
                           const uint8_t **audio_block,
                           size_t *audio_size) {
    if (!h || !payload || !audio_block || !audio_size) {
        set_error("missing cartridge image");
        return -1;
    }
    *audio_block = NULL;
    *audio_size = 0;
    if (image_size < PRG32_CART_HEADER_MIN_SIZE) {
        set_error("cartridge image is too small");
        return -1;
    }
    if (memcmp(h->magic, PRG32_CART_MAGIC, sizeof(h->magic)) != 0) {
        set_error("bad cartridge magic");
        return -1;
    }
    if (h->abi_major != PRG32_CART_ABI_MAJOR) {
        set_errorf("unsupported cartridge ABI major=%u expected=%u",
                   (unsigned)h->abi_major,
                   (unsigned)PRG32_CART_ABI_MAJOR);
        return -1;
    }
    if (h->header_size < PRG32_CART_HEADER_MIN_SIZE ||
        h->header_size > image_size) {
        set_error("invalid cartridge header size");
        return -1;
    }
    uint32_t import_model = PRG32_IMPORT_MODEL_LEGACY_ABSOLUTE;
    if (h->header_size >= sizeof(prg32_cart_header_v2_t)) {
        const prg32_cart_header_v2_t *v2 = (const prg32_cart_header_v2_t *)h;
        import_model = v2->import_model;
        if (!PRG32_ABI_HASH_IS_COMPATIBLE(v2->abi_hash)) {
            set_errorf("cartridge ABI hash mismatch expected=0x%08lx got=0x%08lx",
                       (unsigned long)PRG32_ABI_HASH,
                       (unsigned long)v2->abi_hash);
            return -1;
        }
        if ((v2->required_features & ~prg32_abi_table.provided_features) != 0u) {
            set_errorf("cartridge requires missing feature bits 0x%08lx",
                       (unsigned long)(v2->required_features & ~prg32_abi_table.provided_features));
            return -1;
        }
        if (import_model != PRG32_IMPORT_MODEL_LEGACY_ABSOLUTE &&
            import_model != PRG32_IMPORT_MODEL_ABI_TABLE) {
            set_errorf("unsupported cartridge import model %lu",
                       (unsigned long)import_model);
            return -1;
        }
        if (import_model == PRG32_IMPORT_MODEL_ABI_TABLE &&
            (h->flags & PRG32_CART_FLAG_ABI_TABLE) == 0u) {
            set_error("ABI-table cartridge is missing ABI flag");
            return -1;
        }
    }
    if (import_model == PRG32_IMPORT_MODEL_LEGACY_ABSOLUTE &&
        h->load_addr != (uint32_t)(uintptr_t)prg32_cart_exec) {
        set_error("legacy cartridge uses firmware-specific absolute imports; rebuild it with --portable");
        return -1;
    }
    if (image_size > PRG32_CART_MAX_SIZE) {
        set_errorf("cartridge image is too large image=%lu max=%lu",
                   (unsigned long)image_size,
                   (unsigned long)PRG32_CART_MAX_SIZE);
        return -1;
    }
    if (h->code_size == 0 || h->code_size > h->mem_size ||
        h->mem_size > PRG32_CART_RAM_SIZE) {
        set_errorf("invalid cartridge size code=%lu mem=%lu ram=%lu",
                   (unsigned long)h->code_size,
                   (unsigned long)h->mem_size,
                   (unsigned long)PRG32_CART_RAM_SIZE);
        return -1;
    }
    if ((size_t)h->header_size + h->code_size > image_size) {
        set_errorf("truncated cartridge payload image=%lu needed=%lu",
                   (unsigned long)image_size,
                   (unsigned long)((size_t)h->header_size + h->code_size));
        return -1;
    }
    if (h->init_offset >= h->code_size ||
        h->update_offset >= h->code_size ||
        h->draw_offset >= h->code_size) {
        set_errorf("entry offset outside code init=%lu update=%lu draw=%lu code=%lu",
                   (unsigned long)h->init_offset,
                   (unsigned long)h->update_offset,
                   (unsigned long)h->draw_offset,
                   (unsigned long)h->code_size);
        return -1;
    }
    if ((h->init_offset & 1u) != 0u ||
        (h->update_offset & 1u) != 0u ||
        (h->draw_offset & 1u) != 0u) {
        set_error("entry offsets must be 2-byte aligned");
        return -1;
    }
    *payload = ((const uint8_t *)h) + h->header_size;
    uint32_t crc = crc32_update(0, *payload, h->code_size);
    if (crc != h->payload_crc32) {
        set_errorf("cartridge payload CRC mismatch expected=0x%08lx got=0x%08lx",
                   (unsigned long)h->payload_crc32,
                   (unsigned long)crc);
        return -1;
    }
    if ((h->flags & PRG32_CART_FLAG_AUDIO_BLOCK) != 0u) {
        size_t audio_offset = (size_t)h->header_size + h->code_size;
        if (image_size < audio_offset + sizeof(prg32_audio_block_header_t)) {
            set_error("cartridge AUDIO block is truncated");
            return -1;
        }
        const prg32_audio_block_header_t *audio =
            (const prg32_audio_block_header_t *)(((const uint8_t *)h) + audio_offset);
        if (memcmp(audio->magic, PRG32_AUDIO_BLOCK_MAGIC, 4) != 0 ||
            audio->block_size < sizeof(*audio) ||
            audio_offset + audio->block_size > image_size) {
            set_error("cartridge AUDIO block header is invalid");
            return -1;
        }
        *audio_block = (const uint8_t *)audio;
        *audio_size = audio->block_size;
    }
    return 0;
}

static int load_image_locked(const void *image, size_t image_size) {
    const prg32_cart_header_t *h = (const prg32_cart_header_t *)image;
    const uint8_t *payload = NULL;
    const uint8_t *audio_block = NULL;
    size_t audio_size = 0;
    if (validate_header(h, image_size, &payload, &audio_block, &audio_size) != 0) {
        return -1;
    }

    /* The suite belonged to the cartridge being replaced. The caller holds the
     * cartridge lock, so none of that cartridge's code is using the suite. */
    prg32_perf_abort();
    prg32_multiplayer_leave();
    g_loaded = false;
    memset(prg32_cart_exec, 0, sizeof(prg32_cart_exec));
    memcpy(prg32_cart_exec, payload, h->code_size);
    prg32_port_exec_sync(prg32_cart_exec, h->code_size);

    memcpy(&g_header, h, sizeof(g_header));
    if (h->header_size >= sizeof(prg32_cart_header_v2_t)) {
        const prg32_cart_header_v2_t *v2 = (const prg32_cart_header_v2_t *)h;
        g_import_model = v2->import_model;
    } else {
        g_import_model = PRG32_IMPORT_MODEL_LEGACY_ABSOLUTE;
    }
    if (audio_block && audio_size) {
        if (prg32_audio_load_block(audio_block, audio_size) != 0) {
            g_loaded = false;
            set_error("failed to load cartridge AUDIO block");
            return -1;
        }
        g_audio_size = (uint32_t)audio_size;
    } else {
        prg32_audio_clear_assets();
        g_audio_size = 0;
    }
    g_init = (prg32_cart_entry_t)(void *)(prg32_cart_exec + h->init_offset);
    g_update = (prg32_cart_entry_t)(void *)(prg32_cart_exec + h->update_offset);
    g_draw = (prg32_cart_entry_t)(void *)(prg32_cart_exec + h->draw_offset);
    g_loaded = true;
    g_generation++;
    set_error("ok");
    ESP_LOGI(TAG,
             "loaded cartridge '%s' (%lu bytes code, %lu bytes memory, %lu bytes audio)",
             g_header.name,
             (unsigned long)g_header.code_size,
             (unsigned long)g_header.mem_size,
             (unsigned long)g_audio_size);
    return 0;
}

void prg32_cart_init(void) {
    if (!g_cart_lock) {
        g_cart_lock = xSemaphoreCreateRecursiveMutex();
    }
    bool any_partition = false;
    for (uint8_t slot = 0; slot < PRG32_CART_SLOT_COUNT; ++slot) {
        if (cart_partition_by_slot(slot)) {
            any_partition = true;
        }
    }
    if (!any_partition) {
        set_error("cartridge partitions not found");
        ESP_LOGW(TAG, "%s", g_error);
        return;
    }
    g_loaded = false;
    g_stored = false;
    set_error("cartridge runtime ready");
    prg32_port_log_caps();
}

uintptr_t prg32_cart_load_addr(void) {
    return (uintptr_t)prg32_cart_exec;
}

size_t prg32_cart_ram_size(void) {
    return sizeof(prg32_cart_exec);
}

uint32_t prg32_cart_generation(void) {
    return g_generation;
}

int prg32_cart_is_loaded(void) {
    return g_loaded ? 1 : 0;
}

void prg32_cart_unload(void) {
    if (lock_cart_for_takeover() != 0) {
        return;
    }
    /* A suite cannot outlive its cartridge, and only one may be active, so
     * leaving it running would refuse every later run until a restart. Holding
     * the lock waits for a running update/draw call that may be using it. The
     * same goes for a multiplayer session, which the next cartridge must not
     * inherit. */
    prg32_perf_abort();
    prg32_multiplayer_leave();
    g_loaded = false;
    g_stored = false;
    g_generation++;
    unlock_cart();
    prg32_audio_stop_all();
}

int prg32_cart_load_stored(void) {
    const esp_partition_t *part = cart_partition();
    if (!part) {
        set_errorf("%s partition not found", slot_name(g_current_slot));
        return -1;
    }

    prg32_cart_header_t header;
    size_t stored_size = 0;
    uint32_t audio_size = 0;
    if (read_stored_header(g_current_slot, &header, &stored_size,
                           &audio_size) != 0) {
        prg32_cart_unload();
        set_errorf("no stored cartridge in %s", slot_name(g_current_slot));
        return -1;
    }
    /* Store artwork and metadata remain in flash; execution needs only the
     * cartridge header, code/data payload, and optional AUDIO block. */
    size_t load_size = (size_t)header.header_size + header.code_size + audio_size;
    if (load_size > stored_size) {
        set_error("invalid stored cartridge length");
        return -1;
    }
    /* Map the image instead of copying it to the heap: the code/data payload
     * is copied once, from flash straight into prg32_cart_exec, so loading a
     * cartridge as large as the execution window needs no extra heap. */
    const void *image = NULL;
    esp_partition_mmap_handle_t map;
    esp_err_t err = esp_partition_mmap(part, 0, load_size,
                                       ESP_PARTITION_MMAP_DATA, &image, &map);
    if (err != ESP_OK) {
        set_errorf("failed to map stored cartridge: %s", esp_err_to_name(err));
        return -1;
    }

    if (lock_cart_for_takeover() != 0) {
        esp_partition_munmap(map);
        set_error("failed to lock cartridge runtime");
        return -1;
    }
    int rc = load_image_locked(image, load_size);
    if (rc == 0) {
        g_stored = true;
        /* The new cartridge's audio now references the new mapping only. */
        if (g_image_mapped) {
            esp_partition_munmap(g_image_map);
        }
        g_image_map = map;
        g_image_map_slot = g_current_slot;
        g_image_mapped = true;
    } else {
        /* Audio that is still playing may reference the previous mapping. */
        esp_partition_munmap(map);
    }
    unlock_cart();
    return rc;
}

int prg32_cart_install(const void *image, size_t image_size, int persist) {
    if (!image || image_size == 0) {
        set_error("missing cartridge image");
        return -1;
    }
    if (lock_cart_for_takeover() != 0) {
        set_error("failed to lock cartridge runtime");
        return -1;
    }
    int rc = load_image_locked(image, image_size);
    if (rc == 0 && g_image_mapped) {
        /* The installed cartridge's audio references the caller's image. */
        esp_partition_munmap(g_image_map);
        g_image_mapped = false;
    }
    unlock_cart();
    if (rc != 0) {
        return rc;
    }

    if (persist) {
        g_stored = false;
        const esp_partition_t *part = cart_partition();
        if (!part) {
            set_errorf("%s partition not found", slot_name(g_current_slot));
            return -1;
        }
        if (image_size > part->size) {
            set_errorf("cartridge is larger than %s partition",
                       slot_name(g_current_slot));
            return -1;
        }
        esp_err_t err = esp_partition_erase_range(part, 0, part->size);
        if (err == ESP_OK) {
            err = esp_partition_write(part, 0, image, image_size);
        }
        if (err != ESP_OK) {
            set_error("failed to persist cartridge");
            return -1;
        }
        g_stored = true;
    }
    return 0;
}

int prg32_cart_install_slot(uint8_t slot,
                            const void *image,
                            size_t image_size,
                            int persist) {
    if (slot >= PRG32_CART_SLOT_COUNT) {
        set_error("invalid cartridge slot");
        return -1;
    }
    uint8_t previous_slot = g_current_slot;
    uint32_t previous_generation = g_generation;
    g_current_slot = slot;
    int rc = prg32_cart_install(image, image_size, persist);
    if (rc != 0 && g_generation == previous_generation) {
        g_current_slot = previous_slot;
    }
    return rc;
}

int prg32_cart_store_slot(uint8_t slot, const void *image, size_t image_size) {
    if (slot >= PRG32_CART_SLOT_COUNT) {
        set_error("invalid cartridge slot");
        return -1;
    }
    if (!image || image_size < PRG32_CART_HEADER_MIN_SIZE) {
        set_error("missing cartridge image");
        return -1;
    }

    const prg32_cart_header_t *h = (const prg32_cart_header_t *)image;
    const uint8_t *payload = NULL;
    const uint8_t *audio_block = NULL;
    size_t audio_size = 0;

    ESP_LOGI(TAG,
             "cart store: validating %s image size=%lu",
             slot_name(slot),
             (unsigned long)image_size);
    if (validate_header(h, image_size, &payload, &audio_block, &audio_size) != 0) {
        return -1;
    }

    const esp_partition_t *part = cart_partition_by_slot(slot);
    if (!part) {
        set_errorf("%s partition not found", slot_name(slot));
        return -1;
    }
    if (image_size > part->size) {
        set_errorf("cartridge is larger than %s partition", slot_name(slot));
        return -1;
    }

    if (lock_cart() != 0) {
        set_error("failed to lock cartridge storage");
        return -1;
    }
    release_image_map_for_slot(slot);
    ESP_LOGI(TAG,
             "cart store: erase %s size=%lu",
             slot_name(slot),
             (unsigned long)part->size);
    esp_err_t err = esp_partition_erase_range(part, 0, part->size);
    if (err == ESP_OK) {
        ESP_LOGI(TAG,
                 "cart store: write %lu bytes to %s",
                 (unsigned long)image_size,
                 slot_name(slot));
        err = esp_partition_write(part, 0, image, image_size);
    }
    unlock_cart();

    if (err != ESP_OK) {
        set_errorf("failed to persist cartridge: %s", esp_err_to_name(err));
        return -1;
    }

    prg32_cart_header_t stored_header;
    if (read_stored_header(slot, &stored_header, NULL, NULL) != 0) {
        set_error("failed to verify stored cartridge");
        return -1;
    }

    set_error("ok");
    ESP_LOGI(TAG, "cart store: done %s", slot_name(slot));
    return 0;
}

int prg32_cart_erase_slot(uint8_t slot) {
    if (slot >= PRG32_CART_SLOT_COUNT) {
        set_error("invalid cartridge slot");
        return -1;
    }
    const esp_partition_t *part = cart_partition_by_slot(slot);
    if (!part) {
        set_errorf("%s partition not found", slot_name(slot));
        return -1;
    }
    if (lock_cart() != 0) {
        set_error("failed to lock cartridge storage");
        return -1;
    }
    release_image_map_for_slot(slot);
    esp_err_t err = esp_partition_erase_range(part, 0, part->size);
    if (err == ESP_OK && g_current_slot == slot) {
        g_stored = false;
    }
    unlock_cart();
    if (err != ESP_OK) {
        set_errorf("failed to erase cartridge slot: %s", esp_err_to_name(err));
        return -1;
    }
    if (prg32_cart_default_slot() == (int)slot) {
        prg32_cart_set_default_slot(-1);
    }
    set_error("ok");
    ESP_LOGI(TAG, "cart erase: done %s", slot_name(slot));
    return 0;
}

size_t prg32_cart_slot_size(uint8_t slot) {
    const esp_partition_t *part = cart_partition_by_slot(slot);
    return part ? part->size : 0;
}

int prg32_cart_stream_begin(uint8_t slot, size_t image_size) {
    if (slot >= PRG32_CART_SLOT_COUNT) {
        set_error("invalid cartridge slot");
        return -1;
    }
    const esp_partition_t *part = cart_partition_by_slot(slot);
    if (!part) {
        set_errorf("%s partition not found", slot_name(slot));
        return -1;
    }
    if (image_size == 0 || image_size > PRG32_CART_MAX_SIZE ||
        image_size > part->size) {
        set_errorf("cartridge is larger than %s partition", slot_name(slot));
        return -1;
    }
    /* Erase only the sectors the image will occupy plus one guard sector.
     * read_stored_header() probes for a metadata trailer at the image end, so
     * that position must read as erased flash rather than an older cartridge.
     * Erasing a whole 128 KiB slot for a small game took several seconds. */
    size_t sector = part->erase_size ? part->erase_size : 4096u;
    size_t erase_size = ((image_size + sector - 1u) / sector + 1u) * sector;
    if (erase_size > part->size) {
        erase_size = part->size;
    }
    if (lock_cart() != 0) {
        set_error("failed to lock cartridge storage");
        return -1;
    }
    release_image_map_for_slot(slot);
    esp_err_t err = esp_partition_erase_range(part, 0, erase_size);
    unlock_cart();
    if (err != ESP_OK) {
        set_errorf("failed to erase cartridge slot: %s", esp_err_to_name(err));
        return -1;
    }
    set_error("ok");
    return 0;
}

int prg32_cart_stream_write(uint8_t slot, size_t offset, const void *data, size_t len) {
    if (slot >= PRG32_CART_SLOT_COUNT || !data || len == 0) {
        set_error("invalid cartridge stream write");
        return -1;
    }
    const esp_partition_t *part = cart_partition_by_slot(slot);
    if (!part || offset > part->size || len > part->size - offset) {
        set_error("cartridge stream write outside slot");
        return -1;
    }
    if (lock_cart() != 0) {
        set_error("failed to lock cartridge storage");
        return -1;
    }
    esp_err_t err = esp_partition_write(part, offset, data, len);
    unlock_cart();
    if (err != ESP_OK) {
        set_errorf("failed to write cartridge chunk: %s", esp_err_to_name(err));
        return -1;
    }
    set_error("ok");
    return 0;
}

int prg32_cart_stream_end(uint8_t slot, size_t image_size) {
    prg32_cart_header_t stored_header;
    size_t stored_size = 0;
    uint32_t audio_size = 0;
    if (read_stored_header(slot, &stored_header, &stored_size, &audio_size) != 0 ||
        stored_size != image_size) {
        set_error("failed to verify streamed cartridge");
        return -1;
    }
    /* A streamed image was never whole in RAM, so run the full header, size,
     * and payload CRC validation on its flash mapping. */
    size_t load_size = (size_t)stored_header.header_size +
                       stored_header.code_size + audio_size;
    const void *image = NULL;
    esp_partition_mmap_handle_t map;
    if (esp_partition_mmap(cart_partition_by_slot(slot), 0, load_size,
                           ESP_PARTITION_MMAP_DATA, &image, &map) != ESP_OK) {
        set_error("failed to map streamed cartridge");
        return -1;
    }
    const uint8_t *payload = NULL;
    const uint8_t *audio_block = NULL;
    size_t mapped_audio_size = 0;
    int rc = validate_header((const prg32_cart_header_t *)image, load_size,
                             &payload, &audio_block, &mapped_audio_size);
    esp_partition_munmap(map);
    if (rc != 0) {
        return -1;
    }
    set_error("ok");
    ESP_LOGI(TAG, "cart stream: done %s size=%lu", slot_name(slot), (unsigned long)image_size);
    return 0;
}

int prg32_cart_select_stored(void) {
    for (uint8_t slot = 0; slot < PRG32_CART_SLOT_COUNT; ++slot) {
        prg32_cart_header_t header;
        if (read_stored_header(slot, &header, NULL, NULL) == 0) {
            return prg32_cart_select_slot(slot);
        }
    }
    prg32_cart_unload();
    set_error("no stored cartridge");
    return -1;
}

int prg32_cart_select_slot(uint8_t slot) {
    if (slot >= PRG32_CART_SLOT_COUNT) {
        set_error("invalid cartridge slot");
        return -1;
    }
    if (g_entry_task == xTaskGetCurrentTaskHandle()) {
        /* The running cartridge is asking: loading now would overwrite the code
         * making this call. An empty slot is refused here so that the cartridge
         * keeps running and can handle the error. */
        prg32_cart_header_t header;
        if (read_stored_header(slot, &header, NULL, NULL) != 0) {
            set_errorf("no stored cartridge in %s", slot_name(slot));
            return -1;
        }
        g_switch_slot = slot;
        g_switch_requested = true;
        return 0;
    }
    g_current_slot = slot;
    return prg32_cart_load_stored();
}

int prg32_cart_default_slot(void) {
    if (cart_nvs_init() != ESP_OK) {
        return -1;
    }

    nvs_handle_t nvs;
    if (nvs_open("prg32cart", NVS_READONLY, &nvs) != ESP_OK) {
        return -1;
    }
    uint8_t slot = 0xff;
    esp_err_t err = nvs_get_u8(nvs, "default", &slot);
    nvs_close(nvs);
    if (err != ESP_OK || slot >= PRG32_CART_SLOT_COUNT) {
        return -1;
    }

    prg32_cart_header_t header;
    if (read_stored_header(slot, &header, NULL, NULL) != 0) {
        return -1;
    }
    return slot;
}

int prg32_cart_set_default_slot(int slot) {
    if (cart_nvs_init() != ESP_OK) {
        set_error("failed to initialize cartridge settings");
        return -1;
    }
    if (slot >= PRG32_CART_SLOT_COUNT) {
        set_error("invalid default cartridge slot");
        return -1;
    }
    if (slot >= 0) {
        prg32_cart_header_t header;
        if (read_stored_header((uint8_t)slot, &header, NULL, NULL) != 0) {
            set_error("default cartridge slot is empty");
            return -1;
        }
    }

    nvs_handle_t nvs;
    if (nvs_open("prg32cart", NVS_READWRITE, &nvs) != ESP_OK) {
        set_error("failed to open cartridge settings");
        return -1;
    }
    esp_err_t err = slot < 0
        ? nvs_erase_key(nvs, "default")
        : nvs_set_u8(nvs, "default", (uint8_t)slot);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    }
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    if (err != ESP_OK) {
        set_error("failed to save default cartridge");
        return -1;
    }
    set_error("ok");
    return 0;
}

int prg32_cart_select_default(void) {
    int slot = prg32_cart_default_slot();
    if (slot < 0) {
        set_error("no default cartridge");
        return -1;
    }
    return prg32_cart_select_slot((uint8_t)slot);
}

int prg32_cart_stored_count(void) {
    int count = 0;
    for (uint8_t slot = 0; slot < PRG32_CART_SLOT_COUNT; ++slot) {
        prg32_cart_header_t header;
        if (read_stored_header(slot, &header, NULL, NULL) == 0) {
            count++;
        }
    }
    return count;
}

int prg32_cart_get_slot_info(uint8_t slot, prg32_cart_info_t *info) {
    if (!info || slot >= PRG32_CART_SLOT_COUNT) {
        return -1;
    }
    memset(info, 0, sizeof(*info));
    snprintf(info->slot_name, sizeof(info->slot_name), "%s", slot_name(slot));
    info->slot = slot;
    info->load_addr = (uint32_t)(uintptr_t)prg32_cart_exec;

    if (lock_cart() != 0) {
        return -1;
    }
    prg32_cart_header_t header;
    uint32_t audio_size = 0;
    if (read_stored_header(slot, &header, NULL, &audio_size) == 0) {
        snprintf(info->name, sizeof(info->name), "%s", header.name);
        info->code_size = header.code_size;
        info->mem_size = header.mem_size;
        info->audio_size = audio_size;
        info->flags = header.flags;
        info->stored = 1;
        info->audio = audio_size > 0 ? 1 : 0;
    }
    info->loaded = (g_loaded && g_current_slot == slot) ? 1 : 0;
    info->generation = g_generation;
    unlock_cart();
    return 0;
}

int prg32_cart_get_info(prg32_cart_info_t *info) {
    if (!info) {
        return -1;
    }
    memset(info, 0, sizeof(*info));
    if (lock_cart() != 0) {
        return -1;
    }
    snprintf(info->slot_name, sizeof(info->slot_name), "%s", slot_name(g_current_slot));
    info->slot = g_current_slot;
    if (g_loaded) {
        snprintf(info->name, sizeof(info->name), "%s", g_header.name);
        info->code_size = g_header.code_size;
        info->mem_size = g_header.mem_size;
        info->audio_size = g_audio_size;
        info->flags = g_header.flags;
        info->audio = g_audio_size > 0 ? 1 : 0;
    }
    info->load_addr = (uint32_t)(uintptr_t)prg32_cart_exec;
    info->generation = g_generation;
    info->loaded = g_loaded ? 1 : 0;
    info->stored = g_stored ? 1 : 0;
    unlock_cart();
    return 0;
}

/* The entry is passed by address and read with the lock held: a pointer read
 * earlier could belong to a cartridge that another task has since replaced. */
static int call_entry(const prg32_cart_entry_t *entry_ptr, bool is_init) {
    if (!g_loaded) {
        return -1;
    }
    if (lock_cart() != 0) {
        return -1;
    }
    prg32_cart_entry_t entry = *entry_ptr;
    if (!g_loaded || !entry) {
        unlock_cart();
        return -1;
    }
    if (is_init) {
        g_init_generation = g_generation;
    } else if (g_init_generation != g_generation) {
        unlock_cart();
        return -1;
    }
    uintptr_t base = (uintptr_t)prg32_cart_exec;
    uintptr_t addr = (uintptr_t)entry;
    uintptr_t end = base + g_header.code_size;
    if (addr < base || addr >= end || ((addr - base) & 1u) != 0u) {
        set_error("entry pointer is outside cartridge code range");
        unlock_cart();
        return -1;
    }
    g_entry_task = xTaskGetCurrentTaskHandle();
    if (g_import_model == PRG32_IMPORT_MODEL_ABI_TABLE) {
        ((prg32_cart_abi_entry_t)entry)(&prg32_abi_table);
    } else {
        entry();
    }
    g_entry_task = NULL;
    unlock_cart();
    if (g_switch_requested) {
        g_switch_requested = false;
        prg32_cart_select_slot(g_switch_slot);
    }
    return 0;
}

int prg32_cart_call_init(void) {
    return call_entry(&g_init, true);
}

int prg32_cart_call_update(void) {
    return call_entry(&g_update, false);
}

int prg32_cart_call_draw(void) {
    return call_entry(&g_draw, false);
}

const char *prg32_cart_last_error(void) {
    return g_error;
}
