#pragma once

/*
 * The audio self-test as a host sees it (Phase D increment 15): run the
 * engine's self-test scenarios (prg32_audio_selftest.h), hash each output with
 * SHA-256, keep the result, and describe it as JSON. Served by POST
 * /api/audio/selftest (prg32_http_games.c, the whole result in one reply) and
 * the device protocol's AUDIO_SELFTEST message (prg32_usb_protocol.c, one
 * page per 1,024-byte frame). See
 * docs/software/audio_engine.md#board-pcm-self-test.
 */

#include <stddef.h>

/* Run the self-test and keep its result, replacing the last one. Returns NULL,
 * or the error text of a refused or failed run: refused while a cartridge is
 * loaded, so the cartridge's own audio calls cannot interleave with the
 * scenarios. Takes seconds: the console plays silence meanwhile. */
const char *prg32_audio_selftest_report_run(void);

/* The kept result as JSON allocated with malloc (the caller frees it):
 * {"ok":true,"run":n,...,"outputs":[...],"next":k}. `start` is the first
 * output to list; outputs are added while the JSON stays within `max_bytes`
 * (0: no limit), and "next" names the first one left out. With no result
 * kept, or `start` past the outputs, an {"ok":false,"error":...} reply.
 * NULL only when no memory is left even for that. */
char *prg32_audio_selftest_report_page(unsigned start, size_t max_bytes);

/* {"ok":false,"error":"<message>"}, allocated with malloc. */
char *prg32_audio_selftest_report_error(const char *message);
