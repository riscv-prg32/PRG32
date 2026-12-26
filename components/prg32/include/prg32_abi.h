#pragma once

#include <stdint.h>
#include "prg32_abi_hash.h"
#include "prg32_abi_index.h"

#define PRG32_ABI_MAGIC 0x49424150u

#define PRG32_FEATURE_AUDIO        (1u << 0)
#define PRG32_FEATURE_WIFI         (1u << 1)
#define PRG32_FEATURE_MULTIPLAYER  (1u << 2)
#define PRG32_FEATURE_METRICS      (1u << 3)
#define PRG32_FEATURE_AUDIO_PLUS   (1u << 4)
#define PRG32_FEATURE_KEYBOARD     (1u << 5)
#define PRG32_FEATURE_TILEMAP      (1u << 6)
#define PRG32_FEATURE_PLATFORMER   (1u << 7)
#define PRG32_FEATURE_SPRITES      (1u << 8)
#define PRG32_FEATURE_SAVES        (1u << 9)
/* 16-bit PCM samples in AUDIO blocks (Phase D increment 5). A feature bit
 * without new table entries: the ABI hash and minor do not change, and a
 * cartridge that requires it is refused by firmware that lacks it. */
#define PRG32_FEATURE_AUDIO_PCM16  (1u << 10)
/* Music and SFX buses and lost-voice counters (Phase D increment 6, ABI 1.10):
 * prg32_audio_set_bus_volume, prg32_audio_set_channel_bus,
 * prg32_audio_loss_count, prg32_audio_free_voices. */
#define PRG32_FEATURE_AUDIO_BUSES  (1u << 11)
/* Scheduled audio calls (Phase D increment 7, ABI 1.11): prg32_audio_clock_ms,
 * prg32_audio_note_at, prg32_audio_note_off_at, prg32_audio_play_sample_at. */
#define PRG32_FEATURE_AUDIO_SCHEDULE (1u << 12)
/* Voices and reserves (Phase D increment 8, ABI 1.12): prg32_audio_voice_count,
 * prg32_audio_reserve_voices, prg32_audio_bus_voices. */
#define PRG32_FEATURE_AUDIO_VOICES (1u << 13)
/* MOD playback (Phase D increment 9, ABI 1.13): prg32_audio_mod_play,
 * prg32_audio_mod_stop, prg32_audio_mod_position. */
#define PRG32_FEATURE_AUDIO_MOD (1u << 14)
/* Samples of 65536 frames and more (Phase D increment 10, finding 10): they
 * end and loop where they should; older firmware wraps their position after
 * frame 65535. Like PRG32_FEATURE_AUDIO_PCM16 a bit without new table
 * entries: the ABI hash and minor do not change. cartridge build requires it
 * for an AUDIO block with such a sample; a cartridge passing a module with a
 * sample over 65535 bytes to prg32_audio_mod_play should require it too. */
#define PRG32_FEATURE_AUDIO_LONG_SAMPLES (1u << 15)
/* The full MOD player (Phase D increment 12): modules of 1 to 32 channels
 * (up to the voice count; more return PRG32_AUDIO_MOD_ERR_CHANNELS), every E
 * command (E0x filter, E3x glissando, E4x and E7x waveforms, E5x finetune,
 * E8x panning; EFx is read and ignored, until PRG32_FEATURE_AUDIO_MOD_INVERT_LOOP)
 * and 8xx panning. A bit without new
 * table entries: the ABI hash and minor do not change. Older firmware refuses
 * a module of other than 4 channels and ignores those effects. */
#define PRG32_FEATURE_AUDIO_MOD_EXTENDED (1u << 16)
/* Channel mix per bus and scheduled mix calls (Phase D increment 13, ABI
 * 1.14): prg32_audio_set_mix_mode, prg32_audio_set_channel_volume_at,
 * prg32_audio_set_channel_pan_at, prg32_audio_set_bus_volume_at,
 * prg32_audio_set_tempo_at. */
