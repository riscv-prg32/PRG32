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

/*
 * TYPE requests (Phase E increment 5): text for prg32_read_key().
 *
 *   {"text":"hello\n"}
 *
 * The text is typed whole or refused with no key added: at most
 * PRG32_TYPE_MAX_CHARS characters, each one prg32_input_type_char() accepts,
 * and only when the typed-key queue has room for all of them. See
 * docs/software/usb_protocol.md#type-messages.
 */
#define PRG32_TYPE_MAX_CHARS 32u

/* Parse a TYPE request of `size` bytes and queue its characters. Returns NULL
 * when they were queued, with *typed the number of characters and *pending
 * the keys now waiting to be read, or the error text when it was refused. An
 * error that names a character is written into `reason`. */
const char *prg32_type_request_apply(const char *json, size_t size, char *reason,
                                     size_t reason_size, unsigned *typed,
                                     unsigned *pending);

#ifdef __cplusplus
}
#endif
