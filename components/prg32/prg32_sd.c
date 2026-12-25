/* The microSD card: mount, cartridges on the card, and the cartridge file
 * calls of ABI 1.19 (prg32_sd_* in prg32.h). See prg32_sd.h and
 * docs/hardware/sd_card.md.
 *
 * Locking. g_sd_lock guards the mount and the open files. It is never held
 * while this file calls the cartridge loader (prg32_cart_*), which takes the
 * cartridge lock: a running cartridge holds that lock while it calls
 * prg32_sd_read(), so holding both in the other order could deadlock. The
 * loader calls prg32_sd_files_close_all() with the cartridge lock held,
 * which is the one allowed order (cartridge lock, then SD lock). */

#include "prg32_sd.h"

#include "prg32.h"
#include "prg32_port.h"
#include "prg32_sd_names.h"
#include "sdkconfig.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#if CONFIG_PRG32_SD_CARD
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"

static const char *TAG = "prg32_sd";

/* Path lengths: "/sd/PRG32/DATA/" + a 63-byte folder + "/" + a 31-byte name,
 * or "/sd/PRG32/CARTS/" + a 63-byte cartridge file name + ".tmp". */
#define SD_PATH_MAX 128
#define SD_COPY_CHUNK 4096u

typedef struct {
    FILE *file;
    uint32_t mode;
    char name[PRG32_SD_NAME_MAX];
} sd_file_t;

static SemaphoreHandle_t g_sd_lock;
static sdmmc_card_t *g_card;
static bool g_mounted;
static sd_pwr_ctrl_handle_t g_power;
static const char *g_status = "NO CARD";
static char g_error[96] = "no card";
static sd_file_t g_files[PRG32_SD_MAX_OPEN];
/* Files this file opens for itself (a copy to a slot): the card cannot be
 * unmounted while one is open. */
static int g_private_open;

static int error_from_errno(int err);

static void set_error(const char *text) {
    snprintf(g_error, sizeof(g_error), "%s", text);
}

static bool lock_sd(void) {
    if (!g_sd_lock) {
        return false;
    }
    return xSemaphoreTakeRecursive(g_sd_lock, portMAX_DELAY) == pdTRUE;
}

static void unlock_sd(void) {
    xSemaphoreGiveRecursive(g_sd_lock);
}

