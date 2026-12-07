# Save ABI and `.prg32sav`

**Status (2026-12-06):** ABI 1.9 on ESP32-C6 and QEMU, Phase F increments 1
to 14 ([roadmap](../roadmap/README.md#phase-f-progress)): the cartridge calls,
[export and import](#export-and-import) through the device protocol, the
board's HTTP API, and the CLI, the store [on real flash](#on-real-flash)
of an ESP32-C6 `pcb1` board and the ESP32-P4 (bring-up, not supported), and
[audio during a compaction](#audio-during-a-compaction) (increments 4 to 8),
which no longer interrupts the sound on either board, with a cartridge's
music or every voice of the stress test busy, and
[every directed transfer](#every-directed-transfer) between the QEMU machines
and both boards (increment 9), and its [flash wear](#flash-wear) (increment 10;
since increment 11 a write equal to the stored save programs nothing, and
since increment 12 a cartridge changes a slot at most once a second), and
[save data helpers](#save-data-helpers) that write a save field by field
(increment 13).
This page fixes the decisions that Phase F of the
[unified platform plan](../roadmap/unified_platform_plan.md#phase-f-persistence-abi)
leaves open. The PRG32-QT and PRG32-iOS hosts are not done yet (see
[Increments](#increments)).

| Part | File |
|---|---|
| Save store | `components/prg32/prg32_save.c` |
| Application identity | `prg32_cart_app_id()` in `components/prg32/prg32_cart.c` |
| Flash region | `prg32_storage_saves_*()` in [`prg32_storage.c`](platform_port.md#storage-prg32_storage) |
| Host reader and writer | `prg32/save/prg32sav.py` |
| Save data helpers | `components/prg32/include/prg32_save_data.h` (cartridges) and `prg32/save/fields.py` (hosts) |
| Host transfers in the firmware | `prg32_save_host_*()` in `prg32_save.c`, declared in `components/prg32/prg32_save_host.h` |
| Device protocol messages | [Save messages](usb_protocol.md#save-messages) in `prg32_usb_protocol.c` and `prg32/usb_protocol.py` |
| HTTP routes | [Saves](api.md#saves) in `prg32_http_games.c` |
| Host transports | `prg32/save/transfer.py`: the same calls over the device protocol or HTTP |
| CLI | `prg32 esp32c6`, `esp32p4`, and `qemu` `save-list`, `save-export`, `save-import`, `save-delete` (`--url` for HTTP on a board), and `save-faults` on a board ([tooling](../usage/tooling.md)) |
| Example | [`examples/features/save_data`](../../examples/features/save_data/README.md) |
| Tests | [golden save, transfer, and counter traces](golden_vectors.md), `tests/test_prg32_save.py`, `tests/test_save_protocol.py`, `tests/test_save_faults.py`, `tests/test_save_wear.py`, `tests/test_save_interval.py`, `tests/test_save_data.py` |

A save is data the cartridge chooses to keep: a level reached, an inventory, a
settings byte. It is not a snapshot of the machine. Saves belong to an
application, not to a cartridge slot, so a game keeps its saves when it is
updated or moved to another slot.

## Application Identity

The firmware names the running application when it loads a cartridge:

1. the top-level `id` string of the cartridge's `META` block
   (`prg32-metadata-1.0`, [cartridge metadata](cartridges.md#optional-metadata-trailer)),
   when it is 1 to 63 bytes of printable ASCII;
2. otherwise `name:` followed by the cartridge header name, for cartridges
   without metadata (most classroom builds).

The `id` is found by a small scanner that tracks nesting, so `id` keys inside
nested objects (authors, the colophon) do not count; an `id` written with a
JSON escape is not usable and the header name is taken instead.
`application_identity()` in `prg32/save/prg32sav.py` is a statement-for-statement
port, so hosts name an application as the console does.

Both are stable across rebuilds and updates. The binary hash is never used,
so an update keeps its saves. Two cartridges with the same identity share
their saves, as two versions of one game should. A cartridge whose header name
changes and that has no metadata becomes a new application.

## Cartridge Calls

Appended to the ABI as minor 9 (indices 144 to 150), with a new feature bit
`PRG32_FEATURE_SAVES` (`1 << 9`). A cartridge that must save declares the bit
as required, so older firmware rejects it at load instead of crashing; one that
can run without saves declares it as optional and calls `prg32_save_caps()`
first.

| Call | Result |
|---|---|
| `int prg32_save_write(uint32_t slot, uint32_t schema, const void *data, uint32_t size)` | `0` once the save is committed to storage, or an error. `size` may be `0` (`data` may then be `NULL`). A save equal to the slot's stored one (schema and bytes) is already committed: `0` at once, with no flash write, and the stored save keeps its sequence ([flash wear](#flash-wear), since Phase F increment 11). A changed save less than `PRG32_SAVE_MIN_INTERVAL_MS` (1000 ms) after the slot's last write returns `PRG32_SAVE_ERR_BUSY` and writes nothing ([minimum time between writes](#minimum-time-between-writes), since increment 12). |
| `int prg32_save_read(uint32_t slot, void *buffer, uint32_t capacity)` | The number of bytes copied, or an error. If `capacity` is smaller than the save, nothing is copied and the call returns `PRG32_SAVE_ERR_TOO_SMALL`. |
| `int prg32_save_exists(uint32_t slot)` | `1` or `0`, or an error |
| `int prg32_save_size(uint32_t slot)` | The save's size in bytes, or an error (`PRG32_SAVE_ERR_NOT_FOUND`) |
| `int prg32_save_delete(uint32_t slot)` | `0`, also when the slot was empty |
| `int prg32_save_info(uint32_t slot, prg32_save_info_t *info)` | `0` and the size, schema, sequence, and timestamp of the save, or an error |
| `int prg32_save_caps(prg32_save_caps_t *caps)` | `0` and the slot count, maximum save size, the application's quota and use, and the free space, or `PRG32_SAVE_ERR_UNAVAILABLE` |

`schema` is the cartridge's own version number for the layout of its data; the
firmware stores it and returns it, and never interprets it. A cartridge that
changes its data layout increases it and converts older saves after reading
them.

Slots are `0` (autosave) to `8`. Errors are negative:

| Value | Name | Cause |
|---|---|---|
| `-1` | `PRG32_SAVE_ERR_INVALID` | slot out of range, `NULL` pointer with a non-zero size, an address range that wraps, size over the maximum |
| `-2` | `PRG32_SAVE_ERR_NOT_FOUND` | the slot holds no save |
| `-3` | `PRG32_SAVE_ERR_TOO_SMALL` | `capacity` is smaller than the save |
| `-4` | `PRG32_SAVE_ERR_QUOTA` | the write would take the application over its quota |
| `-5` | `PRG32_SAVE_ERR_FULL` | the storage has no room, even after compaction |
| `-6` | `PRG32_SAVE_ERR_IO` | the storage reported a failure; the previous save is kept |
| `-7` | `PRG32_SAVE_ERR_UNAVAILABLE` | no save storage on this target, or no cartridge loaded |
| `-8` | `PRG32_SAVE_ERR_BUSY` | a changed write less than 1000 ms after the slot's last write; the previous save is kept, retry later ([since increment 12](#minimum-time-between-writes); feature bit `PRG32_FEATURE_SAVE_MIN_INTERVAL`) |

A failed write never changes the previous save of the slot. Every call is
synchronous: it returns after the data is in flash (writes) or in the buffer
(reads).

## Limits

| Limit | Value | Why |
|---|---|---|
| Slots per application | 9 (autosave and 8 manual) | Plan proposal |
| Largest save | 16 KiB | Plan proposal; fits a stack or static buffer in 128 KiB cartridge RAM |
| Quota per application | 64 KiB, counted as the stored size of its saves (header included) | Nine full slots (144 KiB) for each of eight cartridges would not fit the 4 MB flash of the ESP32-C6 and QEMU targets |
| Saves on one console | 64, all applications together | The size of the RAM index (1.75 KiB since increment 12, which keeps each slot's last write time in it; 1.5 KiB before); about seven applications using every slot |
| Save storage on ESP32-C6 and QEMU | partition `saves`, 512 KiB at `0x330000`, two banks of 256 KiB | Free flash after `scores` is 832 KiB; one bank holds the live saves, the other receives them during compaction |

Live saves of all applications together must fit one bank (256 KiB less its
header): about three applications at their full quota, many more with small
saves.

### A Full Store

Phase F increment 15. A write that does not fit returns
`PRG32_SAVE_ERR_FULL` before any flash work (a compaction that could not
make room would erase a bank for nothing). Because the previous save is
kept until the new one is committed, a full store also refuses an overwrite,
even a smaller one: the cartridge must delete a save first.

A delete normally appends a 112-byte deletion record. Before increment 15
a store full to within 112 bytes had no room for that record even after a
compaction, which still counts the save being deleted as live, so every
delete was refused with `PRG32_SAVE_ERR_FULL`, for cartridges and hosts
alike, and the store could never be emptied short of erasing the partition.
`save-limits` found it on QEMU: 15 saves of 16 KiB and one of 14,560 bytes
filled the bank to the byte, and none of the 16 could be deleted.

Since then a delete that finds no room for its record leaves the save out
of a compaction instead: the new bank holds every other live save and
becomes active only when its header, the last operation, is written. A
power cut therefore leaves the save there or gone, never half, as for every
other compaction. The store counts these deletes in `full_deletes`
([store counters](#store-counters)). The fixed firmware also frees a store
that the old one had blocked: the QEMU store above, restored into the new
firmware's flash image, deleted all 16 saves.

The golden trace `save_full.txt` fills a store to the byte, refuses a
0-byte save and a smaller overwrite, deletes from it as a cartridge and as
a host, deletes with room as before (a record, no compaction), reboots in
between, and cuts power before each of the 1,034 flash operations of a
delete from the full store: every cut left the save, every other save
intact, and a store that deletes and writes afterwards.

`save-limits` ([tooling](../usage/tooling.md#diagnostic-tasks)) checks the
limits on a target's own store: 13 malformed imports refused with their
reasons and no flash work, the 64 KiB quota to the byte, a store filled to
the byte and deleted from twice, and the 64-save limit. It passed on QEMU
(4 runs), the ESP32-C6 `pcb1` over HTTP and the ESP32-P4 over the device
protocol (3 runs each), with every other save unchanged.
Evidence:
[`evidence/phase-f-inc15-2026-12-07/`](../../evidence/phase-f-inc15-2026-12-07/checks.txt).

## Save Data Helpers

The calls take bytes. A cartridge that passes a C struct
(`prg32_save_write(0, 1, &state, sizeof(state))`) stores the compiler's
padding and byte order, and a pointer inside it means nothing after a
restart: a save written that way may not read on another target or after a
compiler change. The plan asks for SDK serialization helpers with no raw
pointers or platform-dependent structures; since Phase F increment 13
`prg32_save_data.h` provides them, header only (C99, `static inline`, no C
library), so they compile into the cartridge and add nothing to the ABI.

A writer puts fields into the cartridge's buffer, one after the other, with
no padding; a reader gets them back in the same order:

| Field | Put | Get | Bytes |
|---|---|---|---|
| `uint8_t` | `prg32_save_put_u8` | `prg32_save_get_u8` | 1 |
| `uint16_t`, `int16_t` | `prg32_save_put_u16`, `_i16` | `prg32_save_get_u16`, `_i16` | 2, little-endian |
| `uint32_t`, `int32_t` | `prg32_save_put_u32`, `_i32` | `prg32_save_get_u32`, `_i32` | 4, little-endian |
| bytes (text, a map) | `prg32_save_put_bytes(w, bytes, count)` | `prg32_save_get_bytes(r, out, count)` | `count`, as they are |

Signed values are stored as their two's complement bits. The rules:

- `prg32_save_writer_init(&w, buffer, capacity)` starts a writer;
  `prg32_save_writer_commit(&w, slot, schema)` calls `prg32_save_write()`
  with the bytes put and returns its result unchanged (`0`,
  `PRG32_SAVE_ERR_BUSY`, ...).
- A put that does not fit the buffer marks the writer failed and writes
  nothing; later puts do nothing. A failed writer is never committed: the
  commit returns `PRG32_SAVE_ERR_TOO_SMALL` without a call, so a save is
  never cut short. One check of the result at the end is enough.
- `prg32_save_reader_load(&r, slot, buffer, capacity)` reads the slot
  (`prg32_save_info()`, then `prg32_save_read()`) and keeps its schema in
  `r.schema`; it returns `0` or the call's error, and on an error the reader
  is failed. `prg32_save_reader_init()` reads bytes already in memory.
- A get past the end of the save marks the reader failed and returns `0`;
  later gets return `0`. `prg32_save_reader_ok()` after the last get tells a
  whole save from a missing or shorter one, and
  `prg32_save_reader_left()` the bytes a newer layout appended.
- Bounds are checked without overflow, also for counts near 2^32; a `NULL`
  buffer has no room, and `NULL` bytes with a non-zero count fail.

A cartridge that changes its layout increases its schema and, reading,
chooses the gets by `r.schema`; appending fields at the end lets older code
still read the start. On a host, `prg32/save/fields.py` (`SaveWriter`,
`SaveReader`) builds and reads the same bytes, for instance from an
exported `.prg32sav` payload. Assembly cartridges can store each field with
`sb`, one byte at a time, low byte first. RV32 is little-endian, so `sh` and
`sw` give the same bytes, but only at offsets that are multiples of 2 and 4:
a misaligned access may trap.

`tests/test_save_data.py` compiles the header for the host with strict
warnings and sanitizers over a RAM fake of the save calls and checks every
field against `fields.py`. The
[`save_data`](../../examples/features/save_data/README.md) demo and the
[framework manual](framework_manual.md#saves) use the helpers; the demo
stores the same four bytes as before, and in QEMU its new build read the
counters its increment 12 build had stored (evidence:
[`evidence/phase-f-inc13-2026-12-06/`](../../evidence/phase-f-inc13-2026-12-06/checks.txt)).

## The `.prg32sav` Container

One save is one container. The same bytes are stored on flash and exported to
hosts, so import and export copy a save without changing it. All integers are
little-endian.

| Offset | Size | Field |
|---|---|---|
| 0 | 8 | magic `PRG32SAV` |
| 8 | 2 | container version, `1` |
| 10 | 2 | header size, `112` |
| 12 | 4 | payload length in bytes |
| 16 | 4 | CRC-32 (IEEE 802.3, the cartridge payload CRC) of bytes 20 to 111 and the payload |
| 20 | 4 | flags: bit 0 = deleted (on flash only; an exported file has `0`), others `0` |
| 24 | 4 | slot |
| 28 | 4 | schema |
| 32 | 4 | sequence |
| 36 | 4 | timestamp, Unix seconds, `0` when the target has no clock |
| 40 | 8 | reserved, `0` |
| 48 | 64 | application identity, NUL-padded |
| 112 | length | payload |

The CRC finds damaged bytes; it is not authentication, and an imported save is
validated like untrusted input (lengths, slot, identity, CRC) before it is
stored.

## On Flash

Each bank starts with a 32-byte header: `PSAVBANK`, a generation number, the
sequence number the bank starts from, 12 reserved bytes, and a CRC-32 of bytes
8 to 27. The active bank is the valid one with the larger generation; when
neither is valid (first use), bank 0 is erased and starts at generation 1. Saves
follow as containers, each padded to 4 bytes, in the order they were written.
The newest container of a slot (by sequence) wins; deleting writes a
container with the deleted flag. Older containers are garbage until
compaction.

**Commit.** A write programs the header with its magic still erased, then the
payload, and the magic last. A container whose magic is missing is not a save,
so a power loss during a write leaves the previous save of that slot in
force. `prg32_save_write()` returns only after the magic is written.

**Compaction.** When a write does not fit after the last container, the
firmware erases the other bank, copies the newest container of every slot
into it, and writes the bank header last. Until that header is written, the
old bank stays active; after it, the new one. A power loss at any point
therefore leaves every slot with its old or its new save. A container whose
magic is present but whose CRC fails is skipped, so its slot falls back to its
previous container. A container whose header is not well formed (a length
or slot out of range) ends the scan, because the position of the next one is
unknown; what follows it is dropped at the next compaction. A write that was
cut before its magic leaves the bank "dirty", and the next write compacts
first. A write that compaction cannot make room for is refused without
erasing anything.

The firmware keeps an index of the newest container of every save in RAM, so
calls do not rescan the bank; it is built when the first save call after boot
mounts the store, which reads the bank once and checks every CRC.

`timestamp` is always `0` on ESP32-C6 and QEMU for now: the firmware keeps no
wall-clock time.

**Costs.** Erasing a 256 KiB bank stalls code running from flash meanwhile;
[on real flash](#on-real-flash) a compaction took up to about 0.75 s on the
ESP32-C6 and 0.9 s on the ESP32-P4. Compaction is rare, but audio can
stutter during it (not measured yet). The first save call on a new board
formats bank 0, with the same erase. Each write also stalls flash for the
time of its own programming. In RAM, saves add 1,896 bytes of `.bss` to the ESP32-C6
firmware: the 1,536-byte index, a 256-byte copy buffer (cartridge memory is
copied through it, so the flash driver never touches the execution window),
the 64-byte identity, and the store's state.

## Store Counters

Since Phase F increment 3 the store counts its flash work from boot, in RAM,
for hosts: `prg32_save_host_stats()` (`prg32_save_host.h`), reported as
`store` in the device protocol's SAVE_LIST reply and in `GET /api/saves`, and
printed by `save-list`. They never change what the store does.

| Counter | Meaning |
|---|---|
| `bank`, `generation` | the active bank and its generation (+1 at every compaction) |
| `bank_size`, `bank_end` | bytes in a bank, and where the next container goes |
| `dirty` | the bank ends in a write that never committed: the next write compacts first |
| `mounts`, `mount_us`, `formats` | mounts since boot, the last one's time (header reads and the scan of every CRC), first-use formats |
| `appends`, `append_last_us`, `append_max_us` | containers committed (writes, deletes, imports) and the time to program one, magic included |
| `compactions`, `compact_last_us`, `compact_max_us`, `copied_last` | compactions finished, their time (erase, copy, bank header), the bytes the last one copied |
| `erase_last_us`, `erase_max_us` | erasing one bank, for a format or a compaction |
| `failures` | flash calls that reported an error |
| `skipped` | writes and imports equal to the stored save, taken without a flash write (since Phase F increment 11; absent before) |
| `busy` | cartridge writes refused with `PRG32_SAVE_ERR_BUSY` (since Phase F increment 12; absent before) |
| `full_deletes` | deletes from a store with no room for a deletion record, done by a compaction that leaves the save out ([a full store](#a-full-store), since Phase F increment 15; absent before) |

Times are microseconds of the platform clock, taken with the store locked
around its flash calls; they include any time other tasks ran meanwhile. A
write's time at the host also includes the transfer.

## Export and Import

A host copies saves out of a console and into one through the device
protocol's [save messages](usb_protocol.md#save-messages), whether a cartridge
runs or not; the CLI wraps them:

```bash
python3 -m prg32 qemu save-list
python3 -m prg32 qemu save-export --app name:SaveDataC --slot 1 --out coins.prg32sav
python3 -m prg32 esp32c6 save-import coins.prg32sav
```

Over the network the board's HTTP API does the same ([Saves](api.md#saves):
export and delete since Phase E increment 10, the list and import since
Phase F increment 3), and the same commands take `--url` instead of `--port`:

```bash
python3 -m prg32 esp32c6 save-import --url http://<board> coins.prg32sav
```

An HTTP import is the same call as a protocol import, with the same checks,
on one whole container.

**Export** copies the stored container unchanged: the exported file is the
bytes on flash (a live save never has the deleted flag). The host asks for the
container in pieces of 960 bytes; every piece names the save's sequence, and
a piece whose save was rewritten meanwhile is refused, so an export is never
half old and half new (the CLI then starts once more).

**Import** stores a container as the save of the application and slot it
names, replacing that slot's save. The console collects the whole container
in RAM (at most 16,496 bytes, from the heap, only during the import) and
checks it as untrusted input before writing anything: the magic, version,
header size, a length of at most 16 KiB that matches the bytes received, the
slot, flags and reserved bytes of zero, an identity of 1 to 63 printable
ASCII bytes padded with NULs, and the CRC. It then applies the same
[quota and room](#limits) as a cartridge's write and the same
[commit](#on-flash), so a power loss during an import leaves the old save.
The stored save keeps the container's application, slot, schema, timestamp,
and payload; the console gives it its own next sequence number (and the CRC
that covers it). A container whose schema, timestamp and payload equal the
stored save is taken without a flash write and keeps the stored sequence
(since Phase F increment 11). Exported again, it differs from the imported file only in
those two fields. The SDK checks a file with `prg32sav.unpack()` before
sending it.

A running cartridge whose save is replaced reads the new one on its next
call. Importing for an application that is not installed is allowed: its
saves wait for it. Identity is not authentication: anyone who can reach the
device protocol (USB, or the QEMU socket) can read and replace any
application's saves, as they can replace its cartridge.

**Tested.** The [golden save trace](golden_vectors.md) cuts power before every
flash operation of a first format, an overwrite, a delete, and an overwrite
that compacts, and checks that every save is old or new afterwards and that
the store still accepts writes. The golden transfer trace imports on a
console with no cartridge, exports in protocol-sized pieces, refuses 20
malformed containers without a flash operation, applies quota and room to
imports, copies every save to a second console, and cuts power before every
flash operation of an import. The `save_data` example was run on both QEMU
machines across a QEMU restart, and its saves were exported, deleted, and
imported there through the protocol. The counter trace checks what each kind
of flash work adds to the [store counters](#store-counters).

### Every Directed Transfer

The Phase F exit criterion asks for every directed save transfer between
targets. `save-matrix` ([tooling](../usage/tooling.md#diagnostic-tasks),
Phase F increment 9) checks it for the running targets it is given: it
makes one test save per target on the host (application
`org.prg32.savematrix`, slot = the target's number, the first 16 KiB and
the second empty), imports it on its own target, and then copies that
target's export to every other target. Every export must equal what was
imported except the sequence and the CRC, and every other application's
saves must be listed as before; the test saves are deleted at the end.

```bash
python3 -m prg32 save-matrix --target qemu-c3=socket://127.0.0.1:5555 \
    --target qemu-c6=socket://127.0.0.1:5565 --target c6=http://<board> \
    --target p4=/dev/cu.usbmodemXXXX
```

Run 2026-12-06 between the QEMU ESP32-C3 machine, the QEMU ESP32-C6 machine
(instance 1), an ESP32-C6 `pcb1` board over HTTP, and the ESP32-P4
(bring-up, not supported) over the device protocol, twice, in two target
orders: 12 of 12 directed transfers equal each time, with the 16 KiB and the
empty save starting once from QEMU and once from the boards; the P4's own
saves unchanged. Evidence:
[`evidence/phase-f-inc9-2026-12-06/`](../../evidence/phase-f-inc9-2026-12-06/checks.txt).
PRG32-Qt and PRG32-iOS are not covered yet (their repositories).

## On Real Flash

Phase F increment 3 (2026-12-06) ran the store on the flash of an ESP32-C6
`pcb1` board (over its HTTP API) and of the ESP32-P4 (bring-up, not
supported; over the device protocol), with `save-faults`
([tooling](../usage/tooling.md)): 16 KiB saves of two test applications, six
live saves (about 97 KiB) copied by each compaction. Evidence:
[`evidence/phase-f-inc3-2026-12-06/`](../../evidence/phase-f-inc3-2026-12-06/checks.txt).

| | ESP32-C6 `pcb1` | ESP32-P4 |
|---|---|---|
| Commit of a 16 KiB save (median, max) | 36 to 40 ms, 46 ms | 70 ms, 73 ms |
| Erase of a 256 KiB bank | 360 to 400 ms (18 ms when never written) | 470 to 490 ms (124 ms when never written) |
| Compaction (erase, copy of about 97 KiB, bank header) | 700 to 745 ms | 900 to 915 ms |

The erase and compaction rows are for whole-bank erases (64 KiB blocks).
Since increment 5 both boards erase one sector at a time with a pause
between sectors: a compaction takes 2.2 s on the C6 and 3.7 s on the P4
([below](#audio-during-a-compaction)).
| Mount (scan of every CRC) | 35 ms, a first-use format included | 63 ms with 130 KiB written |

**Resets.** Each run then reset the chip, through the RTS line of the
board's USB-UART bridge, at delays spread over a write that compacts, and
after each reboot read every save back: 18 resets on each board, in two
runs. Every test save read its old or its new value, never a mixture; the
P4's two `SaveDataC` saves of another application were the same bytes
afterwards; the store took the next write every time; no flash call failed.
The resets fell before the compaction finished (old save; 23 of them), after
the commit (new save; 12), and once, on the P4, between the new bank's header
and the container's magic: the board came back on the new bank with the old
save and a dirty bank, and the next write compacted first, as
[On Flash](#on-flash) describes. A reset is not a power cut: the flash chip keeps its supply and
finishes the operation it was given, so a cut in the middle of an erase or
a program is still only covered by the golden trace's half-done operations.

## Audio During a Compaction

The plan asks that saving never block the real-time audio task. While the
flash erases or programs, nothing that runs or reads from flash can run, on
either core: the audio task waits, and so does every interrupt that is not
in internal RAM. The I2S DMA keeps playing the ring of buffers already
queued; a buffer the audio task has not refilled when the DMA comes back to it
plays its old sound again, heard as a buzz.

`save-audio` ([tooling](../usage/tooling.md)) measures this: it reads the
[output gaps](audio_engine.md#output-gaps) and underruns of `/api/runtime`
around an idle window, every save commit, and the compacting writes of
16 KiB test saves, and fails when old sound played. Measured on 2026-12-06,
no cartridge loaded, the console's own audio output running:

| Firmware | Board | Compactions | Compaction | Old sound in all | Underruns counted |
|---|---|---:|---:|---:|---:|
| Increment 3: whole-bank erase (64 KiB blocks) | ESP32-C6 `pcb1` | 3 | 0.69 to 0.71 s | 779 ms (4 gaps per compaction) | 0 |
| | ESP32-P4 (bring-up) | 3 | 0.89 to 0.92 s | 1,074 ms (4 gaps per compaction) | 0 |
| 4 KiB sectors and the pause, interrupt not in IRAM | ESP32-C6 `pcb1` | 5 | 2.15 to 2.20 s | 3,149 ms (one per sector) | 0 |
| The same and a 64 ms queue | ESP32-P4 (bring-up) | 10 | 3.65 to 3.80 s | 22,097 ms (one per sector) | 0 |
| Increment 5: sectors, IRAM-safe I2S interrupt, 64 ms P4 queue (kept) | ESP32-C6 `pcb1` | 5 | 2.15 to 2.26 s | 131 ms (6 to 17 late writes per compaction) | 21 |
| | ESP32-P4 (bring-up) | 10 | 3.70 to 3.77 s | 41 ms (0 to 3 late writes per compaction) | 0 |
| Increment 6: and a 46 ms C6 queue (kept) | ESP32-C6 `pcb1` | 10 | 2.15 to 2.24 s | none | 0 |

The first two rows are the gap counter of increment 4; the others the
sound-end counter of increment 5 ([output gaps](audio_engine.md#output-gaps)). Plain commits, which program pages
only, and the idle windows never played old sound.

What each step showed:

1. **64 KiB blocks** keep the flash busy about 90 ms (C6) or 120 ms (P4)
   each, four times per compaction, longer than either queue.
2. **Sectors** (about 19 ms on the C6, 45 ms on the P4) did not help on
   their own, and a deeper P4 queue (64 ms, longer than a sector) did not
   either. The I2S interrupt is not in internal RAM by default, so it waits
   out each erase; ESP-IDF's I2S driver then hands the audio task only the
   last buffer the DMA finished (`tx_eof_desc_addr`), and the buffers played
   meanwhile are not refilled before the DMA plays them again. Increment 4
   reported the C6's sectors as clean (0.4 to 2.9 ms): its gap counter
   timed only the stall, not the buffers left behind, and missed this.
3. **`CONFIG_I2S_ISR_IRAM_SAFE` and `CONFIG_GDMA_ISR_IRAM_SAFE`** (the
   common profile) keep the interrupt running during flash operations, so
   every played buffer is handed back and refilled after the erase. The
   underrun counter now counts during erases too.
4. **A 10 ms pause after each sector** (`vTaskDelay(1)` in `erase_bank()`).
   On the C6 the audio task, at a higher priority, refills its queue as
   soon as an erase ends; on the P4 it runs on the other core, and the
   saving task would start the next erase at once. (Increment 8 replaced the
   pause with a wait for a full queue: step 8.)
5. **A 64 ms P4 queue** (`CONFIG_PRG32_AUDIO_QUEUE_MIN_MS=64`, 24 buffers at
   48 kHz; [DMA queue](audio_engine.md#output-stage)): a P4 sector erase
   (45 to 50 ms) fits in it. Every sound reaches the P4's codec up to 64 ms
   later than before (24 ms). The P4's remaining late writes, 0.2 to 4.9 ms
   and one of 27.9 ms in ten compactions, came with no underrun, which the
   interrupt now counts whenever the whole queue ran out: the sound-end
   counter is good to about a buffer (2.7 ms), and the 27.9 ms one is not
   explained.

Erasing takes longer: a compaction is now 2.2 s on the C6 (0.7 s with
blocks) and 3.7 s on the P4 (0.9 s), and the write that compacts waits for
it. The golden save vectors did not change, because the harness already
models an erase as one operation per sector and the pause as nothing.

6. **A 46 ms C6 queue** (increment 6, `CONFIG_PRG32_AUDIO_QUEUE_MIN_MS=46` in
   the C6 profile, 8 buffers; 23.2 ms before): with 23.2 ms the C6 still ran
   out during some sector erases (19 ms and the pause; 21 underruns, about
   131 ms of old sound in five compactions). With 46 ms, ten compactions had
   no late write and no underrun. Every sound reaches the C6's speaker up to
   46 ms after it is rendered. The queue also covers the 27.9 ms buffer that
   network load once caused in the [soak test](audio_engine.md#board-soak-test-results).

So, with no cartridge loaded, a compaction no longer plays old sound on
either board.

7. **Under load** (increment 7): ten compactions per board and run, with
   the [stress test](audio_engine.md#board-stress-test)'s every voice busy
   (`save-audio --stress`) or with MODDemo playing its MOD song from a
   stored slot (`save-audio --cartridge MODDemo`, which also checks that the
   cartridge stayed loaded and its song moved on):

   | Load | Board | Compaction | Late writes (old sound in all) | Underruns counted |
   |---|---|---:|---:|---:|
   | every voice busy | ESP32-C6 `pcb1` | 2.80 to 3.07 s | 15 (24.8 ms); idle window 1 (0.8 ms) | 0 |
   | | ESP32-P4 (bring-up) | 6.36 to 7.88 s | 17 (66.2 ms); idle 11 (5.0 ms); plain writes 3 (1.7 ms) | **1**, in the first compaction (58.0 ms by the sound-end counter) |
   | MODDemo | ESP32-C6 `pcb1` | 2.51 to 2.68 s | 13 (21.1 ms); idle 1 (1.4 ms) | 0 |
   | | ESP32-P4 (bring-up) | 4.29 to 4.40 s | 10 (22.4 ms) | 0 |

   Under load the sound-end counter reports small late writes (0.2 to
   about 7 ms each) in the idle windows too, where nothing touches the
   flash, and the underrun interrupt, which runs during erases since step 3,
   counts none of them: with a busy audio task a write returns later than
   the buffer it waited for, and the counter, good to about a buffer, takes
   that for a late one. The one underrun counted was on the P4 with every
   voice busy. With a real cartridge's music neither board counted an
   underrun. Load also makes a compaction slower: on the P4 up to 7.9 s with
   every voice busy. (Increment 8 found this P4 result lucky: step 8.)

8. **A wait for a full queue** (increment 8). Flashed again, the P4 with
   increment 7's firmware counted 14,250 underruns (38 s of old sound) in
   twenty compactions with every voice busy, in 3.7 to 3.8 s each: right
   after a boot the saving task ran faster than in increment 7's run
   (6.4 to 7.9 s) and left the audio task less time between erases; the
   one-tick pause is up to 10 ms and can be much less. Increment 7's
   longest buffer of 43.0 ms was an erase stalling a render, not a slow
   render. Now the store waits, after each sector it erases and after each
   4 KiB it copies, until at most one I2S DMA buffer is free, for at most
   100 ms ([`prg32_audio_wait_output_full`](audio_engine.md#waiting-for-a-full-queue)).
   Twenty compactions per board and run:

   | Firmware and load | Board | Compaction | Underruns counted | Late writes (sound-end counter) |
   |---|---|---:|---:|---:|
   | Increment 7 (one-tick pause), every voice busy | ESP32-P4 | 3.67 to 3.84 s | **14,250** | 1,851 (38,050 ms) |
   | Wait after each erase only, every voice busy | ESP32-P4 | 5.48 to 7.53 s | **820** | 365 (2,261 ms) |
   | Increment 8: wait after each erase and each 4 KiB copied, every voice busy | ESP32-C6 `pcb1` | 2.19 to 2.55 s | 0 | 6 (5.2 ms) |
   | | ESP32-P4 (two runs) | 5.94 to 7.74 s | 0, 0 | 37, 31 (66.6, 52.9 ms) |
   | Increment 8, MODDemo | ESP32-C6 `pcb1` | 2.00 to 2.10 s | 0 | 31 (32.2 ms) |
   | | ESP32-P4 | 3.75 to 3.92 s | 0 | 27 (63.7 ms) |
   | Increment 8, no cartridge | ESP32-C6 `pcb1` | 1.56 to 1.63 s | 0 | 13 (30.8 ms) |
   | | ESP32-P4 | 3.50 to 3.65 s | 0 | 21 (33.2 ms) |

   With the wait after erases only, the remaining underruns came from the
   copy: a compaction then programs about 99 KiB of live saves (390 pages)
   back to back, and each page stops the audio task too. The C6 compacts
   faster than with the pause (1.6 s against 2.2 s with no load), because
   its audio task refills before the store asks and the store no longer
   sleeps a tick. The P4's compactions under full load take as long as in
   increment 7. The idle windows and every plain commit counted no underrun.

   Since this increment `save-audio` fails on underruns, which the
   interrupt counts for every buffer played again since step 3, and reports
   the late writes of the sound-end counter as notes: in these runs it
   reported some in every run, with no underrun.

Not measured: listening, and a power cut during a compaction under load.
Evidence:
[`evidence/phase-f-inc4-2026-12-06/`](../../evidence/phase-f-inc4-2026-12-06/checks.txt),
[`evidence/phase-f-inc5-2026-12-06/`](../../evidence/phase-f-inc5-2026-12-06/checks.txt),
[`evidence/phase-f-inc6-2026-12-06/`](../../evidence/phase-f-inc6-2026-12-06/checks.txt),
[`evidence/phase-f-inc7-2026-12-06/`](../../evidence/phase-f-inc7-2026-12-06/checks.txt),
[`evidence/phase-f-inc8-2026-12-06/`](../../evidence/phase-f-inc8-2026-12-06/checks.txt).

## Flash Wear

A write only programs free bytes; flash wears where it is erased, and the
store erases only to compact: each compaction erases the 64 sectors of the
other bank once, and the two banks take turns ([on flash](#on-flash)). The
bank `generation` ([store counters](#store-counters)) is kept in the bank
header and grows by one at every compaction, so it counts them since the
store was formatted: bank 0's sectors were erased ceil(G / 2) times (the
format included) and bank 1's floor(G / 2) times. A full chip erase starts
the count again, so it is the store's own wear, a lower bound for the chip.

How often a stream of writes compacts follows from the bank: after a
compaction a bank of B bytes holds its 32-byte header and the live saves L
(the written save's own previous version included), so
k = floor((B - 32 - L) / s) writes of stored size s (112 + payload bytes,
rounded up to 4) fit before the next one, and each write costs each sector
1 / (2k) erase cycles. Since increment 11 a write that changes nothing costs
nothing, and since increment 12 a cartridge changes each slot at most once a
second (below).

`save-wear` ([tooling](../usage/tooling.md)) checks the rule on a board's
flash and projects it (Phase F increment 10, 2026-12-06, MODDemo playing on
both boards; the C6 over HTTP, the P4 over the device protocol):

| Board | Save | Writes | Compactions | Writes between compactions (rule) | Compaction |
|---|---|---:|---:|---|---|
| ESP32-C6 `pcb1` | 16 KiB | 150 | 11 | 14 (14) | 1.29-1.36 s |
| ESP32-P4 (bring-up) | 16 KiB | 150 | 11 | 14 (14) | 3.46-3.79 s |
| ESP32-C6 `pcb1` | 1 KiB | 600 | 2 | 229 (229) | 1.27-1.28 s |
| ESP32-P4 (bring-up) | 1 KiB | 600 | 2 | 229 (229) | 3.48-3.59 s |

After these runs the C6's store is at generation 195 (about 98 erases per
sector since its format) and the P4's at 251 (about 126), nearly all from
the Phase F tests.

Projected with the rule, for a sector rated for 100,000 erase cycles (the
usual SPI NOR rating, not read from these boards' flash datasheets;
`--endurance` sets another):

| Save | 60 writes per second | 1 per second | 1 per minute |
|---|---|---|---|
| 16 KiB | 13 hours, if the flash could take it | 32 days | 5.3 years |
| 1 KiB | 8.8 days | 1.5 years | 87 years |

A 16 KiB commit takes about 40 ms on the C6 and 70 ms on the P4
([on real flash](#on-real-flash)) and every fourteenth write also compacts,
so a cartridge rewriting one 16 KiB save without a pause reaches about 7
writes a second on the C6 (100,000 cycles in about 4 days) and 3 on the P4
(about 10 days), by the same rule. A cartridge saving a small state every
frame wears the save region out in days; the same save once a minute lasts
decades.

**Writes equal to the stored save** (Phase F increment 11). A cartridge that
autosaves every frame mostly writes what is already stored. Before taking a
write or an import, the store compares it with the slot's live save: the same
length, schema and (for an import) timestamp, then the payload, read back from
flash 256 bytes at a time and compared with the caller's bytes. If all are
equal it returns `0` without a flash write, counts it in `skipped`, and the
stored save keeps its sequence; a deleted slot, any difference, or a failed
read lets the write go ahead. The comparison reads at most 16 KiB of flash
and takes the store's lock as a write does, so the call stays synchronous and
its result unchanged. Only writes that change something wear the flash: the
projections above then count changed saves, not calls.

The golden trace `save_skip.txt` covers equal and different writes (a changed
byte or bit, schema, length, slot, application, timestamp), empty and 16 KiB
saves, a deleted slot, imports, a reboot, 200 equal 16 KiB writes with no
compaction, and a failing read. On the boards (firmware with this change, no
cartridge running), `save-wear --same` wrote one 16 KiB save 200 times:

| Board | Writes | Skipped | Compactions | Calls per second |
|---|---:|---:|---:|---:|
| ESP32-C6 `pcb1` (HTTP) | 200 | 199 | 0 | 9.4 |
| ESP32-P4 (bring-up, device protocol) | 200 | 199 | 0 | 0.63 |

With a new payload at every write the store still compacted every 14 writes
on both boards, as the rule gives.

### Minimum Time Between Writes

Phase F increment 12. A cartridge that writes a changed save every frame
would still wear the region out in days, so the store refuses a cartridge's
changed write of a slot less than `PRG32_SAVE_MIN_INTERVAL_MS` (1000 ms,
`prg32.h`) after that slot's last write:

- the call returns `PRG32_SAVE_ERR_BUSY` (`-8`), writes nothing, keeps the
  previous save, and counts it in `busy` ([store counters](#store-counters));
  the cartridge keeps its data and writes again later;
- a write equal to the stored save is compared first and returns `0`, so it is
  never refused;
- the time is the slot's own, per application: other slots and other
  applications are not delayed; a refused write does not restart it;
- the time is kept in the RAM index, so it survives a compaction and a
  delete (a delete is not limited) and starts again at a reboot;
- host imports and deletes ([export and import](#export-and-import)) are not
  limited and do not start the time.

It is a firmware constant, not a setting, so every target behaves the same.
The feature bit `PRG32_FEATURE_SAVE_MIN_INTERVAL` (`1 << 21`) tells a
cartridge the store has the limit; it adds no table entry, so the ABI stays at
1.16 with the same hash, as `PRG32_FEATURE_AUDIO_LONG_SAMPLES` did. A cartridge
built for older firmware sees a new negative error from a call that already
returned errors; one that ignores the result loses only that write, and its
next write a second later stores the current data. A cartridge that writes
only when its data changes has no next write once the changes stop, so it
must keep a refused write pending and try again: the
[input trace cartridge](input_trace.md#what-the-cartridge-records) counts a write as saved
only when it returns `0` (fixed after it lost its last events in PRG32-iOS's
input trace).

With the limit, the fastest wear one cartridge can cause is every slot changed
every second at its full 64 KiB quota: about 64 KiB a second, a compaction
about every 3 seconds with nothing else in the bank, and 100,000 cycles in
about a week by the rule above. One 16 KiB slot once a second takes 32 days,
a 1 KiB slot 1.5 years (the projection table). The limit bounds the rate,
not the lifetime: a cartridge should still save on an event (a level
finished, a menu closed), not on a timer.

The golden trace `save_interval.txt` covers a write refused at 16 ms and
999 ms and taken at 1000 ms, an equal write, a refused write not restarting
the time, separate slots and applications, a delete, imports, a compaction, a
reboot, and the 32-bit millisecond wrap. In QEMU, the
[`save_data`](../../examples/features/save_data/README.md) demo's coin save
(slot 1, changed with A): two presses 300 ms apart stored one coin and
counted one `busy`, and the next press 1.8 s later was stored. On both boards `save-wear` (host imports,
not limited) again found 229 writes of 1 KiB between compactions, as the rule
gives.

Evidence:
[`evidence/phase-f-inc10-2026-12-06/`](../../evidence/phase-f-inc10-2026-12-06/checks.txt),
[`evidence/phase-f-inc11-2026-12-06/`](../../evidence/phase-f-inc11-2026-12-06/checks.txt),
[`evidence/phase-f-inc12-2026-12-06/`](../../evidence/phase-f-inc12-2026-12-06/checks.txt).

## Increments

1. Done 2026-12-03: this design, the firmware store over the
   [storage primitives](platform_port.md#storage-prg32_storage), the ABI
   entries, a golden trace with power loss injected before every flash
   operation, and a Python reader and writer for `.prg32sav`.
2. Done 2026-12-03: [export and import](#export-and-import) through the
   device protocol and the CLI
   ([device protocol rules](../agents/device_protocol_consistency.md)), old
   clients unaffected: the messages are new and announced by the HELLO
   capability `saves`.
3. Done 2026-12-06: the [store counters](#store-counters), the list and
   import over the board's HTTP API, `--url` for the save commands, and the
   store [on real flash](#on-real-flash) of an ESP32-C6 `pcb1` board and the
   ESP32-P4 with `save-faults`; a save moved from the P4 to the C6 and from
   the C6 to the P4.
4. Done 2026-12-06: [audio during a compaction](#audio-during-a-compaction):
   output gap counters, `save-audio`, and sector-by-sector erasing.
5. Done 2026-12-06: the I2S interrupt kept running during flash operations,
   a sound-end counter, a pause between sectors, and a 64 ms P4 audio queue:
   the P4 plays no old sound by its underrun counter; the C6 still about
   26 ms per compaction.
6. Done 2026-12-06: a 46 ms C6 audio queue: no late write and no underrun
   in ten C6 compactions.
7. Done 2026-12-06: compactions [under load](#audio-during-a-compaction)
   (every voice busy, and MODDemo from a stored slot, `save-audio
   --cartridge`) and the 30-minute soak again with the deeper queues.
8. Done 2026-12-06: the store waits for a full audio queue after each
   sector erased and each 4 KiB copied: no underrun in twenty compactions
   per board, with no load, MODDemo, or every voice busy; `save-audio`
   fails on underruns.
9. Done 2026-12-06: [every directed transfer](#every-directed-transfer)
   between the two QEMU machines and the two boards, 12 of 12 equal, with
   `save-matrix`. A real power cut during a compaction is BLOCKED: no
   supply the host can switch off is at hand (a reset keeps the flash
   powered, so the golden trace stays the only power-cut check).
10. Done 2026-12-06: [flash wear](#flash-wear) measured with `save-wear`:
    the compaction rule held on both boards for 16 KiB and 1 KiB saves;
    the store's lifetime erase count from the bank generation, and the
    projection that a save every frame wears the region out in days. No
    limit chosen yet.
11. Done 2026-12-06: [writes equal to the stored save](#flash-wear) take no
    flash write and are counted in `skipped`; `save-wear --same`: 199 of 200
    equal 16 KiB writes skipped and no compaction on both boards.
12. Done 2026-12-06: a [minimum time between writes](#minimum-time-between-writes)
    of a slot: a cartridge's changed write within 1000 ms of the slot's last
    one returns `PRG32_SAVE_ERR_BUSY` and is counted in `busy`; feature bit
    `PRG32_FEATURE_SAVE_MIN_INTERVAL`, ABI 1.16 kept.
13. Done 2026-12-06: [save data helpers](#save-data-helpers) for
    cartridges (`prg32_save_data.h`) and hosts (`prg32/save/fields.py`);
    the save demo and the manual use them. No ABI or firmware change.
14. Done 2026-12-07: the boards report why they last restarted
    (`reset_reason` in `GET /api/runtime` and HELLO), and `save-wear` names
    it when a board restarted during a run; the ESP32-C6 restarts seen in
    increment 12 did not come back
    ([roadmap](../roadmap/README.md#phase-f-progress)).
15. Done 2026-12-07: [a full store](#a-full-store) can always delete: a
    delete with no room for its record leaves the save out of a compaction
    (`full_deletes`); `save-limits` checks malformed imports, the quota, a
    full store and the 64-save limit on QEMU and both boards.
16. PRG32-QT and PRG32-iOS: a sandbox directory behind the same calls; the
   Construction Kit (Phase G). These repositories are changed in their own
   projects.
