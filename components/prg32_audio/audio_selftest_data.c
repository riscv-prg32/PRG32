/* The firmware's copies of the audio self-test's data (Phase D increment 16,
 * prg32_audio_selftest.h): the Bach demo and Blackjack AUD0 blocks and the
 * golden harness's three MOD songs (the EFx song since increment 19), embedded from components/prg32_audio/selftest/
 * by CMakeLists.txt (EMBED_FILES). They are golden outputs, copied by
 * `python3 tests/golden/golden.py --write-selftest-data`; the unit tests check
 * them against tests/golden/vectors.json. Read in place from flash: the AUD0
 * loader and the MOD player only read the bytes they are given. */
#include "prg32_audio_selftest.h"

extern const uint8_t _binary_bachdemo_aud0_start[];
extern const uint8_t _binary_bachdemo_aud0_end[];
extern const uint8_t _binary_blackjack_aud0_start[];
extern const uint8_t _binary_blackjack_aud0_end[];
extern const uint8_t _binary_mod_demo_mod_start[];
extern const uint8_t _binary_mod_demo_mod_end[];
extern const uint8_t _binary_mod8_song_mod_start[];
extern const uint8_t _binary_mod8_song_mod_end[];
extern const uint8_t _binary_modfunk_song_mod_start[];
extern const uint8_t _binary_modfunk_song_mod_end[];

const prg32_audio_selftest_data_t *prg32_audio_selftest_builtin_data(void) {
    static prg32_audio_selftest_data_t data;
    if (!data.blobs[PRG32_AUDIO_SELFTEST_DATA_BACHDEMO].bytes) {
        data.blobs[PRG32_AUDIO_SELFTEST_DATA_BACHDEMO] = (prg32_audio_selftest_blob_t){
            _binary_bachdemo_aud0_start,
            (size_t)(_binary_bachdemo_aud0_end - _binary_bachdemo_aud0_start)};
        data.blobs[PRG32_AUDIO_SELFTEST_DATA_BLACKJACK] = (prg32_audio_selftest_blob_t){
            _binary_blackjack_aud0_start,
            (size_t)(_binary_blackjack_aud0_end - _binary_blackjack_aud0_start)};
        data.blobs[PRG32_AUDIO_SELFTEST_DATA_MOD_DEMO] = (prg32_audio_selftest_blob_t){
            _binary_mod_demo_mod_start,
            (size_t)(_binary_mod_demo_mod_end - _binary_mod_demo_mod_start)};
        data.blobs[PRG32_AUDIO_SELFTEST_DATA_MOD8] = (prg32_audio_selftest_blob_t){
            _binary_mod8_song_mod_start,
            (size_t)(_binary_mod8_song_mod_end - _binary_mod8_song_mod_start)};
        data.blobs[PRG32_AUDIO_SELFTEST_DATA_MOD_FUNK] = (prg32_audio_selftest_blob_t){
            _binary_modfunk_song_mod_start,
            (size_t)(_binary_modfunk_song_mod_end - _binary_modfunk_song_mod_start)};
    }
    return &data;
}
