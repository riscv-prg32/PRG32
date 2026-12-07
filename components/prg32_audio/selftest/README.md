# Audio Self-Test Data

The five files the firmware's [audio self-test](../../../docs/software/audio_engine.md#board-pcm-self-test)
plays and cannot build itself (Phase D increment 16). They are copies of golden
outputs whose SHA-256 [`tests/golden/vectors.json`](../../../tests/golden/vectors.json)
records; `audio_selftest_data.c` embeds them in the firmware.

| File | Golden output | What it is |
|---|---|---|
| `bachdemo.aud0` | `aud0_bachdemo.bin` | The Bach demo cartridge's AUD0 block, packed from `cartridges/bachdemo/assets/audio.json` by `tools/prg32audio_pack.py` |
| `blackjack.aud0` | `aud0_blackjack.bin` | The Blackjack cartridge's AUD0 block, packed from `cartridges/blackjack/audio.json` |
| `mod_demo.mod` | `audio_mod_demo.mod` | The golden harness's original 4-channel MOD song (Phase D increment 9) |
| `mod8_song.mod` | `audio_mod8_song.mod` | The golden harness's original 8-channel MOD song (Phase D increment 12) |
| `modfunk_song.mod` | `audio_modfunk_song.mod` | The golden harness's original 4-channel MOD song that uses `EFx` (Phase D increment 19) |

Refresh them after an intended change to those outputs, with the vectors:

```bash
python3 tests/golden/golden.py --write-selftest-data
```

`tests/test_prg32_audio_selftest.py` fails when a copy differs from its
recorded vector.