static void make_dir(const char *relative) {
    char path[SD_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", PRG32_SD_MOUNT_POINT, relative);
    if (mkdir(path, 0775) != 0 && errno != EEXIST) {
        ESP_LOGW(TAG, "could not create %s (errno %d)", path, errno);
    }
}

static void close_files_locked(void) {
    for (size_t i = 0; i < PRG32_SD_MAX_OPEN; ++i) {
        if (g_files[i].file) {
            fflush(g_files[i].file);
            fsync(fileno(g_files[i].file));
            fclose(g_files[i].file);
            g_files[i].file = NULL;
        }
    }
}

static void unmount_locked(void) {
    close_files_locked();
    if (g_mounted) {
        esp_vfs_fat_sdcard_unmount(PRG32_SD_MOUNT_POINT, g_card);
    }
    g_card = NULL;
    g_mounted = false;
}

/* Release the card's SDMMC slot after a failed mount or an unmount, keeping
 * the controller running for ESP-Hosted.
 *
 * The ESP32-P4's SDMMC controller is shared: ESP-Hosted's Wi-Fi uses slot 1,
 * the card slot 0. ESP-IDF shuts the whole controller down when the last slot
 * it counts is released (sdmmc_host_deinit_slot()). At boot ESP-Hosted starts
 * the controller before the card is probed but sets up its own slot only
 * later, so the default release after a failed probe found no other slot,
 * shut the controller down, and ESP-Hosted then crashed on its deleted queue
 * (seen on a waveshare_none_esp32p4devkit_ili9341_es8311 board with an empty socket, 2026-12-13). Here the slot
 * is released only while ESP-IDF counts another one; otherwise it stays set
 * up, and the next mount sets it up again. */
static esp_err_t release_slot_keep_host(int slot) {
    sdmmc_host_state_t state;
    if (sdmmc_host_get_state(&state) == ESP_OK && state.num_of_init_slots <= 1) {
        return ESP_OK;
    }
    return sdmmc_host_deinit_slot(slot);
}

static int mount_locked(void) {
    if (g_mounted) {
        return 0;
    }
#if CONFIG_PRG32_SD_POWER_GPIO >= 0
    /* A board that switches the card's supply from a GPIO (none known yet:
     * the waveshare_none_esp32p4devkit_ili9341_es8311 profile leaves this at -1, see docs/hardware/sd_card.md). */
    gpio_reset_pin(CONFIG_PRG32_SD_POWER_GPIO);
    gpio_set_direction(CONFIG_PRG32_SD_POWER_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(CONFIG_PRG32_SD_POWER_GPIO, CONFIG_PRG32_SD_POWER_ON_LEVEL);
    vTaskDelay(pdMS_TO_TICKS(20));
#endif
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = CONFIG_PRG32_SD_SLOT;
    host.max_freq_khz = CONFIG_PRG32_SD_FREQ_KHZ;
    /* SDMMC_HOST_DEFAULT() sets SDMMC_HOST_FLAG_DEINIT_ARG, so deinit_p is
     * the one called. */
    host.deinit_p = release_slot_keep_host;
#if CONFIG_PRG32_SD_LDO_CHANNEL >= 0
    /* The card's I/O pins are supplied by one of the chip's own LDO
     * channels, as in Waveshare's and Espressif's ESP32-P4 SD examples. */
    if (!g_power) {
        sd_pwr_ctrl_ldo_config_t ldo = {
            .ldo_chan_id = CONFIG_PRG32_SD_LDO_CHANNEL,
        };
        esp_err_t err = sd_pwr_ctrl_new_on_chip_ldo(&ldo, &g_power);
        if (err != ESP_OK) {
            g_status = "POWER";
            snprintf(g_error, sizeof(g_error), "SD power (LDO %d): %s",
                     CONFIG_PRG32_SD_LDO_CHANNEL, esp_err_to_name(err));
            return -1;
        }
    }
    host.pwr_ctrl_handle = g_power;
#endif
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = CONFIG_PRG32_SD_BUS_WIDTH;
#ifdef SOC_SDMMC_USE_GPIO_MATRIX
    slot.clk = CONFIG_PRG32_SD_CLK_GPIO;
    slot.cmd = CONFIG_PRG32_SD_CMD_GPIO;
    slot.d0 = CONFIG_PRG32_SD_D0_GPIO;
    slot.d1 = CONFIG_PRG32_SD_D1_GPIO;
    slot.d2 = CONFIG_PRG32_SD_D2_GPIO;
    slot.d3 = CONFIG_PRG32_SD_D3_GPIO;
#endif
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    esp_vfs_fat_sdmmc_mount_config_t mount = {
        /* Never format: the card may hold a person's files. A card that is
         * not FAT is reported as "NOT FAT" and left as it is. */
        .format_if_mount_failed = false,
        .max_files = PRG32_SD_MAX_OPEN + 2,
        .allocation_unit_size = 16 * 1024,
    };
    int64_t started = esp_timer_get_time();
    esp_err_t err = esp_vfs_fat_sdmmc_mount(PRG32_SD_MOUNT_POINT, &host, &slot,
                                            &mount, &g_card);
    int64_t took_ms = (esp_timer_get_time() - started) / 1000;
    if (err != ESP_OK) {
        g_card = NULL;
        /* ESP_FAIL: a card answered but holds no FAT file system. */
        g_status = err == ESP_FAIL ? "NOT FAT" : "NO CARD";
        snprintf(g_error, sizeof(g_error), "%s (%s, %lld ms)",
                 err == ESP_FAIL ? "card is not FAT formatted" : "no card",
                 esp_err_to_name(err), (long long)took_ms);
        ESP_LOGI(TAG, "%s", g_error);
        return -1;
    }
    g_mounted = true;
    g_status = "READY";
    set_error("ok");
    make_dir(PRG32_SD_ROOT_DIR);
    make_dir(PRG32_SD_CARTS_DIR);
    make_dir(PRG32_SD_DATA_DIR);
    ESP_LOGI(TAG, "mounted %s at %s in %lld ms: %llu MB, %d-bit bus, %u kHz",
             g_card->cid.name, PRG32_SD_MOUNT_POINT, (long long)took_ms,
             (unsigned long long)((uint64_t)g_card->csd.capacity *
                                  g_card->csd.sector_size / (1024u * 1024u)),
             (int)slot.width, (unsigned)g_card->max_freq_khz);
    return 0;
}

/* After a failed file call: a card that no longer answers was taken out.
 * Unmount it, so that later calls report PRG32_SD_ERR_UNAVAILABLE. Not while
 * a copy has a file open (its FILE would outlive the file system): the copy
 * fails, and the next failed call unmounts. */
static void check_card_locked(void) {
    if (g_mounted && g_private_open == 0 && sdmmc_get_status(g_card) != ESP_OK) {
        ESP_LOGW(TAG, "card stopped answering: unmounted");
        unmount_locked();
        g_status = "NO CARD";
        set_error("card was taken out");
    }
}

void prg32_sd_init(void) {
    if (!g_sd_lock) {
        g_sd_lock = xSemaphoreCreateRecursiveMutex();
    }
    if (lock_sd()) {
        mount_locked();
        unlock_sd();
    }
}

bool prg32_sd_built(void) {
    return true;
}

int prg32_sd_mount(void) {
    if (!lock_sd()) {
        set_error("SD not started");
        return -1;
    }
    int rc = mount_locked();
    unlock_sd();
    return rc;
}

void prg32_sd_unmount(void) {
    if (!lock_sd()) {
        return;
    }
    if (g_private_open > 0) {
        set_error("card busy");
    } else {
        unmount_locked();
        g_status = "NO CARD";
        set_error("card unmounted");
    }
    unlock_sd();
}

bool prg32_sd_mounted(void) {
    return g_mounted;
}

const char *prg32_sd_status(void) {
    return g_status;
}

const char *prg32_sd_last_error(void) {
    return g_error;
}

int prg32_sd_space(uint64_t *total_bytes, uint64_t *free_bytes) {
    if (!lock_sd()) {
        return -1;
    }
    int rc = -1;
    uint64_t total = 0, free_space = 0;
    if (g_mounted && esp_vfs_fat_info(PRG32_SD_MOUNT_POINT, &total, &free_space) == ESP_OK) {
        rc = 0;
    }
    unlock_sd();
    if (total_bytes) {
        *total_bytes = total;
    }
    if (free_bytes) {
        *free_bytes = free_space;
    }
    return rc;
}

/* ---- Cartridges in PRG32/CARTS ---- */

/* The path of a cartridge file, or -1 for a name that is not one: a name the
 * listing could give (no folder separator, not hidden, ending in .prg32). */
static int cart_path(const char *file, char *out, size_t out_size, const char *suffix) {
    if (!file || !prg32_sd_is_cart_file(file) || file[0] == '.' ||
        strlen(file) > PRG32_SD_CART_NAME_MAX || strchr(file, '/') || strchr(file, '\\')) {
        set_error("not a cartridge file name");
        return -1;
    }
    snprintf(out, out_size, "%s/%s/%s%s", PRG32_SD_MOUNT_POINT, PRG32_SD_CARTS_DIR,
             file, suffix ? suffix : "");
    return 0;
}

static int compare_entries(const void *a, const void *b) {
    return strcasecmp(((const prg32_sd_cart_entry_t *)a)->file,
                      ((const prg32_sd_cart_entry_t *)b)->file);
}

int prg32_sd_cart_list(prg32_sd_cart_entry_t *entries, int max) {
    if (!entries || max <= 0 || !lock_sd()) {
        return -1;
    }
    if (!g_mounted) {
        set_error("no card");
        unlock_sd();
        return -1;
    }
    char dir_path[SD_PATH_MAX];
    snprintf(dir_path, sizeof(dir_path), "%s/%s", PRG32_SD_MOUNT_POINT, PRG32_SD_CARTS_DIR);
    DIR *dir = opendir(dir_path);
    if (!dir) {
        check_card_locked();
        unlock_sd();
        return g_mounted ? 0 : -1;
    }
    int count = 0;
    struct dirent *entry;
    while (count < max && (entry = readdir(dir)) != NULL) {
        if (entry->d_type == DT_DIR || entry->d_name[0] == '.' ||
            !prg32_sd_is_cart_file(entry->d_name) ||
            strlen(entry->d_name) > PRG32_SD_CART_NAME_MAX) {
            continue;
        }
        /* Lengths checked above: memcpy, which GCC does not take for a
         * possible truncation as snprintf would be. */
        size_t name_len = strlen(entry->d_name);
        size_t dir_len = strlen(dir_path);
        char path[SD_PATH_MAX + PRG32_SD_CART_NAME_MAX + 2u];
        memcpy(path, dir_path, dir_len);
        path[dir_len] = '/';
        memcpy(path + dir_len + 1u, entry->d_name, name_len + 1u);
        struct stat st;
        if (stat(path, &st) != 0) {
            continue;
        }
        memcpy(entries[count].file, entry->d_name, name_len + 1u);
        entries[count].size = st.st_size > (off_t)UINT32_MAX ? UINT32_MAX : (uint32_t)st.st_size;
        ++count;
    }
    closedir(dir);
    unlock_sd();
    qsort(entries, (size_t)count, sizeof(entries[0]), compare_entries);
    return count;
}

/* Open a cartridge file of the card for reading, counted as private so the
 * card is not unmounted under it. Returns the file and its size. */
static FILE *open_cart_locked(const char *file, size_t *size) {
    char path[SD_PATH_MAX];
    if (!g_mounted) {
        set_error("no card");
        return NULL;
    }
    if (cart_path(file, path, sizeof(path), NULL) != 0) {
        return NULL;
    }
    struct stat st;
    if (stat(path, &st) != 0) {
        set_error(errno == ENOENT ? "no such cartridge file" : "card read failed");
        check_card_locked();
        return NULL;
    }
    if (st.st_size <= 0 || (uint64_t)st.st_size > PRG32_CART_MAX_SIZE) {
        snprintf(g_error, sizeof(g_error), "cartridge file is %s (max %lu bytes)",
                 st.st_size <= 0 ? "empty" : "too large",
                 (unsigned long)PRG32_CART_MAX_SIZE);
        return NULL;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        set_error("card read failed");
        check_card_locked();
        return NULL;
    }
    g_private_open++;
    *size = (size_t)st.st_size;
    return f;
}

static void close_cart_locked(FILE *f) {
    fclose(f);
    g_private_open--;
}

int prg32_sd_cart_load(const char *file, void **out, size_t *out_size) {
    if (!lock_sd()) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    size_t size = 0;
    errno = 0;
    FILE *f = open_cart_locked(file, &size);
    if (!f) {
        int rc = !g_mounted ? PRG32_SD_ERR_UNAVAILABLE
                            : (errno == ENOENT ? PRG32_SD_ERR_NOT_FOUND : PRG32_SD_ERR_INVALID);
        unlock_sd();
        return rc;
    }
    /* PSRAM on the ESP32-P4: a cartridge as large as PRG32_CART_MAX_SIZE
     * does not take internal RAM. */
    uint8_t *image = prg32_port_malloc_large(size);
    size_t read = image ? fread(image, 1, size, f) : 0;
    close_cart_locked(f);
    if (!image || read != size) {
        set_error(image ? "card read failed" : "not enough memory for the cartridge");
        check_card_locked();
        unlock_sd();
        free(image);
        return PRG32_SD_ERR_IO;
    }
    unlock_sd();
    *out = image;
    *out_size = size;
    return 0;
}

int prg32_sd_cart_run(const char *file) {
    void *image = NULL;
    size_t size = 0;
    if (prg32_sd_cart_load(file, &image, &size) != 0) {
        return -1;
    }
    /* The loader takes the image whether the load works or not. */
    if (prg32_cart_run_owned_image(image, size) != 0) {
        set_error(prg32_cart_last_error());
        return -1;
    }
    ESP_LOGI(TAG, "running %s from the card", file);
    set_error("ok");
    return 0;
}

/* One entry at a time, for a cartridge without room for a whole list. */
int prg32_cart_card_list(uint32_t index, char *name, uint32_t capacity) {
    if (!name || capacity == 0) {
        return PRG32_SD_ERR_INVALID;
    }
    if (index == 0 && !g_mounted) {
        prg32_sd_mount();
    }
    if (!lock_sd()) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    if (!g_mounted) {
        unlock_sd();
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    DIR *dir = opendir(PRG32_SD_MOUNT_POINT "/" PRG32_SD_CARTS_DIR);
    if (!dir) {
        int rc = errno == ENOENT ? PRG32_SD_ERR_NOT_FOUND : error_from_errno(errno);
        unlock_sd();
        return rc;
    }
    int rc = PRG32_SD_ERR_NOT_FOUND;
    uint32_t seen = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        size_t len = strlen(entry->d_name);
        if (entry->d_type == DT_DIR || entry->d_name[0] == '.' ||
            !prg32_sd_is_cart_file(entry->d_name) || len > PRG32_SD_CART_NAME_MAX ||
            seen++ != index) {
            continue;
        }
        char path[SD_PATH_MAX];
        struct stat st;
        if (len + 1u > capacity || cart_path(entry->d_name, path, sizeof(path), NULL) != 0) {
            rc = PRG32_SD_ERR_INVALID;
        } else if (stat(path, &st) != 0) {
            rc = error_from_errno(errno);
        } else {
            memcpy(name, entry->d_name, len + 1u);
            rc = st.st_size > (off_t)INT_MAX ? INT_MAX : (int)st.st_size;
        }
        break;
    }
    closedir(dir);
    unlock_sd();
    return rc;
}

int prg32_sd_cart_copy(const char *file, uint8_t slot) {
    if (!lock_sd()) {
        return -1;
    }
    size_t size = 0;
    FILE *f = open_cart_locked(file, &size);
    unlock_sd();
    if (!f) {
        return -1;
    }
    uint8_t *chunk = malloc(SD_COPY_CHUNK);
    int rc = chunk ? prg32_cart_stream_begin(slot, size) : -1;
    if (!chunk) {
        set_error("not enough memory");
    } else if (rc != 0) {
        set_error(prg32_cart_last_error());
    }
    size_t offset = 0;
    while (rc == 0 && offset < size) {
        size_t want = size - offset < SD_COPY_CHUNK ? size - offset : SD_COPY_CHUNK;
        /* Read under the SD lock, write the slot without it (see the top). */
        lock_sd();
        size_t got = fread(chunk, 1, want, f);
        unlock_sd();
        if (got != want) {
            set_error("card read failed");
            rc = -1;
            break;
        }
        if (prg32_cart_stream_write(slot, offset, chunk, got) != 0) {
            set_error(prg32_cart_last_error());
            rc = -1;
            break;
        }
        offset += got;
    }
    if (rc == 0 && prg32_cart_stream_end(slot, size) != 0) {
        set_error(prg32_cart_last_error());
        rc = -1;
    }
    lock_sd();
    close_cart_locked(f);
    if (rc != 0) {
        check_card_locked();
    }
    unlock_sd();
    free(chunk);
    if (rc == 0) {
        ESP_LOGI(TAG, "copied %s to cart%u", file, (unsigned)slot);
        set_error("ok");
    }
    return rc;
}

int prg32_sd_cart_save(const char *file, const void *image, size_t size) {
    char path[SD_PATH_MAX];
    char temp[SD_PATH_MAX];
    /* Checked before the SD lock: the check sets the loader's error text. */
    if (prg32_cart_check_image(image, size) != 0) {
        set_error(prg32_cart_last_error());
        return -1;
    }
    if (!lock_sd()) {
        return -1;
    }
    if (!g_mounted) {
        set_error("no card");
        unlock_sd();
        return -1;
    }
    if (cart_path(file, path, sizeof(path), NULL) != 0 ||
        cart_path(file, temp, sizeof(temp), ".tmp") != 0) {
        unlock_sd();
        return -1;
    }
    /* Write a temporary file first: a download that fails half way leaves
     * the card's earlier file of that name as it was. */
    int rc = -1;
    FILE *f = fopen(temp, "wb");
    if (f) {
        size_t written = fwrite(image, 1, size, f);
        bool synced = fflush(f) == 0 && fsync(fileno(f)) == 0;
        int write_errno = errno;
        bool closed = fclose(f) == 0;
        if (written == size && synced && closed) {
            /* FAT's rename does not replace a file: remove the old one first. */
            if ((unlink(path) == 0 || errno == ENOENT) && rename(temp, path) == 0) {
                rc = 0;
            } else {
                set_error("could not rename the downloaded file");
            }
        } else {
            set_error(write_errno == ENOSPC ? "card is full" : "card write failed");
        }
        if (rc != 0) {
            unlink(temp);
        }
    } else {
        set_error(errno == ENOSPC ? "card is full" : "card write failed");
    }
    if (rc != 0) {
        check_card_locked();
    } else {
        set_error("ok");
        ESP_LOGI(TAG, "saved %s (%lu bytes)", file, (unsigned long)size);
    }
    unlock_sd();
    return rc;
}

int prg32_sd_cart_delete(const char *file) {
    char path[SD_PATH_MAX];
    if (!lock_sd()) {
        return -1;
    }
    int rc = -1;
    if (!g_mounted) {
        set_error("no card");
    } else if (cart_path(file, path, sizeof(path), NULL) == 0) {
        if (unlink(path) == 0) {
            rc = 0;
            set_error("ok");
        } else {
            set_error(errno == ENOENT ? "no such cartridge file" : "card write failed");
            check_card_locked();
        }
    }
    unlock_sd();
    return rc;
}

/* ---- The cartridge file calls (ABI 1.19) ---- */

void prg32_sd_files_close_all(void) {
    if (lock_sd()) {
        close_files_locked();
        unlock_sd();
    }
}

/* The cartridge's folder, PRG32/DATA/<application>, as an absolute path.
 * Called before the SD lock is taken: it reads the cartridge's identity. */
static int app_dir(char *out, size_t out_size) {
    char app_id[PRG32_SAVE_APP_ID_SIZE];
    char folder[PRG32_SD_FOLDER_MAX + 1u];
    if (prg32_cart_app_id(app_id, sizeof(app_id)) != 0 ||
        prg32_sd_app_folder(app_id, folder, sizeof(folder)) != 0) {
        return -1;
    }
    snprintf(out, out_size, "%s/%s/%s", PRG32_SD_MOUNT_POINT, PRG32_SD_DATA_DIR, folder);
    return 0;
}

static int app_file(const char *name, char *out, size_t out_size) {
    char dir[SD_PATH_MAX - PRG32_SD_NAME_MAX];
    if (!prg32_sd_name_valid(name, PRG32_SD_NAME_MAX)) {
        return PRG32_SD_ERR_NAME;
    }
    if (app_dir(dir, sizeof(dir)) != 0) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    snprintf(out, out_size, "%s/%s", dir, name);
    return 0;
}

/* An errno of a failed file call as a PRG32_SD_ERR_* value. */
static int error_from_errno(int err) {
    switch (err) {
    case ENOENT:
        return PRG32_SD_ERR_NOT_FOUND;
    case ENOSPC:
        return PRG32_SD_ERR_FULL;
    case EBUSY:   /* FatFs file lock: the file is open already */
    case EACCES:  /* a read-only file, or a folder */
    case EISDIR:
        return PRG32_SD_ERR_INVALID;
    default:
        check_card_locked();
        return g_mounted ? PRG32_SD_ERR_IO : PRG32_SD_ERR_UNAVAILABLE;
    }
}

static sd_file_t *file_of(int handle) {
    if (handle < 0 || handle >= (int)PRG32_SD_MAX_OPEN || !g_files[handle].file) {
        return NULL;
    }
    return &g_files[handle];
}

int prg32_sd_available(void) {
    return g_mounted ? 1 : 0;
}

int prg32_sd_open(const char *name, uint32_t mode) {
    char path[SD_PATH_MAX];
    const char *fmode = prg32_sd_fopen_mode(mode);
    int rc = app_file(name, path, sizeof(path));
    if (rc != 0) {
        return rc;
    }
    if (!fmode) {
        return PRG32_SD_ERR_INVALID;
    }
    if (!lock_sd()) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    if (!g_mounted) {
        unlock_sd();
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    int handle = -1;
    for (int i = 0; i < (int)PRG32_SD_MAX_OPEN; ++i) {
        if (!g_files[i].file) {
            handle = i;
            break;
        }
    }
    if (handle < 0) {
        unlock_sd();
        return PRG32_SD_ERR_TOO_MANY;
    }
    if (mode != PRG32_SD_READ) {
        /* The application's folder appears with its first file. */
        char *slash = strrchr(path, '/');
        *slash = '\0';
        if (mkdir(path, 0775) != 0 && errno != EEXIST) {
            rc = error_from_errno(errno);
            unlock_sd();
            return rc;
        }
        *slash = '/';
    }
    FILE *f = fopen(path, fmode);
    if (!f) {
        rc = error_from_errno(errno);
        unlock_sd();
        return rc;
    }
    /* No stdio buffer: FATFS keeps a sector cache per file (in PSRAM on the
     * ESP32-P4), and the C library's buffer would take internal RAM. */
    setvbuf(f, NULL, _IONBF, 0);
    g_files[handle].file = f;
    g_files[handle].mode = mode;
    snprintf(g_files[handle].name, sizeof(g_files[handle].name), "%s", name);
    unlock_sd();
    return handle;
}

int prg32_sd_read(int handle, void *buffer, uint32_t size) {
    if (!buffer) {
        return PRG32_SD_ERR_INVALID;
    }
    if (!lock_sd()) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    sd_file_t *file = file_of(handle);
    int rc;
    if (!file) {
        rc = PRG32_SD_ERR_HANDLE;
    } else if (file->mode != PRG32_SD_READ) {
        rc = PRG32_SD_ERR_INVALID;
    } else {
        if (size > (uint32_t)INT_MAX) {
            size = (uint32_t)INT_MAX;
        }
        size_t got = fread(buffer, 1, size, file->file);
        if (ferror(file->file)) {
            clearerr(file->file);
            rc = error_from_errno(errno);
        } else {
            rc = (int)got;
        }
    }
    unlock_sd();
    return rc;
}

int prg32_sd_eof(int handle) {
    if (!lock_sd()) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    sd_file_t *file = file_of(handle);
    int rc;
    if (!file) {
        rc = PRG32_SD_ERR_HANDLE;
    } else if (file->mode != PRG32_SD_READ) {
        rc = PRG32_SD_ERR_INVALID;
    } else {
        rc = feof(file->file) ? 1 : 0;
    }
    unlock_sd();
    return rc;
}

int prg32_sd_write(int handle, const void *data, uint32_t size) {
    if (!data || size > (uint32_t)INT_MAX) {
        return PRG32_SD_ERR_INVALID;
    }
    if (!lock_sd()) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    sd_file_t *file = file_of(handle);
    int rc;
    if (!file) {
        rc = PRG32_SD_ERR_HANDLE;
    } else if (file->mode == PRG32_SD_READ) {
        rc = PRG32_SD_ERR_INVALID;
    } else {
        size_t written = fwrite(data, 1, size, file->file);
        if (written == size) {
            rc = (int)size;
        } else {
            clearerr(file->file);
            rc = error_from_errno(errno);
        }
    }
    unlock_sd();
    return rc;
}

int prg32_sd_seek(int handle, uint32_t offset) {
    if (offset > (uint32_t)LONG_MAX) {
        return PRG32_SD_ERR_INVALID;
    }
    if (!lock_sd()) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    sd_file_t *file = file_of(handle);
    int rc;
    if (!file) {
        rc = PRG32_SD_ERR_HANDLE;
    } else {
        rc = fseek(file->file, (long)offset, SEEK_SET) == 0 ? 0 : error_from_errno(errno);
    }
    unlock_sd();
    return rc;
}

int prg32_sd_close(int handle) {
    if (!lock_sd()) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    sd_file_t *file = file_of(handle);
    int rc = 0;
    if (!file) {
        rc = PRG32_SD_ERR_HANDLE;
    } else {
        bool ok = fflush(file->file) == 0;
        ok = fsync(fileno(file->file)) == 0 && ok;
        int err = errno;
        ok = fclose(file->file) == 0 && ok;
        file->file = NULL;
        if (!ok) {
            rc = error_from_errno(err);
        }
    }
    unlock_sd();
    return rc;
}

int prg32_sd_size(const char *name) {
    char path[SD_PATH_MAX];
    int rc = app_file(name, path, sizeof(path));
    if (rc != 0) {
        return rc;
    }
    if (!lock_sd()) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    struct stat st;
    if (!g_mounted) {
        rc = PRG32_SD_ERR_UNAVAILABLE;
    } else if (stat(path, &st) != 0) {
        rc = error_from_errno(errno);
    } else if (S_ISDIR(st.st_mode)) {
        rc = PRG32_SD_ERR_NOT_FOUND;
    } else {
        rc = st.st_size > (off_t)INT_MAX ? INT_MAX : (int)st.st_size;
    }
    unlock_sd();
    return rc;
}

int prg32_sd_delete(const char *name) {
    char path[SD_PATH_MAX];
    int rc = app_file(name, path, sizeof(path));
    if (rc != 0) {
        return rc;
    }
    if (!lock_sd()) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    if (!g_mounted) {
        rc = PRG32_SD_ERR_UNAVAILABLE;
    } else {
        for (size_t i = 0; i < PRG32_SD_MAX_OPEN; ++i) {
            /* FAT ignores case, so "Map.dat" is the open "map.dat". */
            if (g_files[i].file && strcasecmp(g_files[i].name, name) == 0) {
                rc = PRG32_SD_ERR_INVALID;
            }
        }
        if (rc == 0 && unlink(path) != 0) {
            rc = error_from_errno(errno);
        }
    }
    unlock_sd();
    return rc;
}

int prg32_sd_list(uint32_t index, char *name, uint32_t capacity) {
    char dir_path[SD_PATH_MAX - PRG32_SD_NAME_MAX];
    if (!name || capacity == 0) {
        return PRG32_SD_ERR_INVALID;
    }
    if (app_dir(dir_path, sizeof(dir_path)) != 0) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    if (!lock_sd()) {
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    if (!g_mounted) {
        unlock_sd();
        return PRG32_SD_ERR_UNAVAILABLE;
    }
    DIR *dir = opendir(dir_path);
    if (!dir) {
        /* No folder yet: the cartridge has written no file. */
        int rc = errno == ENOENT ? PRG32_SD_ERR_NOT_FOUND : error_from_errno(errno);
        unlock_sd();
        return rc;
    }
    int rc = PRG32_SD_ERR_NOT_FOUND;
    uint32_t seen = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_type == DT_DIR || !prg32_sd_name_valid(entry->d_name, PRG32_SD_NAME_MAX)) {
            continue;
        }
        if (seen++ != index) {
            continue;
        }
        size_t len = strlen(entry->d_name);
        if (len + 1u > capacity) {
            rc = PRG32_SD_ERR_INVALID;
            break;
        }
        /* The name is valid, so at most PRG32_SD_NAME_MAX bytes. */
        size_t dir_len = strlen(dir_path);
        char path[SD_PATH_MAX + PRG32_SD_NAME_MAX + 2u];
        struct stat st;
        memcpy(path, dir_path, dir_len);
        path[dir_len] = '/';
        memcpy(path + dir_len + 1u, entry->d_name, len + 1u);
        if (stat(path, &st) != 0) {
            rc = error_from_errno(errno);
            break;
        }
        memcpy(name, entry->d_name, len + 1u);
        rc = st.st_size > (off_t)INT_MAX ? INT_MAX : (int)st.st_size;
        break;
    }
    closedir(dir);
    unlock_sd();
    return rc;
}

#else /* !CONFIG_PRG32_SD_CARD: a target without a card slot. */

void prg32_sd_init(void) {}
bool prg32_sd_built(void) { return false; }
int prg32_sd_mount(void) { return -1; }
void prg32_sd_unmount(void) {}
bool prg32_sd_mounted(void) { return false; }
const char *prg32_sd_status(void) { return "NOT BUILT"; }
const char *prg32_sd_last_error(void) { return "no microSD card slot on this target"; }

int prg32_sd_space(uint64_t *total_bytes, uint64_t *free_bytes) {
    if (total_bytes) {
        *total_bytes = 0;
    }
    if (free_bytes) {
        *free_bytes = 0;
    }
    return -1;
}

int prg32_sd_cart_list(prg32_sd_cart_entry_t *entries, int max) {
    (void)entries;
    (void)max;
    return -1;
}

int prg32_sd_cart_load(const char *file, void **out, size_t *out_size) {
    (void)file;
    (void)out;
    (void)out_size;
    return PRG32_SD_ERR_UNAVAILABLE;
}

int prg32_cart_card_list(uint32_t index, char *name, uint32_t capacity) {
    (void)index;
    (void)name;
    (void)capacity;
    return PRG32_SD_ERR_UNAVAILABLE;
}

int prg32_sd_cart_run(const char *file) {
    (void)file;
    return -1;
}

int prg32_sd_cart_copy(const char *file, uint8_t slot) {
    (void)file;
    (void)slot;
    return -1;
}

int prg32_sd_cart_save(const char *file, const void *image, size_t size) {
    (void)file;
    (void)image;
    (void)size;
    return -1;
}

int prg32_sd_cart_delete(const char *file) {
    (void)file;
    return -1;
}

void prg32_sd_files_close_all(void) {}

int prg32_sd_available(void) { return 0; }

int prg32_sd_open(const char *name, uint32_t mode) {
    (void)name;
    (void)mode;
    return PRG32_SD_ERR_UNAVAILABLE;
}

int prg32_sd_read(int handle, void *buffer, uint32_t size) {
    (void)handle;
    (void)buffer;
    (void)size;
    return PRG32_SD_ERR_UNAVAILABLE;
}

int prg32_sd_eof(int handle) {
    (void)handle;
    return PRG32_SD_ERR_UNAVAILABLE;
}

int prg32_sd_write(int handle, const void *data, uint32_t size) {
    (void)handle;
    (void)data;
    (void)size;
    return PRG32_SD_ERR_UNAVAILABLE;
}

int prg32_sd_seek(int handle, uint32_t offset) {
    (void)handle;
    (void)offset;
    return PRG32_SD_ERR_UNAVAILABLE;
}

int prg32_sd_close(int handle) {
    (void)handle;
    return PRG32_SD_ERR_UNAVAILABLE;
}

int prg32_sd_size(const char *name) {
    (void)name;
    return PRG32_SD_ERR_UNAVAILABLE;
}

int prg32_sd_delete(const char *name) {
    (void)name;
    return PRG32_SD_ERR_UNAVAILABLE;
}

int prg32_sd_list(uint32_t index, char *name, uint32_t capacity) {
    (void)index;
    (void)name;
    (void)capacity;
    return PRG32_SD_ERR_UNAVAILABLE;
}

#endif
