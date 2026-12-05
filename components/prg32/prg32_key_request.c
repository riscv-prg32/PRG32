#include "prg32_key_request.h"

#include "prg32.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The request parser of the KEY message, moved here unchanged from
 * prg32_usb_protocol.c so that POST /api/key shares it (Phase D increment 18).
 * See prg32_key_request.h. */

void prg32_key_request_add_active(cJSON *root) {
    uint32_t active = prg32_controller_remote_active();
    cJSON *list = cJSON_AddArrayToObject(root, "active");
    for (int i = 0; list && i < PRG32_REMOTE_KEY_COUNT; ++i) {
        const char *name = prg32_controller_remote_name(i);
        if (active & prg32_controller_remote_bit(name)) {
            cJSON_AddItemToArray(list, cJSON_CreateString(name));
        }
    }
}

/* Convert the "keys" array to a button mask. An unknown name refuses the
 * whole request, so a typing mistake never presses half a chord. */
static bool key_mask_from_json(cJSON *keys, uint32_t *mask, char *reason,
                               size_t reason_size) {
    *mask = 0;
    cJSON *key = NULL;
    cJSON_ArrayForEach(key, keys) {
        uint32_t bit = cJSON_IsString(key)
                           ? prg32_controller_remote_bit(key->valuestring)
                           : 0;
        if (bit == 0) {
            snprintf(reason, reason_size, "unknown key %.16s",
                     cJSON_IsString(key) ? key->valuestring : "(not a string)");
            return false;
        }
        *mask |= bit;
    }
    return true;
}

/* The hold_ms field as an unsigned 32-bit number (a fraction is cut off, as
 * the protocol always did). */
static bool hold_from_json(cJSON *request, uint32_t *hold_ms) {
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(request, "hold_ms");
    if (!cJSON_IsNumber(value) || value->valuedouble < 0 ||
        value->valuedouble > 4294967295.0) {
        return false;
    }
    *hold_ms = (uint32_t)value->valuedouble;
    return true;
}

const char *prg32_key_request_apply(const char *json, size_t size, char *reason,
                                    size_t reason_size) {
    cJSON *request = json ? cJSON_ParseWithLength(json, size) : NULL;
    const cJSON *action_item =
        request ? cJSON_GetObjectItemCaseSensitive(request, "action") : NULL;
    const char *action = cJSON_IsString(action_item) ? action_item->valuestring : NULL;
    cJSON *keys = request ? cJSON_GetObjectItemCaseSensitive(request, "keys") : NULL;
    bool release = action && strcmp(action, "release") == 0;
    const char *error = NULL;
    uint32_t mask = 0;
    uint32_t hold_ms = PRG32_KEY_HOLD_DEFAULT_MS;

    if (!request) {
        error = "invalid key request";
    } else if (action && !release && strcmp(action, "press") != 0) {
        error = "invalid key action";
    } else if (keys && !cJSON_IsArray(keys)) {
        error = "keys must be an array";
    } else if (keys && !key_mask_from_json(keys, &mask, reason, reason_size)) {
        error = reason;
    } else if (!release && mask == 0) {
        error = "missing keys";
    } else if (cJSON_GetObjectItemCaseSensitive(request, "hold_ms") &&
               (!hold_from_json(request, &hold_ms) || hold_ms == 0 ||
                hold_ms > PRG32_KEY_HOLD_MAX_MS)) {
        error = "invalid hold_ms";
    }
    cJSON_Delete(request);
    if (error) {
        return error;
    }

    if (release) {
        /* A release that names no key releases all of them. */
        prg32_controller_remote_release(mask ? mask : UINT32_MAX);
    } else {
        prg32_controller_remote_press(mask, hold_ms);
    }
    return NULL;
}
