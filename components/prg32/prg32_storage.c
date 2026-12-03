/* Storage primitives for ESP32-C6 and QEMU; see prg32_storage.h.
 *
 * Cartridge slots are the data partitions cart0..cart7 of
 * profiles/partitions_prg32.csv (subtypes 0x40..0x47), the save region is
 * partition "saves" (subtype 0x50); settings are NVS. */
#include "prg32_storage.h"
#include "prg32.h"
#include "esp_err.h"
#include "esp_partition.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *const g_partition_labels[PRG32_CART_SLOT_COUNT] = {
    "cart0", "cart1", "cart2", "cart3", "cart4", "cart5", "cart6", "cart7",
};
static const uint8_t g_partition_subtypes[PRG32_CART_SLOT_COUNT] = {
    0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47,
};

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

int prg32_settings_init(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
        err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    return err;
}

int prg32_settings_open(const char *name_space, bool writable, prg32_settings_t *settings) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(name_space, writable ? NVS_READWRITE : NVS_READONLY, &handle);
    if (err == ESP_OK) {
        *settings = (prg32_settings_t)handle;
    }
    return err;
}

int prg32_settings_get_u8(prg32_settings_t settings, const char *key, uint8_t *value) {
    return nvs_get_u8((nvs_handle_t)settings, key, value);
}

int prg32_settings_set_u8(prg32_settings_t settings, const char *key, uint8_t value) {
    return nvs_set_u8((nvs_handle_t)settings, key, value);
}

int prg32_settings_erase_key(prg32_settings_t settings, const char *key) {
    esp_err_t err = nvs_erase_key((nvs_handle_t)settings, key);
    return err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;
}

int prg32_settings_commit(prg32_settings_t settings) {
    return nvs_commit((nvs_handle_t)settings);
}

void prg32_settings_close(prg32_settings_t settings) {
    nvs_close((nvs_handle_t)settings);
}
