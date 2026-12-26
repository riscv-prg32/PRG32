#include "prg32.h"
#include "prg32_config.h"
#include "prg32_port.h"
#include "prg32_storage.h"
#include "prg32_sd.h"
#include "prg32_web.h"
#include "prg32_audio_stress.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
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

/* The section and alignment come from prg32_port.h: IRAM and 16 bytes on
 * ESP32-C6 and QEMU, where the legacy address does not move; ordinary data
 * aligned to a cache line on the ESP32-P4. */
uint8_t prg32_cart_exec[PRG32_CART_RAM_SIZE] PRG32_PORT_EXEC_SECTION __attribute__((aligned(PRG32_PORT_EXEC_ALIGN)));

/* Slot names shown to users and in errors. The flash behind each slot is
 * reached through prg32_storage.h; on ESP32-C6 and QEMU the partitions carry
 * the same names (prg32_storage.c). */
static const char *const g_cart_labels[PRG32_CART_SLOT_COUNT_MAX] = {
    "cart0",  "cart1",  "cart2",  "cart3",  "cart4",  "cart5",  "cart6",  "cart7",
    "cart8",  "cart9",  "cart10", "cart11", "cart12", "cart13", "cart14", "cart15",
    "cart16", "cart17", "cart18", "cart19", "cart20", "cart21", "cart22", "cart23",
    "cart24", "cart25", "cart26", "cart27", "cart28", "cart29", "cart30", "cart31",
};
_Static_assert(PRG32_CART_SLOT_COUNT <= PRG32_CART_SLOT_COUNT_MAX,
               "CONFIG_PRG32_CART_SLOT_COUNT is larger than the slot names");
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
/* The application identity of the loaded cartridge (docs/software/save_abi.md):
 * the META block's "id", or "name:" and the header name. Saves are keyed by it. */
static char g_app_id[PRG32_SAVE_APP_ID_SIZE];

/* The task running cartridge code, or NULL. While it is set that task holds the
 * cartridge lock, and firmware functions it calls were called by the cartridge. */
static TaskHandle_t g_entry_task;
/* A slot the running cartridge selected, loaded once its entry point returns. */
static bool g_switch_requested;
static uint8_t g_switch_slot;
/* The same for a cartridge of the microSD card: its checked image (heap). */
static void *g_switch_image;
static size_t g_switch_image_size;
/* The generation whose init was called. A cartridge can be loaded by another
 * task between two calls of the main loop, and must not update or draw yet. */
static uint32_t g_init_generation;

/* A stored cartridge is read through a flash memory mapping instead of a heap
 * copy. The mapping stays open while the cartridge is loaded because the
 * AUDIO block's samples and tracker events are played directly from it. */
static prg32_storage_map_t g_image_map;
static bool g_image_mapped;
static uint8_t g_image_map_slot;

/* A cartridge run from RAM instead of a slot (a file of the microSD card,
 * prg32_sd.c): the runtime owns its image, because the AUDIO block plays
 * from it, and frees it once another cartridge has replaced it or it is
 * unloaded. NULL while the loaded cartridge came from a slot. */
static void *g_owned_image;

/* A streamed upload holds back the first bytes of its image (the "PRG2"
 * magic) in RAM and writes them only after prg32_cart_stream_end() has
 * checked the whole image. Until then the slot reads as empty, so an upload
 * that stops halfway or fails its check never counts as a stored cartridge,
 * whichever path (USB, HTTP, Store) sent it. */
#define PRG32_CART_STREAM_HELD 4u
static bool g_stream_active;
static uint8_t g_stream_slot;
static uint8_t g_stream_head[PRG32_CART_STREAM_HELD];
static uint8_t g_stream_head_seen;   /* one bit per held byte received */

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
static prg32_port_lock_t g_takeover_mux = PRG32_PORT_LOCK_INITIALIZER;

