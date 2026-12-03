/* Platform primitives for ESP32-C6 and ESP32-C3 QEMU; see prg32_port.h. */
#include "prg32_port.h"
#include "prg32.h"
#include "sdkconfig.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "soc/soc_caps.h"

static const char *TAG = "prg32_port";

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
    (void)code;
    (void)size;
    /* The execution window is internal SRAM on both targets (no instruction
     * cache in front of it): ordering the stores before later instruction
     * fetches is enough. */
    __asm__ volatile("fence.i" ::: "memory");
}

uint64_t prg32_port_time_us(void) {
    return (uint64_t)esp_timer_get_time();
}

/* The cartridge ABI clock (index 0). It was defined, identically, in each
 * display backend; it belongs to the platform, not to the display. */
uint32_t prg32_ticks_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000u);
}

void *prg32_port_dma_alloc(size_t size) {
    return heap_caps_calloc(1, size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
}

void prg32_port_dma_free(void *buffer) {
    heap_caps_free(buffer);
}

void prg32_port_dma_sync_for_device(const void *buffer, size_t size) {
    (void)buffer;
    (void)size;
    /* No data cache in front of internal SRAM on ESP32-C6 and ESP32-C3. */
}

void prg32_port_dma_sync_for_cpu(void *buffer, size_t size) {
    (void)buffer;
    (void)size;
}

void prg32_port_get_caps(prg32_port_caps_t *caps) {
    if (!caps) {
        return;
    }
    caps->target = CONFIG_IDF_TARGET;
#if defined(CONFIG_PRG32_DISPLAY_QEMU_RGB) && CONFIG_PRG32_DISPLAY_QEMU_RGB
    caps->display = "qemu-rgb";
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
#endif
}

void prg32_port_log_caps(void) {
    prg32_port_caps_t caps;
    prg32_port_get_caps(&caps);
    ESP_LOGI(TAG,
             "target=%s cores=%u display=%s game=%ux%u exec=0x%08lx+%lu%s slots=%u "
             "audio=%s voices=%u rate=%lu",
             caps.target, (unsigned)caps.cpu_cores, caps.display,
             (unsigned)caps.game_w, (unsigned)caps.game_h,
             (unsigned long)caps.exec_base, (unsigned long)caps.exec_size,
             caps.exec_ok ? "" : " NOT-EXECUTABLE",
             (unsigned)caps.cart_slots,
             caps.audio_enabled ? (caps.audio_stereo ? "stereo" : "mono") : "off",
             (unsigned)caps.audio_max_voices, (unsigned long)caps.audio_sample_rate);
}
