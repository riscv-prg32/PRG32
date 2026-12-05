# PRG32 Cartridges

This directory contains in-tree PRG32 cartridges. The main demos include
store-ready metadata and assets; Audio Pan Test is a source-only diagnostic.
Each can be built as a portable package for supported PRG32 targets.

- [Audio Pan Test](audiotest/README.md) cycles notes through stereo positions
  and reports the selected audio mode.

- [Bach Stereo Showcase](bachdemo/README.md) demonstrates eight-voice
  procedural audio with multiple waveforms, envelopes, filtering, and stereo
  panning through an original compact arrangement of Bach's *Prelude in C
  major*.
- [Blackjack](blackjack/README.md) is a complete casino blackjack game with
  solo and multiplayer modes, tested game rules, indexed graphics, persistent
  scores, and procedural audio.
- [MOD Demo](moddemo/README.md) plays an original 8-channel ProTracker
  module through the firmware's MOD player, showing panning, glissando,
  vibrato and tremolo waveforms, finetune and the Amiga filter (source-only;
  needs firmware with `audio_mod_extended`).
- [DeviceDemo+](devicedemo/README.md) is a cartridge-level hardware and runtime
  feature showcase covering graphics, input, audio, diagnostics, Wi-Fi, and
  score APIs.
- [Performance Test](performancetest/README.md) is the reference cartridge for
  reproducible measurements through the public performance broker ABI.
- [Poing Wall](poingwall/README.md) bounces one ball across the screens of
  several networked consoles, and is the visual test of the multiplayer protocol.
- [Poing](poing/README.md) is a real-time procedural graphics showcase featuring
  a textured bouncing sphere, perspective grid, lighting, and synchronized
  impact audio.