static int lock_cart_for_takeover(void) {
    prg32_port_lock(&g_takeover_mux);
    g_takeover_waiters++;
    prg32_port_unlock(&g_takeover_mux);
    int rc = lock_cart();
    prg32_port_lock(&g_takeover_mux);
    g_takeover_waiters--;
    prg32_port_unlock(&g_takeover_mux);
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

/* Called with the cartridge lock held before a slot is erased or rewritten.
 * The audio assets of a cartridge loaded from that slot point into its flash
 * mapping, so they are cleared before the flash under them changes. */
static void release_image_map_for_slot(uint8_t slot) {
    if (!g_image_mapped || g_image_map_slot != slot) {
        return;
    }
    /* A stress run (increment 17) would restore a state saved before the
     * flash changed: end it without restoring. */
    prg32_audio_stress_abort();
    prg32_audio_stop_all();
    prg32_audio_clear_assets();
    g_audio_size = 0;
    prg32_storage_unmap(g_image_map);
    g_image_mapped = false;
}

static int read_metadata_trailer_size(uint8_t slot,
                                      size_t slot_size,
                                      size_t offset,
                                      uint32_t *trailer_size) {
    if (slot_size == 0 || !trailer_size) {
        return -1;
    }
    *trailer_size = 0;
    if (offset + sizeof(prg32_cart_meta_header_t) > slot_size) {
        return 0;
    }

    prg32_cart_meta_header_t header;
    if (prg32_storage_slot_read(slot, offset, &header, sizeof(header)) != 0) {
        return -1;
    }
    if (memcmp(header.magic,
               PRG32_CART_META_MAGIC,
               PRG32_CART_META_MAGIC_LEN) != 0) {
        return 0;
    }
    if (header.version != PRG32_CART_META_VERSION ||
        header.trailer_size < sizeof(header) ||
        offset + header.trailer_size > slot_size) {
        return -1;
    }

    size_t pos = sizeof(header);
    for (uint16_t i = 0; i < header.entry_count; ++i) {
        prg32_cart_meta_tlv_header_t tlv;
        if (pos + sizeof(tlv) > header.trailer_size ||
            prg32_storage_slot_read(slot, offset + pos, &tlv, sizeof(tlv)) != 0) {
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
    size_t slot_size = prg32_storage_slot_size(slot);
    if (slot_size == 0 || !header) {
        return -1;
    }
    int err = prg32_storage_slot_read(slot, 0, header, sizeof(*header));
    if (err != 0 ||
        memcmp(header->magic, PRG32_CART_MAGIC, sizeof(header->magic)) != 0 ||
        header->header_size < PRG32_CART_HEADER_MIN_SIZE ||
        header->code_size == 0 ||
        (size_t)header->header_size + header->code_size > slot_size) {
        return -1;
    }

    size_t total = header->header_size + header->code_size;
    uint32_t audio = 0;
    if ((header->flags & PRG32_CART_FLAG_AUDIO_BLOCK) != 0u) {
        prg32_audio_block_header_t block;
        if (total + sizeof(block) > slot_size ||
            prg32_storage_slot_read(slot, total, &block, sizeof(block)) != 0 ||
            memcmp(block.magic, PRG32_AUDIO_BLOCK_MAGIC, 4) != 0 ||
            block.block_size < sizeof(block) ||
            total + block.block_size > slot_size) {
            return -1;
        }
        audio = block.block_size;
        total += block.block_size;
    }
    uint32_t metadata_size = 0;
    int meta = read_metadata_trailer_size(slot, slot_size, total, &metadata_size);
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

/* ---- Application identity ----
 *
 * The identity is read from the cartridge's metadata trailer, which follows
 * the header, the code, and the AUDIO block. The trailer may be in RAM (an
 * installed image) or in a slot (a stored one), so it is read through a small
 * reader; nothing larger than a 64-byte chunk is copied. */

typedef struct {
    const uint8_t *ram;   /* image in RAM, or NULL to read the slot */
    size_t size;          /* bytes that may be read */
    uint8_t slot;
} image_reader_t;

static int reader_read(const image_reader_t *r, size_t offset, void *dst, size_t len) {
    if (offset > r->size || len > r->size - offset) {
        return -1;
    }
    if (r->ram) {
        memcpy(dst, r->ram + offset, len);
        return 0;
    }
    return prg32_storage_slot_read(r->slot, offset, dst, len) == 0 ? 0 : -1;
}

/* Find the top-level "id" string of the JSON object at [offset, offset+len).
 * The scanner tracks nesting and strings, so "id" keys inside nested objects
 * (the colophon's architectures, authors) are ignored. Returns 0 and the id
 * when it is 1..PRG32_SAVE_APP_ID_SIZE-1 bytes of printable ASCII without
 * escapes, -1 otherwise. */
static int meta_json_id(const image_reader_t *r, size_t offset, size_t len,
                        char *out, size_t out_size) {
    enum { EXPECT_KEY, IN_KEY, EXPECT_COLON, EXPECT_VALUE, IN_ID, OTHER } state = OTHER;
    int depth = 0;
    bool in_string = false;
    bool escape = false;
    char key[4];
    size_t key_len = 0;
    bool key_is_id = false;
    size_t id_len = 0;
    uint8_t chunk[64];

    for (size_t pos = 0; pos < len; pos += sizeof(chunk)) {
        size_t n = len - pos < sizeof(chunk) ? len - pos : sizeof(chunk);
        if (reader_read(r, offset + pos, chunk, n) != 0) {
            return -1;
        }
        for (size_t i = 0; i < n; ++i) {
            char ch = (char)chunk[i];
            if (state == IN_ID) {
                if (ch == '"') {
                    if (id_len == 0) {
                        return -1;
                    }
                    out[id_len] = '\0';
                    return 0;
                }
                if (ch == '\\' || ch < 0x20 || ch > 0x7e || id_len + 1 >= out_size) {
                    return -1;
                }
                out[id_len++] = ch;
                continue;
            }
            if (state == IN_KEY) {
                if (escape) {
                    escape = false;
                    key_is_id = false;
                } else if (ch == '\\') {
                    escape = true;
                } else if (ch == '"') {
                    key_is_id = key_is_id && key_len == 2 && key[0] == 'i' && key[1] == 'd';
                    state = EXPECT_COLON;
                } else if (key_len < sizeof(key)) {
                    key[key_len++] = ch;
                } else {
                    key_is_id = false;
                }
                continue;
            }
            if (in_string) {
                if (escape) {
                    escape = false;
                } else if (ch == '\\') {
                    escape = true;
                } else if (ch == '"') {
                    in_string = false;
                }
                continue;
            }
            if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') {
                continue;
            }
            if (depth == 1 && state == EXPECT_KEY && ch == '"') {
                state = IN_KEY;
                key_len = 0;
                key_is_id = true;
                continue;
            }
            if (depth == 1 && state == EXPECT_COLON) {
                state = ch == ':' ? EXPECT_VALUE : OTHER;
                continue;
            }
            if (depth == 1 && state == EXPECT_VALUE) {
                if (key_is_id) {
                    if (ch != '"') {
                        return -1;
                    }
                    state = IN_ID;
                    id_len = 0;
                    continue;
                }
                state = OTHER;
            }
            if (ch == '"') {
                in_string = true;
            } else if (ch == '{' || ch == '[') {
                depth++;
                if (depth == 1 && ch == '{') {
                    state = EXPECT_KEY;
                }
            } else if (ch == '}' || ch == ']') {
                if (--depth <= 0) {
                    return -1;
                }
            } else if (ch == ',' && depth == 1) {
                state = EXPECT_KEY;
            }
        }
    }
    return -1;
}

/* Find the first block of the given type in the metadata trailer that starts
 * at trailer_offset, read through r. Returns 0 with its place and length, -1
 * when there is no such block or the trailer is damaged before it. */
static int find_meta_block(const image_reader_t *r, size_t trailer_offset,
                           const char *type, size_t *offset, size_t *length) {
    prg32_cart_meta_header_t header;
    if (reader_read(r, trailer_offset, &header, sizeof(header)) != 0 ||
        memcmp(header.magic, PRG32_CART_META_MAGIC, PRG32_CART_META_MAGIC_LEN) != 0 ||
        header.version != PRG32_CART_META_VERSION ||
        header.trailer_size < sizeof(header) ||
        header.trailer_size > r->size - trailer_offset) {
        return -1;
    }
    size_t pos = sizeof(header);
    for (uint16_t i = 0; i < header.entry_count; ++i) {
        prg32_cart_meta_tlv_header_t tlv;
        if (pos + sizeof(tlv) > header.trailer_size ||
            reader_read(r, trailer_offset + pos, &tlv, sizeof(tlv)) != 0) {
            return -1;
        }
        pos += sizeof(tlv);
        if (tlv.length > header.trailer_size - pos) {
            return -1;
        }
        if (memcmp(tlv.block_type, type, sizeof(tlv.block_type)) == 0) {
            *offset = trailer_offset + pos;
            *length = tlv.length;
            return 0;
        }
        pos += tlv.length;
    }
    return -1;
}

/* Set g_app_id for the cartridge whose header is g_header and whose trailer
 * starts at trailer_offset, read through r. */
static void set_app_id_locked(const image_reader_t *r, size_t trailer_offset) {
    size_t offset;
    size_t length;
    if (find_meta_block(r, trailer_offset, PRG32_CART_META_BLOCK_META, &offset, &length) == 0 &&
        meta_json_id(r, offset, length, g_app_id, sizeof(g_app_id)) == 0) {
        return;
    }
    /* No usable metadata: the header name, which a rebuild keeps. */
    /* strnlen is POSIX, not C11; this file also builds on a computer
     * (tests/golden/harness_cart.c), as in prg32_multiplayer_wire.c. */
    size_t name_len = 0;
    while (name_len < sizeof(g_header.name) && g_header.name[name_len] != '\0') {
        ++name_len;
    }
    memcpy(g_app_id, "name:", 5);
    memcpy(g_app_id + 5, g_header.name, name_len);
    g_app_id[5 + name_len] = '\0';
}

int prg32_cart_app_id(char *out, size_t out_size) {
    if (!out || out_size < sizeof(g_app_id) || lock_cart() != 0) {
        return -1;
    }
    int rc = -1;
    if (g_loaded) {
        memcpy(out, g_app_id, sizeof(g_app_id));
        rc = 0;
    }
    unlock_cart();
    return rc;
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
    /* Keys typed and mouse movement in a menu or for the last cartridge are not the new one's
     * (prg32_read_key, prg32_read_mouse, ABI 1.16). */
    prg32_key_clear();
    prg32_mouse_clear();
    /* Files the replaced cartridge left open on the microSD card are closed,
     * so their data reaches the card (prg32_sd_open, ABI 1.19). */
    prg32_sd_files_close_all();
    /* Nor does its web request go on (prg32_web_get, ABI 1.21). */
    prg32_web_cancel();
    g_loaded = false;
    /* The replaced cartridge's sound may read the memory overwritten below:
     * samples and tracks it registered from its own data, a MOD playing from
     * it. Stop it and forget those assets first (Phase D increment 14,
     * docs/software/audio_engine.md#sample-lifetime-and-unload); before,
     * the audio task went on mixing them while the new code was copied in. */
    /* An audio stress run (increment 17) drives the engine from its own
     * task: end it first, without restoring its saved state. */
    prg32_audio_stress_abort();
    prg32_audio_clear_assets();
    prg32_port_exec_prepare(prg32_cart_exec, sizeof(prg32_cart_exec));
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
    image_reader_t reader = { .ram = (const uint8_t *)image, .size = image_size };
    set_app_id_locked(&reader, (size_t)h->header_size + h->code_size + g_audio_size);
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
        if (prg32_storage_slot_size(slot) > 0) {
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
    prg32_sd_files_close_all();
    prg32_web_cancel();
    g_loaded = false;
    g_stored = false;
    g_generation++;
    void *owned = g_owned_image;
    g_owned_image = NULL;
    unlock_cart();
    /* Nothing of the unloaded cartridge plays on (increment 14): stop_all
     * left its track running, which kept starting notes from the
     * cartridge's events after the unload. */
    prg32_audio_clear_assets();
    /* Its sound no longer reads the image: free a cartridge run from RAM. */
    free(owned);
}

int prg32_cart_load_stored(void) {
    if (prg32_storage_slot_size(g_current_slot) == 0) {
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
    if (lock_cart_for_takeover() != 0) {
        set_error("failed to lock cartridge runtime");
        return -1;
    }
    /* Running the slot that is already loaded maps the same flash again.
     * ESP-IDF then returns the existing view with a handle that does not own
     * it (spi_flash_mmap on an already mapped block), so unmapping the old
     * handle below would remove the flash under the new cartridge's audio
     * assets: the tracker's next read was a cache error (found on a pcb1
     * board, 2026-12-04, every second run of the same slot). Release the old
     * view of this slot first; its cartridge is being replaced. */
    release_image_map_for_slot(g_current_slot);

    /* Map the image instead of copying it to the heap: the code/data payload
     * is copied once, from flash straight into prg32_cart_exec, so loading a
     * cartridge as large as the execution window needs no extra heap. */
    const void *image = NULL;
    prg32_storage_map_t map;
    int err = prg32_storage_slot_map(g_current_slot, 0, load_size, &image, &map);
    if (err != 0) {
        unlock_cart();
        set_errorf("failed to map stored cartridge: %s", prg32_storage_err_name(err));
        return -1;
    }

    int rc = load_image_locked(image, load_size);
    if (rc == 0) {
        g_stored = true;
        /* The mapping stops before the metadata trailer; read it from flash. */
        image_reader_t reader = { .size = stored_size, .slot = g_current_slot };
        set_app_id_locked(&reader, load_size);
        /* The new cartridge's audio now references the new mapping only. */
        if (g_image_mapped) {
            prg32_storage_unmap(g_image_map);
        }
        g_image_map = map;
        g_image_map_slot = g_current_slot;
        g_image_mapped = true;
        /* load_image_locked() stopped the sound of a cartridge run from RAM
         * before it copied the new code: its image is no longer read. */
        free(g_owned_image);
        g_owned_image = NULL;
    } else {
        /* Audio that is still playing may reference the previous mapping. */
        prg32_storage_unmap(map);
    }
    unlock_cart();
    return rc;
}

/* Called with the cartridge lock held before a slot's flash changes: the
 * running cartridge no longer matches what the slot holds, and a streamed
 * upload into that slot stops. */
static void forget_slot_locked(uint8_t slot) {
    if (g_current_slot == slot) {
        g_stored = false;
    }
    if (g_stream_active && g_stream_slot == slot) {
        g_stream_active = false;
    }
}

/* A streamed upload failed its final check: erase its first erase unit, which
 * holds the header, so the slot reads as empty. The error text is kept. */
static void discard_streamed_slot(uint8_t slot) {
    size_t unit = prg32_storage_slot_erase_unit(slot);
    if (unit == 0 || lock_cart() != 0) {
        return;
    }
    if (prg32_storage_slot_erase(slot, 0, unit) != 0) {
        ESP_LOGW(TAG, "cart stream: could not erase the header of %s", slot_name(slot));
    }
    unlock_cart();
}

/* The default slot saved in settings, or -1. Unlike prg32_cart_default_slot()
 * it does not check that the slot holds a cartridge. */
static int saved_default_slot(void) {
    if (prg32_settings_init() != 0) {
        return -1;
    }
    prg32_settings_t settings;
    if (prg32_settings_open("prg32cart", false, &settings) != 0) {
        return -1;
    }
    uint8_t slot = 0xff;
    int err = prg32_settings_get_u8(settings, "default", &slot);
    prg32_settings_close(settings);
    if (err != 0 || slot >= PRG32_CART_SLOT_COUNT) {
        return -1;
    }
    return slot;
}

int prg32_cart_check_image(const void *image, size_t image_size) {
    const uint8_t *payload = NULL;
    const uint8_t *audio_block = NULL;
    size_t audio_size = 0;
    if (!image) {
        set_error("missing cartridge image");
        return -1;
    }
    if (validate_header((const prg32_cart_header_t *)image, image_size,
                        &payload, &audio_block, &audio_size) != 0) {
        return -1;
    }
    set_error("ok");
    return 0;
}

int prg32_cart_run_owned_image(void *image, size_t image_size) {
    if (!image || image_size == 0) {
        free(image);
        set_error("missing cartridge image");
        return -1;
    }
    if (lock_cart_for_takeover() != 0) {
        free(image);
        set_error("failed to lock cartridge runtime");
        return -1;
    }
    int rc = load_image_locked(image, image_size);
    if (rc == 0) {
        /* The new cartridge's sound plays from this image only. */
        if (g_image_mapped) {
            prg32_storage_unmap(g_image_map);
            g_image_mapped = false;
        }
        free(g_owned_image);
        g_owned_image = image;
        g_stored = false;
    } else {
        free(image);
    }
    unlock_cart();
    return rc;
}

int prg32_cart_install(const void *image, size_t image_size, int persist) {
    if (!image || image_size == 0) {
        set_error("missing cartridge image");
        return -1;
    }
    /* Check the slot before loading: a cartridge that cannot be kept must not
     * replace the running one. */
    size_t slot_size = 0;
    if (persist) {
        slot_size = prg32_storage_slot_size(g_current_slot);
        if (slot_size == 0) {
            set_errorf("%s partition not found", slot_name(g_current_slot));
            return -1;
        }
        if (image_size > slot_size) {
            set_errorf("cartridge is larger than %s partition",
                       slot_name(g_current_slot));
            return -1;
        }
    }
    if (lock_cart_for_takeover() != 0) {
        set_error("failed to lock cartridge runtime");
        return -1;
    }
    int rc = load_image_locked(image, image_size);
    if (rc == 0 && g_image_mapped) {
        /* The installed cartridge's audio references the caller's image. */
        prg32_storage_unmap(g_image_map);
        g_image_mapped = false;
    }
    if (rc == 0) {
        free(g_owned_image);
        g_owned_image = NULL;
    }
    unlock_cart();
    if (rc != 0) {
        return rc;
    }

    if (persist) {
        g_stored = false;
        int err = prg32_storage_slot_erase(g_current_slot, 0, slot_size);
        if (err == 0) {
            err = prg32_storage_slot_write(g_current_slot, 0, image, image_size);
        }
        if (err != 0) {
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

    size_t slot_size = prg32_storage_slot_size(slot);
    if (slot_size == 0) {
        set_errorf("%s partition not found", slot_name(slot));
        return -1;
    }
    if (image_size > slot_size) {
        set_errorf("cartridge is larger than %s partition", slot_name(slot));
        return -1;
    }

    if (lock_cart() != 0) {
        set_error("failed to lock cartridge storage");
        return -1;
    }
    release_image_map_for_slot(slot);
    forget_slot_locked(slot);
    ESP_LOGI(TAG,
             "cart store: erase %s size=%lu",
             slot_name(slot),
             (unsigned long)slot_size);
    int err = prg32_storage_slot_erase(slot, 0, slot_size);
    if (err == 0) {
        ESP_LOGI(TAG,
                 "cart store: write %lu bytes to %s",
                 (unsigned long)image_size,
                 slot_name(slot));
        err = prg32_storage_slot_write(slot, 0, image, image_size);
    }
    unlock_cart();

    if (err != 0) {
        set_errorf("failed to persist cartridge: %s", prg32_storage_err_name(err));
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
    size_t slot_size = prg32_storage_slot_size(slot);
    if (slot_size == 0) {
        set_errorf("%s partition not found", slot_name(slot));
        return -1;
    }
    if (lock_cart() != 0) {
        set_error("failed to lock cartridge storage");
        return -1;
    }
    release_image_map_for_slot(slot);
    forget_slot_locked(slot);
    int err = prg32_storage_slot_erase(slot, 0, slot_size);
    unlock_cart();
    if (err != 0) {
        set_errorf("failed to erase cartridge slot: %s", prg32_storage_err_name(err));
        return -1;
    }
    /* The saved default, not prg32_cart_default_slot(): that one already
     * answers -1 for the slot just erased, which left the key behind. */
    if (saved_default_slot() == (int)slot) {
        prg32_cart_set_default_slot(-1);
    }
    set_error("ok");
    ESP_LOGI(TAG, "cart erase: done %s", slot_name(slot));
    return 0;
}

size_t prg32_cart_slot_size(uint8_t slot) {
    return prg32_storage_slot_size(slot);
}

int prg32_cart_stream_begin(uint8_t slot, size_t image_size) {
    if (slot >= PRG32_CART_SLOT_COUNT) {
        set_error("invalid cartridge slot");
        return -1;
    }
    size_t slot_size = prg32_storage_slot_size(slot);
    if (slot_size == 0) {
        set_errorf("%s partition not found", slot_name(slot));
        return -1;
    }
    if (image_size < PRG32_CART_HEADER_MIN_SIZE) {
        set_error("cartridge image is too small");
        return -1;
    }
    if (image_size > PRG32_CART_MAX_SIZE) {
        set_errorf("cartridge image is too large image=%lu max=%lu",
                   (unsigned long)image_size,
                   (unsigned long)PRG32_CART_MAX_SIZE);
        return -1;
    }
    if (image_size > slot_size) {
        set_errorf("cartridge is larger than %s partition", slot_name(slot));
        return -1;
    }
    /* Erase only the sectors the image will occupy plus one guard sector.
     * read_stored_header() probes for a metadata trailer at the image end, so
     * that position must read as erased flash rather than an older cartridge.
     * Erasing a whole 128 KiB slot for a small game took several seconds. */
    size_t erase_unit = prg32_storage_slot_erase_unit(slot);
    size_t sector = erase_unit ? erase_unit : 4096u;
    size_t erase_size = ((image_size + sector - 1u) / sector + 1u) * sector;
    if (erase_size > slot_size) {
        erase_size = slot_size;
    }
    if (lock_cart() != 0) {
        set_error("failed to lock cartridge storage");
        return -1;
    }
    release_image_map_for_slot(slot);
    forget_slot_locked(slot);
    int err = prg32_storage_slot_erase(slot, 0, erase_size);
    if (err == 0) {
        g_stream_active = true;
        g_stream_slot = slot;
        g_stream_head_seen = 0;
    }
    unlock_cart();
    if (err != 0) {
        set_errorf("failed to erase cartridge slot: %s", prg32_storage_err_name(err));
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
    size_t slot_size = prg32_storage_slot_size(slot);
    if (slot_size == 0 || offset > slot_size || len > slot_size - offset) {
        set_error("cartridge stream write outside slot");
        return -1;
    }
    if (lock_cart() != 0) {
        set_error("failed to lock cartridge storage");
        return -1;
    }
    const uint8_t *bytes = (const uint8_t *)data;
    if (g_stream_active && g_stream_slot == slot) {
        /* Keep the held bytes in RAM; prg32_cart_stream_end() writes them. */
        while (len > 0 && offset < PRG32_CART_STREAM_HELD) {
            g_stream_head[offset] = *bytes;
            g_stream_head_seen |= (uint8_t)(1u << offset);
            offset++;
            bytes++;
            len--;
        }
    }
    int err = len > 0 ? prg32_storage_slot_write(slot, offset, bytes, len) : 0;
    unlock_cart();
    if (err != 0) {
        set_errorf("failed to write cartridge chunk: %s", prg32_storage_err_name(err));
        return -1;
    }
    set_error("ok");
    return 0;
}

int prg32_cart_stream_end(uint8_t slot, size_t image_size) {
    if (slot >= PRG32_CART_SLOT_COUNT) {
        set_error("invalid cartridge slot");
        return -1;
    }
    bool streamed = false;
    if (lock_cart() != 0) {
        set_error("failed to lock cartridge storage");
        return -1;
    }
    if (g_stream_active && g_stream_slot == slot) {
        /* Commit: write the held bytes, which makes the slot readable. */
        g_stream_active = false;
        streamed = true;
        uint8_t all = (uint8_t)((1u << PRG32_CART_STREAM_HELD) - 1u);
        if (g_stream_head_seen != all ||
            prg32_storage_slot_write(slot, 0, g_stream_head,
                                     PRG32_CART_STREAM_HELD) != 0) {
            unlock_cart();
            set_error("failed to verify streamed cartridge");
            discard_streamed_slot(slot);
            return -1;
        }
    }
    unlock_cart();

    prg32_cart_header_t stored_header;
    size_t stored_size = 0;
    uint32_t audio_size = 0;
    if (read_stored_header(slot, &stored_header, &stored_size, &audio_size) != 0 ||
        stored_size != image_size) {
        set_error("failed to verify streamed cartridge");
        if (streamed) {
            discard_streamed_slot(slot);
        }
        return -1;
    }
    /* A streamed image was never whole in RAM, so run the full header, size,
     * and payload CRC validation on its flash mapping. */
    size_t load_size = (size_t)stored_header.header_size +
                       stored_header.code_size + audio_size;
    const void *image = NULL;
    prg32_storage_map_t map;
    if (prg32_storage_slot_map(slot, 0, load_size, &image, &map) != 0) {
        set_error("failed to map streamed cartridge");
        if (streamed) {
            discard_streamed_slot(slot);
        }
        return -1;
    }
    const uint8_t *payload = NULL;
    const uint8_t *audio_block = NULL;
    size_t mapped_audio_size = 0;
    int rc = validate_header((const prg32_cart_header_t *)image, load_size,
                             &payload, &audio_block, &mapped_audio_size);
    prg32_storage_unmap(map);
    if (rc != 0) {
        if (streamed) {
            discard_streamed_slot(slot);
        }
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
        /* The last request of the call wins. */
        free(g_switch_image);
        g_switch_image = NULL;
        g_switch_slot = slot;
        g_switch_requested = true;
        return 0;
    }
    g_current_slot = slot;
    return prg32_cart_load_stored();
}

int prg32_cart_card_run(const char *name) {
    void *image = NULL;
    size_t size = 0;
    int rc = prg32_sd_cart_load(name, &image, &size);
    if (rc != 0) {
        set_error(prg32_sd_last_error());
        return rc;
    }
    if (prg32_cart_check_image(image, size) != 0) {
        free(image);
        return PRG32_SD_ERR_INVALID;
    }
    if (g_entry_task == xTaskGetCurrentTaskHandle()) {
        /* As in prg32_cart_select_slot(): not under the calling code. */
        free(g_switch_image);
        g_switch_image = image;
        g_switch_image_size = size;
        g_switch_requested = false;
        return 0;
    }
    return prg32_cart_run_owned_image(image, size) == 0 ? 0 : PRG32_SD_ERR_INVALID;
}

int prg32_cart_default_slot(void) {
    int slot = saved_default_slot();
    if (slot < 0) {
        return -1;
    }
    prg32_cart_header_t header;
    if (read_stored_header((uint8_t)slot, &header, NULL, NULL) != 0) {
        return -1;
    }
    return slot;
}

int prg32_cart_set_default_slot(int slot) {
    if (prg32_settings_init() != 0) {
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

    prg32_settings_t settings;
    if (prg32_settings_open("prg32cart", true, &settings) != 0) {
        set_error("failed to open cartridge settings");
        return -1;
    }
    int err = slot < 0
        ? prg32_settings_erase_key(settings, "default")
        : prg32_settings_set_u8(settings, "default", (uint8_t)slot);
    if (err == 0) {
        err = prg32_settings_commit(settings);
    }
    prg32_settings_close(settings);
    if (err != 0) {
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
    info->loaded = (g_loaded && g_current_slot == slot && !g_owned_image) ? 1 : 0;
    info->generation = g_generation;
    unlock_cart();
    return 0;
}

int prg32_cart_icon_read(uint8_t slot, uint32_t offset, void *buffer, uint32_t size) {
    if (!buffer || slot >= PRG32_CART_SLOT_COUNT || lock_cart() != 0) {
        return -1;
    }
    int rc = -1;
    prg32_cart_header_t header;
    size_t image_size = 0;
    uint32_t audio_size = 0;
    size_t icon = 0;
    size_t icon_size = 0;
    if (read_stored_header(slot, &header, &image_size, &audio_size) == 0) {
        image_reader_t reader = {.ram = NULL, .size = image_size, .slot = slot};
        size_t trailer = (size_t)header.header_size + header.code_size + audio_size;
        if (find_meta_block(&reader, trailer, PRG32_CART_META_BLOCK_ICON, &icon, &icon_size) == 0) {
            size_t left = offset < icon_size ? icon_size - offset : 0;
            size_t count = size < left ? size : left;
            if (count == 0 || reader_read(&reader, icon + offset, buffer, count) == 0) {
                rc = (int)count;
            }
        }
    }
    unlock_cart();
    return rc;
}

int prg32_cart_get_info(prg32_cart_info_t *info) {
    if (!info) {
        return -1;
    }
    memset(info, 0, sizeof(*info));
    if (lock_cart() != 0) {
        return -1;
    }
    /* A cartridge run from the microSD card is named "sd"; slot keeps the
     * last slot, so that callers indexing slots stay in range. */
    snprintf(info->slot_name, sizeof(info->slot_name), "%s",
             g_owned_image ? "sd" : slot_name(g_current_slot));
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
    if (g_switch_image) {
        /* The loader takes the image whether the load works or not. */
        void *image = g_switch_image;
        g_switch_image = NULL;
        prg32_cart_run_owned_image(image, g_switch_image_size);
    } else if (g_switch_requested) {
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
