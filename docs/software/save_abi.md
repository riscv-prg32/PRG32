# Save ABI and `.prg32sav`

**Status (2026-12-03):** ABI 1.9 on ESP32-C6 and QEMU, Phase F increment 1
([roadmap](../roadmap/README.md#phase-f-progress)). This page fixes the
decisions that Phase F of the
[unified platform plan](../roadmap/unified_platform_plan.md#phase-f-persistence-abi)
leaves open. Export and import, and the PRG32-QT and PRG32-iOS hosts, are not
done yet (see [Increments](#increments)).

| Part | File |
|---|---|
| Save store | `components/prg32/prg32_save.c` |
| Application identity | `prg32_cart_app_id()` in `components/prg32/prg32_cart.c` |
| Flash region | `prg32_storage_saves_*()` in [`prg32_storage.c`](platform_port.md#storage-prg32_storage) |
| Host reader and writer | `prg32/save/prg32sav.py` |
| Example | [`examples/features/save_data`](../../examples/features/save_data/README.md) |
| Tests | [golden save trace](golden_vectors.md), `tests/test_prg32_save.py` |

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
| `int prg32_save_write(uint32_t slot, uint32_t schema, const void *data, uint32_t size)` | `0` once the save is committed to storage, or an error. `size` may be `0` (`data` may then be `NULL`). |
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

A failed write never changes the previous save of the slot. Every call is
synchronous: it returns after the data is in flash (writes) or in the buffer
(reads).

## Limits

| Limit | Value | Why |
|---|---|---|
| Slots per application | 9 (autosave and 8 manual) | Plan proposal |
| Largest save | 16 KiB | Plan proposal; fits a stack or static buffer in 128 KiB cartridge RAM |
| Quota per application | 64 KiB, counted as the stored size of its saves (header included) | Nine full slots (144 KiB) for each of eight cartridges would not fit the 4 MB flash of the ESP32-C6 and QEMU targets |
| Saves on one console | 64, all applications together | The size of the RAM index (1.5 KiB); about seven applications using every slot |
| Save storage on ESP32-C6 and QEMU | partition `saves`, 512 KiB at `0x330000`, two banks of 256 KiB | Free flash after `scores` is 832 KiB; one bank holds the live saves, the other receives them during compaction |

Live saves of all applications together must fit one bank (256 KiB less its
header): about three applications at their full quota, many more with small
saves.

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

**Costs.** Erasing a 256 KiB bank takes seconds on the ESP32-C6 and stalls
code running from flash meanwhile; compaction is rare, but audio can stutter
during it (not measured yet). The first save call on a new board formats bank
0, with the same cost. Each write also stalls flash for the time of its own
programming. In RAM, saves add 1,896 bytes of `.bss` to the ESP32-C6
firmware: the 1,536-byte index, a 256-byte copy buffer (cartridge memory is
copied through it, so the flash driver never touches the execution window),
the 64-byte identity, and the store's state.

**Tested.** The [golden save trace](golden_vectors.md) cuts power before every
flash operation of a first format, an overwrite, a delete, and an overwrite
that compacts, and checks that every save is old or new afterwards and that
the store still accepts writes. The `save_data` example was run on both QEMU
machines across a QEMU restart. Real ESP32-C6 flash has not been tested yet.

## Increments

1. Done 2026-12-03: this design, the firmware store over the
   [storage primitives](platform_port.md#storage-prg32_storage), the ABI
   entries, a golden trace with power loss injected before every flash
   operation, and a Python reader and writer for `.prg32sav`.
2. Export and import through the device protocol and the CLI
   ([device protocol rules](../agents/device_protocol_consistency.md)), old
   clients unaffected.
3. PRG32-QT and PRG32-iOS: a sandbox directory behind the same calls; the
   Construction Kit and the SDK helpers (Phase G). These repositories are
   changed in their own projects.
