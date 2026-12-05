#pragma once

/*
 * The audio stress test as a host sees it (Phase D increment 17): start,
 * stop, and describe a run of the engine's stress driver
 * (prg32_audio_stress.h) as JSON. Served by POST and GET /api/audio/stress
 * (prg32_http_games.c) and the device protocol's AUDIO_STRESS message
 * (prg32_usb_protocol.c). The firmware reports numbers only; the host checks
 * them against the limits (prg32/esp32c6/audio_stress_esp32c6.py). See
 * docs/software/audio_engine.md#board-stress-test.
 */

#include <stdint.h>

/* Start a run of `seconds` (0: PRG32_AUDIO_STRESS_DEFAULT_SECONDS). Returns
 * NULL, or the error text of a refused start: refused while a cartridge is
 * loaded, while a run or the audio self-test is active, or for a time outside
 * 1 to 600 s. */
const char *prg32_audio_stress_report_start(uint32_t seconds);

/* Ask a running test to stop early (it restores the engine state). */
void prg32_audio_stress_report_stop(void);

/* The current or last run as compact JSON (under 1,000 bytes, one device
 * protocol frame), allocated with malloc; the caller frees it. NULL only
 * when no memory is left. */
char *prg32_audio_stress_report_json(void);
