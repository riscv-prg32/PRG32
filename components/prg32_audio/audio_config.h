#ifndef PRG32_AUDIO_CONFIG_H
#define PRG32_AUDIO_CONFIG_H

#include "sdkconfig.h"

#ifndef CONFIG_PRG32_AUDIO_ENABLED
#define CONFIG_PRG32_AUDIO_ENABLED 0
#endif

#if CONFIG_PRG32_DISPLAY_QEMU_RGB
#define PRG32_QEMU_AUDIO_REDIRECT 1
#else
#define PRG32_QEMU_AUDIO_REDIRECT 0
#endif

#ifndef CONFIG_PRG32_AUDIO_SAMPLE_RATE
#define CONFIG_PRG32_AUDIO_SAMPLE_RATE 22050
#endif

/* The core the audio task is pinned to; -1 is no affinity, the only value on
 * single-core chips (Kconfig PRG32_AUDIO_TASK_CORE_CHOICE). */
#ifndef CONFIG_PRG32_AUDIO_TASK_CORE
#define CONFIG_PRG32_AUDIO_TASK_CORE -1
#endif

#ifndef CONFIG_PRG32_AUDIO_MAX_VOICES
#define CONFIG_PRG32_AUDIO_MAX_VOICES 6
#endif

#ifndef CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO
#define CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO -1
#endif

#ifndef CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO
#define CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO -1
#endif

#ifndef CONFIG_PRG32_AUDIO_I2S_DATA_GPIO
#define CONFIG_PRG32_AUDIO_I2S_DATA_GPIO -1
#endif

#ifndef CONFIG_PRG32_AUDIO_I2S_SD_GPIO
#define CONFIG_PRG32_AUDIO_I2S_SD_GPIO -1
#endif

#if CONFIG_PRG32_AUDIO_MODE_STEREO
#define PRG32_AUDIO_DEFAULT_MODE PRG32_AUDIO_MODE_STEREO
#else
#define PRG32_AUDIO_DEFAULT_MODE PRG32_AUDIO_MODE_MONO
#endif

#define PRG32_AUDIO_MAX_SAMPLES 64
#define PRG32_AUDIO_MAX_INSTRUMENTS 32
#define PRG32_AUDIO_MAX_TRACKS 16

#if PRG32_QEMU_AUDIO_REDIRECT
#define PRG32_AUDIO_MIX_FRAMES 441
#else
#define PRG32_AUDIO_MIX_FRAMES 128
#endif

/* PRG32_AUDIO_ENGINE_RATE, the engine's one logical sample rate. */
#include "prg32_audio_stats.h"

/* Engine block of the output stage: when it resamples, the engine renders
 * blocks of this many frames whatever the output buffer, the same on every
 * board, so tracker events fall on the same engine frames (the ESP32-C6's
 * 128-frame buffer). */
#define PRG32_AUDIO_ENGINE_BLOCK_FRAMES 128u

#define PRG32_AUDIO_FP_SHIFT 16
#define PRG32_AUDIO_PITCH_BASE 1024u

#endif
