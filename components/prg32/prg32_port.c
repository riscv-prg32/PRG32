/* Platform primitives for ESP32-C6, ESP32-P4, and ESP32-C3 QEMU; see
 * prg32_port.h. */
#include "prg32_port.h"
#include "prg32.h"
#include "prg32_audio_stats.h"
#include "sdkconfig.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "soc/soc_caps.h"

#if SOC_CACHE_INTERNAL_MEM_VIA_L1CACHE
/* ESP32-P4: the CPU reaches internal SRAM through L1 caches. */
#include "esp_cache.h"
#define PRG32_PORT_SRAM_CACHED 1
#else
#define PRG32_PORT_SRAM_CACHED 0
#endif

static const char *TAG = "prg32_port";

#if PRG32_PORT_SRAM_CACHED
/* Widen [buffer, buffer + size) to whole cache lines (PRG32_PORT_EXEC_ALIGN
 * is a multiple of every L1 line of the P4). */
static void cache_line_range(const void *buffer, size_t size,
                             uintptr_t *start, size_t *length) {
    const uintptr_t line = PRG32_PORT_EXEC_ALIGN;
    uintptr_t first = (uintptr_t)buffer & ~(line - 1u);
    uintptr_t end = ((uintptr_t)buffer + size + line - 1u) & ~(line - 1u);
    *start = first;
    *length = (size_t)(end - first);
}
#endif

int prg32_port_exec_check(const void *code, size_t size) {
    if (!code || size == 0) {
        return 0;
    }
    const uint8_t *first = (const uint8_t *)code;
    const uint8_t *last = first + size - 1;
    return esp_ptr_executable(first) && esp_ptr_executable(last);
}

void prg32_port_exec_prepare(void *code, size_t size) {
    (void)code;
    (void)size;
    /* Internal SRAM on ESP32-C6 and ESP32-C3: nothing to do. */
}

void prg32_port_exec_sync(void *code, size_t size) {
#if PRG32_PORT_SRAM_CACHED
    /* ESP32-P4. The copied code may still sit in the L1 data cache, and the
     * instruction caches of both cores may hold the previous cartridge.
     * Write the data cache back to SRAM first, then drop those lines from
     * every cache, so the next fetch on either core reads the new bytes.
     * prg32_cart_exec is aligned to PRG32_PORT_EXEC_ALIGN and its size is a
     * multiple of it, so the widened range never leaves the window. */
    if (code && size > 0) {
        uintptr_t start;
        size_t length;
        cache_line_range(code, size, &start, &length);
        esp_err_t err = esp_cache_msync((void *)start, length,
                                        ESP_CACHE_MSYNC_FLAG_DIR_C2M |
                                        ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
        if (err == ESP_OK) {
            err = esp_cache_msync((void *)start, length,
                                  ESP_CACHE_MSYNC_FLAG_DIR_M2C |
                                  ESP_CACHE_MSYNC_FLAG_TYPE_INST);
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "exec sync 0x%08lx+%lu failed: %s",
                     (unsigned long)start, (unsigned long)length,
                     esp_err_to_name(err));
        }
    }
#else
    (void)code;
    (void)size;
    /* ESP32-C6 and ESP32-C3: the execution window is internal SRAM with no
     * cache in front of it, so ordering the stores before later instruction
     * fetches is enough. */
#endif
    __asm__ volatile("fence.i" ::: "memory");
}

uint64_t prg32_port_time_us(void) {
    return (uint64_t)esp_timer_get_time();
}

const char *prg32_port_reset_reason(void) {
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON:    return "POWERON";
    case ESP_RST_EXT:        return "EXT";
    case ESP_RST_SW:         return "SW";
    case ESP_RST_PANIC:      return "PANIC";
    case ESP_RST_INT_WDT:    return "INT_WDT";
    case ESP_RST_TASK_WDT:   return "TASK_WDT";
    case ESP_RST_WDT:        return "WDT";
    case ESP_RST_DEEPSLEEP:  return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:   return "BROWNOUT";
    case ESP_RST_SDIO:       return "SDIO";
    case ESP_RST_USB:        return "USB";
    case ESP_RST_JTAG:       return "JTAG";
    case ESP_RST_EFUSE:      return "EFUSE";
    case ESP_RST_PWR_GLITCH: return "PWR_GLITCH";
    case ESP_RST_CPU_LOCKUP: return "CPU_LOCKUP";
    default:                 return "UNKNOWN";
    }
}

