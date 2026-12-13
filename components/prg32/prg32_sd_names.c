/* Names on the microSD card: see prg32_sd_names.h. Plain C11, no ESP-IDF. */

#include "prg32_sd_names.h"

#include <string.h>

static bool portable_char(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}

static char upper(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

/* Windows refuses files named after its devices, with any extension, so a
 * card written by PRG32 must not hold one. */
static bool windows_device_name(const char *name) {
    static const char *const devices[] = {"CON", "PRN", "AUX", "NUL"};
    size_t stem = 0;
    while (name[stem] != '\0' && name[stem] != '.') {
        ++stem;
    }
    for (size_t i = 0; i < sizeof(devices) / sizeof(devices[0]); ++i) {
        if (stem == 3 && upper(name[0]) == devices[i][0] &&
            upper(name[1]) == devices[i][1] && upper(name[2]) == devices[i][2]) {
            return true;
        }
    }
    if (stem == 4 && name[3] >= '1' && name[3] <= '9') {
        char a = upper(name[0]), b = upper(name[1]), c = upper(name[2]);
        if ((a == 'C' && b == 'O' && c == 'M') || (a == 'L' && b == 'P' && c == 'T')) {
            return true;
        }
    }
    return false;
}

bool prg32_sd_name_valid(const char *name, size_t max_size) {
    if (!name || max_size < 2u) {
        return false;
    }
    size_t len = 0;
    while (len < max_size && name[len] != '\0') {
        if (!portable_char(name[len])) {
            return false;
        }
        ++len;
    }
    if (len == 0 || len >= max_size || name[0] == '.') {
        return false;
    }
    return !windows_device_name(name);
}

int prg32_sd_app_folder(const char *app_id, char *out, size_t out_size) {
    if (!out || out_size < 2u) {
        return -1;
    }
    size_t len = 0;
    if (app_id) {
        while (app_id[len] != '\0' && len < PRG32_SD_FOLDER_MAX) {
            if (len + 1u >= out_size) {
                return -1;
            }
            char c = app_id[len];
            out[len] = portable_char(c) ? c : '_';
            ++len;
        }
    }
    /* FAT removes trailing dots from a name, so two identities that differ
     * only there would share a folder anyway: drop them here, visibly. */
    while (len > 0 && out[len - 1u] == '.') {
        --len;
    }
    if (len == 0) {
        out[len++] = '_';
    }
    if (out[0] == '.') {
        out[0] = '_';
    }
    out[len] = '\0';
    if (windows_device_name(out)) {
        /* "CON" becomes "_ON": no longer a device name, same length. */
        out[0] = '_';
    }
    return 0;
}

int prg32_sd_cart_file_name(const char *store_id, char *out, size_t out_size) {
    static const char suffix[] = ".prg32";
    char folder[PRG32_SD_FOLDER_MAX + 1u];
    if (!out || prg32_sd_app_folder(store_id, folder, sizeof(folder)) != 0) {
        return -1;
    }
    size_t len = strlen(folder);
    if (len + sizeof(suffix) > out_size) {
        return -1;
    }
    memcpy(out, folder, len);
    memcpy(out + len, suffix, sizeof(suffix));
    return 0;
}

bool prg32_sd_is_cart_file(const char *name) {
    static const char suffix[] = ".PRG32";
    if (!name) {
        return false;
    }
    size_t len = strlen(name);
    size_t suffix_len = sizeof(suffix) - 1u;
    if (len <= suffix_len) {
        return false;
    }
    for (size_t i = 0; i < suffix_len; ++i) {
        if (upper(name[len - suffix_len + i]) != suffix[i]) {
            return false;
        }
    }
    return true;
}

const char *prg32_sd_fopen_mode(uint32_t mode) {
    switch (mode) {
    case 0u:
        return "rb";
    case 1u:
        return "wb";
    case 2u:
        return "ab";
    default:
        return NULL;
    }
}