#define PRG32_FEATURE_AUDIO_MIX (1u << 17)
/* Voice handles and sample release (Phase D increment 14, ABI 1.15):
 * prg32_audio_play_sample_handle, prg32_audio_note_handle,
 * prg32_audio_voice_playing, _stop, _release, _set_volume, _set_pan,
 * _set_pitch, and prg32_audio_release_sample. */
#define PRG32_FEATURE_AUDIO_HANDLES (1u << 18)
/* Typed keys (Phase E, ABI 1.16): prg32_read_key. Firmware with the bit
 * returns keyboard characters where a keyboard exists (a USB keyboard on the
 * ESP32-P4, the QEMU keyboard) and 0 on boards without one. */
#define PRG32_FEATURE_READ_KEY (1u << 19)
/* Mouse (Phase E, ABI 1.16): prg32_read_mouse. Firmware with the bit
 * returns movement and buttons where a mouse exists (a USB mouse on the
 * ESP32-P4) and 0, no mouse, on boards without one. */
#define PRG32_FEATURE_READ_MOUSE (1u << 20)
/* Save writes limited per slot (Phase F increment 12): a changed write less
 * than PRG32_SAVE_MIN_INTERVAL_MS (1000 ms) after the slot's last changed
 * write returns PRG32_SAVE_ERR_BUSY and writes nothing; a write equal to the
 * stored save returns 0 without a flash write. A bit without new table
 * entries: the ABI hash and minor do not change. Older firmware takes every
 * write. */
#define PRG32_FEATURE_SAVE_MIN_INTERVAL (1u << 21)
/* EFx, ProTracker's invert loop, in the MOD player (Phase D increment 19):
 * the effect inverts the bytes of a sample's loop one by one, kept in RAM
 * so the module itself is never written. A bit without new table entries:
 * the ABI hash and minor do not change. Older firmware reads EFx and
 * ignores it. */
#define PRG32_FEATURE_AUDIO_MOD_INVERT_LOOP (1u << 22)
/* Files on the microSD card (ABI 1.19, 2026-12-13): prg32_sd_available,
 * prg32_sd_open and the other prg32_sd_* calls of prg32.h. Every target
 * provides the calls; on one without a card slot or a card they return
 * PRG32_SD_ERR_UNAVAILABLE, so a cartridge can require the bit and still
 * run there, checking prg32_sd_available() first. */
#define PRG32_FEATURE_SD_FILES (1u << 23)
/* Ctrl and Alt on typed keys (ABI 1.20, 2026-12-15, pull request 65):
 * prg32_read_key() returns PRG32_KEY_MOD_CTRL and PRG32_KEY_MOD_ALT in the
 * high byte of a key a USB keyboard typed with them held. A bit without new
 * table entries. Older firmware returns the character alone. */
#define PRG32_FEATURE_KEY_MODIFIERS (1u << 24)
/* Cartridges on the microSD card (ABI 1.21, 2026-12-25): prg32_cart_card_list
 * and prg32_cart_card_run. Every target provides the calls; without a card
 * they return PRG32_SD_ERR_UNAVAILABLE. */
#define PRG32_FEATURE_SD_CARTS (1u << 25)
/* Web requests (ABI 1.21, 2026-12-25): the prg32_web_* calls and
 * prg32_store_install. Every target provides them; without a network a
 * request ends in PRG32_WEB_ERR_CONNECT. */
#define PRG32_FEATURE_WEB (1u << 26)
/* Icons of stored cartridges (ABI 1.22, 2026-12-26): prg32_cart_icon_read.
 * Every target provides it. */
#define PRG32_FEATURE_CART_ICON (1u << 27)

typedef struct prg32_abi_table {
    uint32_t magic;
    uint16_t abi_major;
    uint16_t abi_minor;
    uint16_t struct_size;
    uint16_t fn_count;
    uint32_t abi_hash;
    uint32_t provided_features;
    const void *functions[PRG32_ABI_FN_COUNT];
} prg32_abi_table_t;

extern const prg32_abi_table_t prg32_abi_table;

/* Retired ABI slots (prg32_abi.json "retired") point here: an old cartridge's call
 * returns 0 and does nothing. Never reinterpreted as another call. */
int prg32_abi_retired_silent(void);
