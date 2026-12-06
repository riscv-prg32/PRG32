# Save Data Demo

The C demo keeps two saves (ABI 1.9, [Save ABI](../../../docs/software/save_abi.md)):
slot 0 counts how many times the cartridge has started, slot 1 holds a coin
counter. Press A to add a coin and save it; press B to delete the coin save.
The screen shows the result code of the last call (`0`, or a negative
`PRG32_SAVE_ERR_*` value) and the free save space.

Each save is one `uint32_t` written with the
[save data helpers](../../../docs/software/save_abi.md#save-data-helpers)
(`prg32_save_data.h`): four little-endian bytes on every target, the same
bytes the demo stored before it used them (Phase F increment 13), so older
saves still read.

Build it as a portable cartridge after sourcing ESP-IDF. It needs the `saves`
feature, so firmware older than ABI 1.9 refuses it instead of crashing:

```bash
python3 -m prg32 cartridge build examples/features/save_data/c/demo.c \
  --out build/save_data_c.prg32 --name SaveDataC \
  --entry-prefix save_data_c --portable --required-feature saves
```

The store takes a changed save of a slot at most once a second (Phase F
increment 12, [minimum time between writes](../../../docs/software/save_abi.md#minimum-time-between-writes)):
press A twice quickly and the second press shows `LAST RESULT -8`
(`PRG32_SAVE_ERR_BUSY`), and `COINS` reads the stored count again, one coin
more, not two.

Checkpoint: start the cartridge, press A twice, a second or more apart, then power the console off
and on (on QEMU, quit and start it again) and run the cartridge again:
`STARTS` has gone up by one and `COINS` still reads 2. The saves belong to the
application `name:SaveDataC`, so rebuilding the cartridge or storing it in
another slot keeps them; renaming it with `--name` does not. Why does the demo
read the save before writing it, instead of keeping the counter only in RAM?
