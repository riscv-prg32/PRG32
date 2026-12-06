#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Waiting for the audio output (Phase F increment 8). Not part of the
 * cartridge ABI.
 *
 * A flash erase stops the audio task on every core while the I2S DMA keeps
 * playing the buffers already queued (docs/software/save_abi.md#audio-during-a-compaction).
 * Before the save store starts the next erase, it calls this to let the
 * audio task fill the queue again.
 *
 * Waits until at most one I2S DMA buffer is free (every other one holds
 * sound not yet played), or until max_wait_ms have passed, sleeping one tick
 * at a time. Returns true when the queue was full, false on the time limit,
 * and false at once when no I2S output runs (QEMU, audio off, or before the
 * first buffer).
 */
bool prg32_audio_wait_output_full(uint32_t max_wait_ms);

#ifdef __cplusplus
}
#endif
