/* Storage primitives for ESP32-C6, ESP32-P4 and QEMU; see prg32_storage.h.
 *
 * Cartridge slots are the data partitions cart0..cartN-1
 * (N = PRG32_CART_SLOT_COUNT): cart0..cart7 of profiles/partitions_prg32.csv
 * on ESP32-C6 and QEMU, cart0..cart31 of profiles/partitions_prg32_p4.csv on
 * the ESP32-P4. cart0..cart15 have subtypes 0x40..0x4f, cart16..cart31
 * 0x60..0x6f, because the save region is partition "saves" (subtype 0x50).
 * The settings store is in prg32_settings.c. */
#include "prg32_storage.h"
#include "prg32.h"
#include "esp_err.h"
#include "esp_partition.h"

static const char *const g_partition_labels[PRG32_CART_SLOT_COUNT_MAX] = {
    "cart0",  "cart1",  "cart2",  "cart3",  "cart4",  "cart5",  "cart6",  "cart7",
    "cart8",  "cart9",  "cart10", "cart11", "cart12", "cart13", "cart14", "cart15",
    "cart16", "cart17", "cart18", "cart19", "cart20", "cart21", "cart22", "cart23",
    "cart24", "cart25", "cart26", "cart27", "cart28", "cart29", "cart30", "cart31",
};
static const uint8_t g_partition_subtypes[PRG32_CART_SLOT_COUNT_MAX] = {
    0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47,
    0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
    0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67,
    0x68, 0x69, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x6f,
};
_Static_assert(PRG32_CART_SLOT_COUNT <= PRG32_CART_SLOT_COUNT_MAX,
               "CONFIG_PRG32_CART_SLOT_COUNT is larger than the slot tables");

/* Found partitions are remembered; a missing one is looked up again on the
 * next call. */
static const esp_partition_t *g_partitions[PRG32_CART_SLOT_COUNT];

static const esp_partition_t *slot_partition(uint8_t slot) {
    if (slot >= PRG32_CART_SLOT_COUNT) {
        return NULL;
    }
    if (!g_partitions[slot]) {
        g_partitions[slot] = esp_partition_find_first(
            ESP_PARTITION_TYPE_DATA,
            (esp_partition_subtype_t)g_partition_subtypes[slot],
            g_partition_labels[slot]);
    }
    return g_partitions[slot];
}

size_t prg32_storage_slot_size(uint8_t slot) {
    const esp_partition_t *part = slot_partition(slot);
    return part ? part->size : 0;
}

size_t prg32_storage_slot_erase_unit(uint8_t slot) {
    const esp_partition_t *part = slot_partition(slot);
    return part ? part->erase_size : 0;
}

int prg32_storage_slot_read(uint8_t slot, size_t offset, void *dst, size_t len) {
    const esp_partition_t *part = slot_partition(slot);
    if (!part) {
        return ESP_ERR_NOT_FOUND;
    }
    return esp_partition_read(part, offset, dst, len);
}

int prg32_storage_slot_erase(uint8_t slot, size_t offset, size_t len) {
    const esp_partition_t *part = slot_partition(slot);
    if (!part) {
        return ESP_ERR_NOT_FOUND;
    }
    return esp_partition_erase_range(part, offset, len);
}

int prg32_storage_slot_write(uint8_t slot, size_t offset, const void *src, size_t len) {
    const esp_partition_t *part = slot_partition(slot);
    if (!part) {
        return ESP_ERR_NOT_FOUND;
    }
    return esp_partition_write(part, offset, src, len);
}

int prg32_storage_slot_map(uint8_t slot, size_t offset, size_t len,
                           const void **data, prg32_storage_map_t *map) {
    const esp_partition_t *part = slot_partition(slot);
    if (!part) {
        return ESP_ERR_NOT_FOUND;
    }
    esp_partition_mmap_handle_t handle;
    esp_err_t err = esp_partition_mmap(part, offset, len, ESP_PARTITION_MMAP_DATA,
                                       data, &handle);
    if (err == ESP_OK) {
        *map = (prg32_storage_map_t)handle;
    }
    return err;
}

void prg32_storage_unmap(prg32_storage_map_t map) {
    esp_partition_munmap((esp_partition_mmap_handle_t)map);
}

#define PRG32_SAVES_SUBTYPE 0x50

static const esp_partition_t *g_saves_partition;

static const esp_partition_t *saves_partition(void) {
    if (!g_saves_partition) {
        g_saves_partition = esp_partition_find_first(
            ESP_PARTITION_TYPE_DATA,
            (esp_partition_subtype_t)PRG32_SAVES_SUBTYPE,
            "saves");
    }
    return g_saves_partition;
}

size_t prg32_storage_saves_size(void) {
    const esp_partition_t *part = saves_partition();
    return part ? part->size : 0;
}

size_t prg32_storage_saves_erase_unit(void) {
    const esp_partition_t *part = saves_partition();
    return part ? part->erase_size : 0;
}

int prg32_storage_saves_read(size_t offset, void *dst, size_t len) {
    const esp_partition_t *part = saves_partition();
    return part ? esp_partition_read(part, offset, dst, len) : ESP_ERR_NOT_FOUND;
}

int prg32_storage_saves_erase(size_t offset, size_t len) {
    const esp_partition_t *part = saves_partition();
    return part ? esp_partition_erase_range(part, offset, len) : ESP_ERR_NOT_FOUND;
}

int prg32_storage_saves_write(size_t offset, const void *src, size_t len) {
    const esp_partition_t *part = saves_partition();
    return part ? esp_partition_write(part, offset, src, len) : ESP_ERR_NOT_FOUND;
}

const char *prg32_storage_err_name(int err) {
    return esp_err_to_name((esp_err_t)err);
}
