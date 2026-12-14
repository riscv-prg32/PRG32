# PRG32 Cartridge ABI Compatibility

- Treat `prg32/abi/prg32_abi.json` as the single source of truth for the portable
  cartridge ABI.
- Do not edit generated ABI files manually. Regenerate or check them with
  `python3 -m prg32 abi gen` and `python3 -m prg32 abi check`.
- ABI function indices are append-only. Never reorder, remove, or change
  existing function prototypes within the same ABI major version.
- The one exception is a retired entry, a minor-version change: the entry
  keeps its index, name, and types in the JSON and gains
  `"retired": {"since", "behaviour", "use"}`. Its slot points at
  `prg32_abi_retired_silent`, it has no import name, and the previous hash
  joins `compatible_hashes`, so older cartridges still load and new source
  cannot call it. A retirement changes what older cartridges get from the call
  (nothing, and no delay), so record that behaviour on every target in
  `docs/software/abi.md` and in the evidence. Buzzer calls 5, 7, and 8 were
  retired in ABI 1.18.
- Every JSON entry records the function's real return and argument types, as
  declared in the public headers, and a one-sentence `notes` description.
  `tests/test_prg32_abi_gen.py` checks the types; the generator rejects missing
  notes. Correcting recorded types changes the hash: list the previous hash in
  `compatible_hashes` when the table entries themselves are unchanged.
- Any incompatible ABI change requires increasing `PRG32_ABI_MAJOR`.
- Additive functions or optional feature bits may increase `PRG32_ABI_MINOR`.
- Portable cartridges must not link against firmware-specific symbol addresses.
- The portable contract spans five targets: ESP32-C6, ESP32-P4,
  ESP32-C3 QEMU, PRG32-QT, and PRG32-iOS
  ([unified platform rules](unified_platform.md)). An ABI change is complete
  only when the hosts can follow it from the same manifest.
- Portable cartridges are built for the common ISA
  `rv32imc_zicsr_zifencei` / `ilp32` (the SDK default). The QEMU ESP32-C3 has
  no `A` extension, so atomics stay out of portable cartridges.
- Legacy cartridges are linked to a fixed `prg32_cart_exec` address
  (0x408023a0 in the ESP32-C6 builds made with ESP-IDF v5.4; 0x40802140 in the
  `pcb1` build since the move to ESP-IDF v5.5.6, which puts 608 fewer bytes
  of its own code in IRAM before the window,
  [record](../../evidence/esp-idf-v5.5-2026-12-14/checks.txt)). Code placed in IRAM
  before the window moves it, so after changing IRAM-placement options or
  IRAM code, check `riscv32-esp-elf-nm build-esp32c6/PRG32.elf | grep
  prg32_cart_exec` and keep the address unless the change is announced.
- Legacy absolute-import cartridges may remain supported, but new examples and
  documentation should prefer portable ABI-table cartridges.
- Upload, QEMU staging, CartridgeStore downloads, and firmware setup downloads
  should reject incompatible cartridges before deployment whenever the ABI
  contract can be checked.

For cartridge/ABI work, run the relevant available checks before finishing:

```bash
python3 -m prg32 abi check
python3 -m prg32 cartridge summary build/<example>.prg32
git diff --check
```

If `pytest`, ESP-IDF, or the RISC-V toolchain is unavailable, state exactly
which checks could not be run.
