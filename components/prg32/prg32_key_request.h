#pragma once

/*
 * Remote key requests, shared by the device protocol's KEY message
 * (prg32_usb_protocol.c) and POST /api/key (prg32_http_games.c, Phase D
 * increment 18). One parser, so both transports accept the same JSON and
 * refuse it with the same errors:
 *
 *   {"action":"press","keys":["UP","A"],"hold_ms":200}
 *
 * See docs/software/usb_protocol.md#key-messages.
 */

#include <stddef.h>

#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A press lasts PRG32_KEY_HOLD_DEFAULT_MS unless the request sets hold_ms. A
 * full-screen present takes about 150 ms, so the default outlasts one slow
 * frame. The maximum releases a key whose host disappeared without sending a
 * release. */
#define PRG32_KEY_HOLD_DEFAULT_MS 200u
#define PRG32_KEY_HOLD_MAX_MS 60000u

/* Parse a KEY request of `size` bytes and press or release the keys it names.
 * Returns NULL when it was applied, or the error text when it was refused,
 * with no key changed. An unknown key name is written into `reason`, which
 * the returned text then points to. */
const char *prg32_key_request_apply(const char *json, size_t size, char *reason,
                                    size_t reason_size);

/* Add "active": the names of the remote keys still down. */
void prg32_key_request_add_active(cJSON *root);

#ifdef __cplusplus
}
#endif