/* The cartridge ABI clock (index 0). It was defined, identically, in each
 * display backend; it belongs to the platform, not to the display. */
uint32_t prg32_ticks_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000u);
}

void *prg32_port_dma_alloc(size_t size) {
#if PRG32_PORT_SRAM_CACHED
    /* Whole cache lines, so a later invalidation cannot drop a neighbour. */
    size_t rounded = (size + PRG32_PORT_EXEC_ALIGN - 1u) &
                     ~(size_t)(PRG32_PORT_EXEC_ALIGN - 1u);
    void *buffer = heap_caps_aligned_calloc(PRG32_PORT_EXEC_ALIGN, 1, rounded,
                                            MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    return buffer;
#else
    return heap_caps_calloc(1, size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
#endif
}

void prg32_port_dma_free(void *buffer) {
    heap_caps_free(buffer);
}

uint32_t prg32_port_psram_size(void) {
#if defined(CONFIG_SPIRAM) && CONFIG_SPIRAM
    return (uint32_t)heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
#else
    return 0;
#endif
}

uint32_t prg32_port_psram_free(void) {
#if defined(CONFIG_SPIRAM) && CONFIG_SPIRAM
    return (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
#else
    return 0;
#endif
}

void *prg32_port_malloc_large(size_t size) {
#if defined(CONFIG_SPIRAM) && CONFIG_SPIRAM
    void *buffer = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buffer) {
        return buffer;
    }
#endif
    return malloc(size);
}

void prg32_port_dma_sync_for_device(const void *buffer, size_t size) {
#if PRG32_PORT_SRAM_CACHED
    /* Write the CPU's stores back to SRAM, where the DMA engine reads.
     * Write-back of a partial line is safe, so no widening is needed. */
    if (buffer && size > 0) {
        esp_cache_msync((void *)buffer, size,
                        ESP_CACHE_MSYNC_FLAG_DIR_C2M |
                        ESP_CACHE_MSYNC_FLAG_TYPE_DATA |
                        ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    }
#else
    (void)buffer;
    (void)size;
    /* No data cache in front of internal SRAM on ESP32-C6 and ESP32-C3. */
#endif
}

void prg32_port_dma_sync_for_cpu(void *buffer, size_t size) {
#if PRG32_PORT_SRAM_CACHED
    /* Drop stale cached lines so the CPU reads what the DMA engine wrote.
     * Invalidation works on whole lines and would also drop a neighbour's
     * unsaved stores, so it runs only on whole-line buffers, such as those of
     * prg32_port_dma_alloc(). For any other buffer the ESP-IDF driver has
     * already copied the data through an aligned buffer of its own (the SPI
     * master does so on this target), and nothing is left to do. */
    const uintptr_t line = PRG32_PORT_EXEC_ALIGN;
    if (buffer && size > 0 && ((uintptr_t)buffer % line) == 0u &&
        (size % line) == 0u) {
        esp_cache_msync(buffer, size,
                        ESP_CACHE_MSYNC_FLAG_DIR_M2C |
                        ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
    }
#else
    (void)buffer;
    (void)size;
#endif
}

#if defined(CONFIG_IDF_TARGET_ESP32P4) && CONFIG_IDF_TARGET_ESP32P4 && \
    ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(5, 5, 0)
/* ESP-IDF 5.4 splits the P4 SRAM linker sections into _low and _high;
 * ESP-IDF 5.5+ unifies them under _bss_start/_end and _data_start/_end. */
extern uint8_t _bss_start_low, _bss_end_low, _bss_start_high, _bss_end_high;
extern uint8_t _data_start_low, _data_end_low, _data_start_high, _data_end_high;

void prg32_port_static_ram(uint32_t *bss_bytes, uint32_t *data_bytes) {
    *bss_bytes = (uint32_t)((&_bss_end_low - &_bss_start_low) +
                            (&_bss_end_high - &_bss_start_high));
    *data_bytes = (uint32_t)((&_data_end_low - &_data_start_low) +
                             (&_data_end_high - &_data_start_high));
}
#else
extern uint8_t _bss_start, _bss_end, _data_start, _data_end;

void prg32_port_static_ram(uint32_t *bss_bytes, uint32_t *data_bytes) {
    *bss_bytes = (uint32_t)(&_bss_end - &_bss_start);
    *data_bytes = (uint32_t)(&_data_end - &_data_start);
}
#endif

void prg32_port_get_caps(prg32_port_caps_t *caps) {
    if (!caps) {
        return;
    }
    caps->target = CONFIG_IDF_TARGET;
#if defined(CONFIG_PRG32_DISPLAY_QEMU_RGB) && CONFIG_PRG32_DISPLAY_QEMU_RGB
    caps->display = "qemu-rgb";
#elif defined(CONFIG_PRG32_DISPLAY_LT8912B) && CONFIG_PRG32_DISPLAY_LT8912B
    caps->display = "lt8912b";
#else
    caps->display = "ili9341";
#endif
    caps->exec_base = prg32_cart_load_addr();
    caps->exec_size = (uint32_t)prg32_cart_ram_size();
    caps->exec_ok = (uint8_t)prg32_port_exec_check((const void *)caps->exec_base,
                                                   caps->exec_size);
    caps->game_w = PRG32_GAME_W;
    caps->game_h = PRG32_GAME_H;
    caps->cart_slots = PRG32_CART_SLOT_COUNT;
    caps->cpu_cores = SOC_CPU_CORES_NUM;
#if defined(CONFIG_PRG32_AUDIO_ENABLED) && CONFIG_PRG32_AUDIO_ENABLED
    caps->audio_enabled = 1;
    caps->audio_max_voices = CONFIG_PRG32_AUDIO_MAX_VOICES;
    caps->audio_sample_rate = CONFIG_PRG32_AUDIO_SAMPLE_RATE;
    caps->audio_engine_rate = PRG32_AUDIO_ENGINE_RATE;
#if defined(CONFIG_PRG32_AUDIO_MODE_STEREO) && CONFIG_PRG32_AUDIO_MODE_STEREO
    caps->audio_stereo = 1;
#else
    caps->audio_stereo = 0;
#endif
#else
    caps->audio_enabled = 0;
    caps->audio_stereo = 0;
    caps->audio_max_voices = 0;
    caps->audio_sample_rate = 0;
    caps->audio_engine_rate = 0;
#endif
}

void prg32_port_log_caps(void) {
    prg32_port_caps_t caps;
    prg32_port_get_caps(&caps);
    ESP_LOGI(TAG,
             "target=%s cores=%u display=%s game=%ux%u exec=0x%08lx+%lu%s slots=%u "
             "audio=%s voices=%u rate=%lu engine=%lu",
             caps.target, (unsigned)caps.cpu_cores, caps.display,
             (unsigned)caps.game_w, (unsigned)caps.game_h,
             (unsigned long)caps.exec_base, (unsigned long)caps.exec_size,
             caps.exec_ok ? "" : " NOT-EXECUTABLE",
             (unsigned)caps.cart_slots,
             caps.audio_enabled ? (caps.audio_stereo ? "stereo" : "mono") : "off",
             (unsigned)caps.audio_max_voices, (unsigned long)caps.audio_sample_rate,
             (unsigned long)caps.audio_engine_rate);
    ESP_LOGI(TAG, "psram=%lu free=%lu (heap_caps only)",
             (unsigned long)prg32_port_psram_size(),
             (unsigned long)prg32_port_psram_free());
    ESP_LOGI(TAG, "last reset: %s", prg32_port_reset_reason());
}
