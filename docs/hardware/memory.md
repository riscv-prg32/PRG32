# PRG32 Memory Architecture & Analysis

The ESP32-C6 is a highly capable SoC, but memory management is critical for performance and stability, especially in gaming environments like PRG32. This document explains the hardware memory layout and the tools available to analyze it.

The ILI9341 backend reserves 64,000 bytes for the 320x200 indexed game
framebuffer, 512 bytes for its 256-entry RGB565 palette, and 3,840 bytes for
two 3-row RGB565 SPI strips (5,120 bytes for one 8-row strip before
2026-12-07; see [asynchronous flush](../software/display_presentation.md#asynchronous-flush)).
Indexed pixels saved 64,000 bytes against the former 128,000-byte RGB565 game
framebuffer. Boot logs
record free heap, largest free block, and minimum-ever free heap after display
initialization, before cartridge loading, and immediately before cartridge
initialization.

The Store browser uses an 8,192-byte sliding JSON input window instead of
retaining a complete catalog body. Its result entries and HTTP client still
consume heap; use the boot and runtime checkpoints below to measure their
actual impact on a board. The default audio configuration has eight voices at
22,050 Hz; the ESP32-P4 build has 32
([voices and reserves](../software/audio_engine.md#voices-and-reserves)).
The [MOD player](../software/audio_engine.md#mod-playback)'s state is part of
the engine's static state, not the heap: `g_prg32_audio` is 5,736 bytes on the
ESP32-C6 and 7,920 on the ESP32-P4 (about 1.1 KB of it the player's), and a
module stays in the cartridge's own memory. Since increment 10 each voice
keeps a 64-bit position ([long samples](../software/audio_engine.md#long-samples)):
8 bytes more a voice, 72 bytes on the C6 and 264 on the P4 with alignment.

## Maximizing Free Heap

The resident runtime keeps as much internal SRAM free for the heap as it can
next to the static 128 KiB cartridge window, `prg32_cart_exec`
([profiles](../usage/profiles.md)). Each measure below was checked on the
ESP32-C6 prototype and in QEMU.

1. **No heap copy when a cartridge starts.** `prg32_cart_load_stored()` maps
   the stored image (`prg32_storage_slot_map()`, which is `esp_partition_mmap()`
   on ESP32-C6 and QEMU; see [storage](../software/platform_port.md#storage-prg32_storage)),
   validates it in place, and
   copies the code/data payload once, from flash into `prg32_cart_exec`.
   Store artwork and metadata stay in flash and are never mapped. The mapping
   stays open while the cartridge is loaded because its AUDIO samples and
   tracker events play directly from flash; it is released when another slot
   loads or when that slot is erased or rewritten.
2. **Streamed uploads.** USB uploads, Store downloads, and `POST /api/games`
   write the image to flash in chunks of at most 4,096 bytes instead of
   buffering the whole package. The first four bytes of the image (the `PRG2`
   magic) stay in RAM until `prg32_cart_stream_end()` has checked the header,
   sizes, and payload CRC on the flash mapping; only then are they written. An
   upload that stops halfway or fails the check therefore leaves an empty slot
   (a failed check also erases the header sector), whichever path sent it.
3. **Less code in IRAM (ESP32-C6).** Code placed in IRAM uses the same SRAM
   as the heap. `profiles/sdkconfig.defaults.esp32c6` runs these from flash:
   the Wi-Fi driver's throughput paths (`ESP_WIFI_IRAM_OPT`,
   `ESP_WIFI_EXTRA_IRAM_OPT`, `ESP_WIFI_RX_IRAM_OPT`, `ESP_WIFI_SLP_IRAM_OPT`),
   task-context ring-buffer functions, and the SPI master interrupt handler and
   HAL (the ILI9341 driver's queued strips only complete a little later while
   flash is written). Since 2026-12-25 the ISR ring-buffer functions and the
   RMT driver do too: the USB Serial/JTAG, UART and RMT interrupts wait while
   flash is written. The flash driver stays in IRAM. Classroom uploads and score traffic do not need peak Wi-Fi
   throughput. FreeRTOS stays in IRAM on purpose:
   `FREERTOS_PLACE_FUNCTIONS_INTO_FLASH` would free about 10 KiB but enlarges
   the newlib lock code placed before `prg32_cart_exec` and moves the window,
   the address legacy cartridges are linked against (see
   [cartridge ABI compatibility](../agents/cartridge_abi_compatibility.md)).
4. **Fewer Wi-Fi receive buffers.** `ESP_WIFI_STATIC_RX_BUFFER_NUM` is 4
   instead of 10 (6 until 2026-12-07), and `ESP_WIFI_RX_MGMT_BUF_NUM_DEF` 3
   instead of 5.
5. **Smaller device-protocol task.** The USB protocol task stack is 4,096
   bytes instead of 8,192 (4,608 until 2026-12-07); its measured worst case,
   including streaming a 5 KB performance result, is 2,712 bytes (the audio
   self-test 2,392). Its transmit ring is 1,024 bytes
   instead of 4,096 and replies are written in pieces. The receive ring stays
   at 4,096 bytes because the USB Serial/JTAG driver drops bytes that do not
   fit while a 4,124-byte upload frame arrives.
6. **One indexed framebuffer on QEMU too.** Since 2026-12-03 QEMU uses the
   same 64,000-byte indexed framebuffer as the boards
   ([one framebuffer](../software/platform_port.md#one-framebuffer)). It lives in
   `.bss`; the dirty rows are expanded into the virtual panel's own memory,
   outside the emulated SRAM, only when `prg32_gfx_present()` runs. On the
   ESP32-C3 machine this left 74,364 bytes of heap free at boot (largest block
   55,296), on the ESP32-C6 machine 216,416.

Since 2026-12-07 the `httpd`, mDNS, lwIP, esp_timer and audio stacks are
smaller too, sized from measurements under load
([free heap while playing](#free-heap-while-playing)).

### Measured Effect

Free heap is reported by the device-protocol HELLO reply
([`runtime.heap_free`](../software/usb_protocol.md#hello-response)). The
"before" and "after" rows were taken on 2026-10-29 with a 64 KiB window, the
setup menu open, and the same Wi-Fi state; static sizes are from `idf.py size`.
The last rows show the cost of the 128 KiB default.

| Build | Static D/IRAM | Free heap | Largest free block |
|---|---:|---:|---:|
| ESP32-C6 `breadboard1`, before | 307,385 B | 133,040 B | 106,496 B |
| ESP32-C6 `breadboard1`, after | 252,926 B | 187,904 B | 159,744 B |
| ESP32-C6 `breadboard1`, with stored Wi-Fi networks (2026-10-30) | - | 185,832 B | 159,744 B |
| QEMU (ESP32-C3), before | 296,744 B | not reported | not reported |
| QEMU (ESP32-C3), after | 143,152 B | 213,648 B | 114,688 B |
| ESP32-C6 `prototype1`, 64 KiB window (2026-10-30) | 253,359 B | 185,856 B | 159,744 B |
| ESP32-C6 `prototype1`, 128 KiB default (2026-10-30) | 318,895 B | 120,220 B | 94,208 B |
| QEMU (ESP32-C3), 64 KiB window (2026-10-30) | - | 213,528 B | 114,688 B |
| QEMU (ESP32-C3), 128 KiB default (2026-10-30) | - | 148,060 B | 114,688 B |

The 128 KiB default costs 65,636 B of free heap on the board and 65,468 B in
QEMU. Plan new cartridge services around the board's 94,208-byte largest block.

On the board, loading the same cartridges again and again left free heap
unchanged (within 0.2 KiB). Some cartridges start firmware services on first
use, which lowers free heap once; running all 32 Store cartridges in a row
lowered it by about 22 KiB in total
([Store compatibility check](../cartridge_store/cartridge_store.md#store-compatibility-check-2026-10-29)).

To repeat the per-task analysis, build with `CONFIG_HEAP_TASK_TRACKING=y` and
`CONFIG_FREERTOS_USE_TRACE_FACILITY=y`, then read the boot checkpoints,
per-task heap totals (`heap_caps_get_per_task_info()`), and stack high-water
marks (`uxTaskGetSystemState()`) after exercising uploads, audio, and
performance retrieval.

### 128 KiB Default Validation (2026-10-30)

The 64 KiB and 128 KiB firmware were built from the same source and compared on
the `prototype1` board. `prg32_cart_exec` stayed at 0x408023a0 (ESP32-C6) and
0x40381910 (QEMU). No cartridge was rebuilt for the 128 KiB firmware.

| Check | Result on 128 KiB firmware |
|---|---|
| Stored portable cartridges in slots 0-3 and 5-7, `mem_size` up to 63,596 bytes (slot 4 held the same image as slots 0-3) | All ran with no panic. Free heap 120,048 B, or 111,256 B once firmware services started (177 KB on 64 KiB firmware) |
| Prebuilt `dist/` cartridges and cartridges built earlier with the 32 KiB and 64 KiB limits | All ran on both targets; `blackjack` and the first frames of `cockroaches` were pixel-identical to the 64 KiB firmware |
| Scratch cartridge, `mem_size` 130,072 bytes: 100,000-byte table, 27,000-byte `.bss`, code in `.data` about 100 KB into the window | Table checksum, `.bss`, and high code all passed on the board; ran on both targets |
| `performancetest` | 600 frames, mean frame time 81,933 microseconds (81,954 on 64 KiB firmware), minimum free heap 117,952 B |
| HTTPS Store catalog and one download on the board | Worked; lowest free heap 99,500 B, largest block 65,536 B |
| USB and HTTP uploads of the 103,168-byte package | Worked (USB on both targets; HTTP on the board) |

A metadata-bearing package of exactly 131,072 bytes was not exercised.

### Multiplayer Check (2026-10-30)

Galleria2007, unchanged, ran on the board for five minutes with three simulated
players, a screenshot request every 10 seconds, then a relay outage. The firmware
differed only in its window and in `PRG32_MULTIPLAYER_SERVER_URL`. The relay was
the `CartridgeStore` multiplayer module.

| Measure | 64 KiB window | 128 KiB window |
|---|---:|---:|
| Free heap at the setup menu | 185,960 B | 120,356 B |
| Free heap while playing | 175,996 B | 110,392 B |
| Lowest free heap | 164,884 B | 100,564 B |
| Smallest largest block | 126,976 B | 60,416 B |
| Screenshots served | 28 of 28 | 28 of 28 |
| Game frame sent at the end of the soak | 9,330 | 9,328 |

On both windows free heap returned to its starting value after each dip and the
board rejoined its room by itself after the relay came back. A separate test
cartridge also reached the room limit on 128 KiB: the board saw seven peers, they
received its state, and free heap stayed above 106,864 B.

One board and simulated peers were used, not several boards. An HTTPS Store
session with a multiplayer connection open was not exercised.

## Free Heap While Playing

Since 2026-12-07 the firmware keeps at least **110 KiB (112,640 bytes) of
heap free on the ESP32-C6** and **140 KiB (143,360 bytes) on the ESP32-P4**
while a cartridge runs, next to the unchanged 128 KiB cartridge window. Free
heap is `heap_free` of `GET /api/runtime` or of the device-protocol HELLO
reply, read with Pompeii 2.2.0 (the largest Store cartridge in memory,
`mem_size` 127,840 bytes) playing.

| Board | Before | After, setup menu | After, Pompeii playing |
|---|---:|---:|---:|
| ESP32-C6 `pcb1` | 100,356 B | 113,852 B | 113,788 to 113,912 B (lowest ever 106,232 B) |
| ESP32-P4 `p4devkit1_ili9341` | 132,864 B | 153,668 B | 152,432 B |

The P4 "before" is the same tree with Bluetooth already removed (83,804 B
with the Bluetooth LE host of commit `6d75ac4`, see the
[roadmap](../roadmap/README.md#bluetooth-removed)).

**Lost and won back on 2026-12-25.** Commit `2379bd0` had only 105,852 bytes
free on a `pcb1` board while MODDemo played. Four builds measured at the same
moment after boot show where the memory went
([record](../../evidence/c6-pcb1-development-2026-12-25/round3.txt)):

| Build | MODDemo playing |
|---|---:|
| `181e1fe`, the last with ESP-IDF v5.4 | 113,396 B |
| `461f802`, ESP-IDF v5.5.6: more driver code in IRAM | 106,944 B |
| `dcd21ab`, ILI9341 row signatures (960 B, wanted) | 106,000 B |
| `2379bd0` | 105,852 B |
| with the three changes below | 113,464 B (Pompeii 2.2.1: 113,468 B) |

- The ring buffer's ISR functions run from flash too
  (`RINGBUF_PLACE_ISR_FUNCTIONS_INTO_FLASH`).
- The RMT driver, which only drives the RGB LED, runs from flash
  (`RMT_ENCODER_FUNC_IN_IRAM`, `RMT_TX_ISR_HANDLER_IN_IRAM` and
  `RMT_RX_ISR_HANDLER_IN_IRAM` off).
- `/api/screenshot.bmp` takes its two row buffers (1,600 bytes) from the heap
  while it sends a picture; they were static.

`heap_free` is lower for known reasons, none of which grows: by about 3.8 KB
for some 20 s after Wi-Fi connects, while the firmware looks for a multiplayer
server on the local network, and by 4.8 KB after an audio self-test, whose
result stays in memory for the client to read. The first save test after a
boot also takes about 3 KB once; what holds it was not looked for. Compare
builds at the same moment after a boot.

**ESP32-C6** (`profiles/sdkconfig.defaults.esp32c6` and the sources):

| Item | Before | After | Measured use |
|---|---:|---:|---|
| Wi-Fi static receive buffers | 6 | 4 | uploads, Store and scores still work |
| Wi-Fi management receive buffers | 5 | 3 | - |
| HTTP server stack (`prg32_http_games.c`) | 8,192 B | 6,144 B | 3,744 B, deepest handler under uploads |
| mDNS task stack | 4,096 B | 2,560 B | 1,240 B |
| lwIP task stack | 3,072 B | 2,560 B | 544 B |
| esp_timer task stack | 3,584 B | 2,048 B | almost none |
| Audio task stack (`audio.c`, boards only) | 4,096 B | 3,072 B | 1,096 B in the stress test; QEMU keeps 4,096 B for its larger mix buffer |
| Device-protocol task stack (`prg32_usb_protocol.c`) | 4,608 B | 4,096 B | 2,712 B, streaming a performance result |
| ILI9341 strip buffer | 5,120 B | 3,840 B | two 3-row strips ([asynchronous flush](../software/display_presentation.md#asynchronous-flush), which adds a 2,560-byte flush task) |
| ILI9341 row signatures (2026-12-25) | 0 B | 960 B | static, one 32-bit word per panel row ([sending only changed rows](../software/display_presentation.md#sending-only-changed-rows)) |

The stack uses were read with `uxTaskGetStackHighWaterMark()` on a `pcb1`
board while Pompeii played and the HTTP API took uploads, screenshots, and
key presses. FreeRTOS stays in IRAM on the C6 (see item 3 above).

**ESP32-P4** (`profiles/sdkconfig.defaults.esp32p4`): code in IRAM and the
heap share the same internal SRAM, and no legacy cartridge fixes the window
address on the P4, so `FREERTOS_PLACE_FUNCTIONS_INTO_FLASH`,
`RINGBUF_PLACE_FUNCTIONS_INTO_FLASH` and the SPI master driver out of IRAM
move 20,594 bytes of code to flash (IRAM `.text` 88,276 to 67,682 bytes).
ISR-safe functions stay in IRAM. Removing the Bluetooth LE host freed the
rest.

### Heap a Game Leaves Behind

The [whole-Store check of 2026-12-07](../cartridge_store/cartridge_store.md#whole-store-check-2026-12-07)
ran every Store cartridge one after the other and found three things that a
game allocated and never gave back, so every later game had less heap:

| Left behind | Size | First game that left it | Now |
|---|---:|---|---|
| Metrics upload task (`prg32_metrics.c`) | about 9 KB (8 KiB stack) | Performance Test | the task ends when its run is uploaded ([metrics API](../measurement/metrics_api.md#firmware-api)) |
| Tile grid, playfield and platform tile flags (`prg32_tile.c`, `prg32_platform.c`) | about 9.5 KB | the first game with tiles | freed between cartridges (`prg32_tile_release()`, `prg32_platform_release()` in `main/main.c`) |
| NVS page table of the 128 KiB `scores` partition (`prg32_http_scores.c`) | about 2.8 KB | the first game that read or wrote a score | the partition is open only while the scores are read or written (`prg32_settings_close_store()`) |

On a `pcb1` C6, a sequence of asteroids, debris, asteroids, Performance Test,
asteroids, Galleria, Pompeii and asteroids left 113,452 to 113,680 bytes free
in every game without tiles (113,840 at boot), where before it fell to
101,328 after the Performance Test. A game that uses tiles, such as
Galleria, has about 12 KB less while it plays and gets it back when it ends.
A score written before a reset reads back after it.

## PSRAM on the ESP32-P4

The ESP32-P4 module of the DEV-KIT has 32 MB of PSRAM in its package (AP
Memory, generation 4, 16-bit "hex" interface). Since 2026-12-13 the ESP32-P4
profile (`profiles/sdkconfig.defaults.esp32p4`) turns it on. The ESP32-C6
has no PSRAM, and the C6 and QEMU builds do not change.

| Setting | Value | Why |
|---|---|---|
| `CONFIG_SPIRAM`, `CONFIG_SPIRAM_MODE_HEX` | on | The module's PSRAM |
| `CONFIG_SPIRAM_SPEED_200M` | 200 MHz | Since 2026-12-14 (pull request 64, which reports that the [HDMI frame buffer](lt8912b_hdmi.md) did not display properly at 20 MHz). Not yet run on the board ([record](../../evidence/pr64-psram-200m-2026-12-14/checks.txt)). ESP-IDF v5.4 offered 200 MHz only with `CONFIG_IDF_EXPERIMENTAL_FEATURES`, which the profile set until the move to ESP-IDF v5.5, where 200 MHz is a plain choice ([record](../../evidence/esp-idf-v5.5-2026-12-14/checks.txt)) |
| `CONFIG_SPIRAM_USE_CAPS_ALLOC` | on | A heap of its own: only requests that ask for `MALLOC_CAP_SPIRAM` get PSRAM. Plain `malloc()`, task stacks, DMA buffers and the cartridge window stay in internal SRAM, which is faster and which interrupts and the flash driver can always reach |
| `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP` | on | ESP-Hosted's Wi-Fi and lwIP buffers try PSRAM first |
| `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC` | on | HTTPS connections allocate in PSRAM ([Store connections](#store-connections)). Without PSRAM, HTTPS does not work |
| `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM` | on | ESP-Hosted's SDIO transport buffers go to PSRAM, which the P4's DMA can reach, and fall back to internal SRAM ([Store connections](#store-connections)) |
| `CONFIG_SPIRAM_IGNORE_NOTFOUND` | on | A module without PSRAM still boots, with the same heap as before |
| `CONFIG_SPIRAM_MEMTEST` | off | The boot memory test takes 3.8 s at 20 MHz; the PSRAM passed it at 20 MHz in a probe on 2026-12-03 |

What goes into PSRAM, through `prg32_port_malloc_large()`
([external RAM](../software/platform_port.md#external-ram-psram)): the save
containers and frame payloads of the device protocol and the HTTP API, the
Store catalog window, and the [microSD card](sd_card.md)'s cartridge images
and lists. The FAT driver's buffers go there too.

Every free-heap figure PRG32 reports (HELLO, `GET /api/runtime`, the test
commands) counts internal SRAM only, so it stays comparable with the C6 and
with earlier P4 builds. HELLO and `/api/runtime` report the PSRAM apart, as
`psram_size` and `psram_free` (0 on the C6 and QEMU).

Measured on a `p4devkit1_ili9341` board on 2026-12-13, the same source with and
without PSRAM, HELLO about 20 s and 50 s after a reset
([evidence](../../evidence/psram-c6-p4-test-2026-12-13/checks.txt)):

| Build | Internal heap free (20 s) | Internal heap free (50 s) | Largest free block | PSRAM free |
|---|---:|---:|---:|---:|
| Without PSRAM | 160,768 | 160,776 | 114,688 | — |
| With PSRAM | 167,844 | 169,984 | 118,784 | 33,539,712 of 33,554,432 |

The PSRAM driver adds 4,786 bytes of static internal RAM; net of that, the
internal heap is 7 to 9 KB larger, most likely because the Wi-Fi and lwIP
buffers moved to PSRAM (the parts were not measured one by one). The PSRAM
build measured here also holds the microSD code. With
MODDemo playing and screenshot load, the 10-minute soak kept 163.5 KB of
internal heap free (lowest 142,352) at 21.8 frames/s with no underrun.

### Store Connections

Found on 2026-12-25 on an ESP32-P4 DEV-KIT with the LT8912B HDMI profile:
BROWSE STORE failed on every try, and some tries crashed the board
([record](../../evidence/store-https-2026-12-25/checks.txt)). There were two
causes:

- **Not enough DMA memory.** `heap_free` counts all internal memory, but about
  39 KB of it (the RTC and SPM regions of the boot log) cannot be used for DMA.
  The TLS connection (about 40 KB) and ESP-Hosted's receive buffers, which grow
  with traffic, left the hardware AES driver nothing: `esp-aes: Failed to
  allocate memory`. Both now go to PSRAM.
- **Not enough stack.** The setup menu runs on the main task, whose stack is
  3,584 bytes; a TLS handshake overflowed it. `prg32_setup_store.c` now loads
  the catalog and downloads games on a task of its own, `prg32_store`, with a
  6,144-byte stack. It exists only during a request, while the main task waits,
  and logs how much of its stack was never used. This applies to every target.

Measured in the setup menu, loading the catalog (39 games) again and again:

| Firmware | Loaded | Free internal heap in setup | Lowest free DMA memory |
|---|---:|---:|---:|
| Before (two versions) | 0 of 5, two crashes | 93,212 B and 71,320 B | - |
| The Store task only | 0 of 6, no crash | 71,196 B | - |
| and mbedTLS in PSRAM | 16 of 20 | 71,196 B | 28 B |
| and ESP-Hosted buffers in PSRAM | 10 of 10 | 172,736 B | 99,356 B |

At least 2,636 of the 6,144 bytes of stack stayed unused. Software AES
(`CONFIG_MBEDTLS_HARDWARE_AES=n`) also loaded 10 of 10, but left only 12 bytes
of DMA memory, so it hid the shortage instead of ending it.

The ESP32-C6 has no PSRAM, so its TLS connection stays in internal memory. On
a `pcb1` board the same firmware (`2379bd0`) loaded the catalog 5 times out of
5; the lowest free heap was 29,904 bytes, and 2,868 bytes of the Store task's
stack stayed unused
([record](../../evidence/c6-pcb1-development-2026-12-25/checks.txt)).

Release `v1.9.4` loaded the catalog (40 games) 10 times out of 10 on a `pcb1`
board and on the DEV-KIT with HDMI, and installed a 127,899-byte game on each.
The lowest free heap was 37,832 bytes on the C6 and 138,756 on the P4, and at
least 2,860 bytes of the Store task's stack stayed unused
([record](../../evidence/store-v1.9.4-2026-12-26/checks.txt)).

### Cartridge Web Requests

`prg32_web_get()` ([web requests](../software/abi.md#web-requests)) keeps a
whole body in memory. When the server sends a `Content-Length` the buffer has
that size from the start; otherwise it starts at 8 KB and doubles, and the old
and the new buffer exist together for a moment. Without PSRAM the largest body
is 48 KB, and a buffer that would leave less than 12 KB of heap free ends the
request with `PRG32_WEB_ERR_MEMORY`. On a `pcb1` board a 49,152-byte body over
HTTP and a 36,489-byte page of the Store's catalog over HTTPS both loaded; the
lowest free heap was 26,504 bytes, with a small cartridge running
([record](../../evidence/c6-pcb1-development-2026-12-25/round3.txt)).

## ESP32-C6 Memory Layout

The memory of the ESP32-C6 can be broadly divided into three main components: **Flash**, **ROM**, and **RAM**.

### 1. Flash (External Memory)
The ESP32-C6 module relies on an external SPI Flash chip to store your compiled firmware, assets, and the partition table. 
- **Mapping:** The hardware Memory Management Unit (MMU) maps this external flash directly into the CPU's address space via the Cache. 
- **Address Range:** `0x4200_0000` to `0x43FF_FFFF`.
- **Usage:** Typically holds `.text` (executable code that is executed directly from flash, sometimes referred to as IROM) and `.rodata` (read-only data/constants like `prg32_splash_logo`, sometimes referred to as DROM).

### 2. ROM (Internal Boot ROM)
The chip contains a hardcoded internal ROM that holds the first-stage bootloader and core system functions (like basic UART and SPI routines). This is burned into the silicon at the factory and cannot be changed.

### 3. RAM (Internal Memory)
RAM is the fast, internal silicon memory used for variables, the heap, and high-performance code. The ESP32-C6 RAM is divided into specialized sections:

#### HP SRAM (High-Performance SRAM)
The main internal RAM consists of 512 KB of High-Performance SRAM. 
- **Address Range:** `0x4080_0000` to `0x4087_FFFF`.
- **Usage:** This is where your `.data` (initialized variables), `.bss` (zero-initialized variables), and the dynamic heap live. 

**IRAM vs. DRAM:**
The HP SRAM is a unified block of memory, but it is accessed via different hardware buses depending on what the CPU is doing:
- **IRAM (Instruction RAM):** When the CPU fetches executable code from SRAM, it uses the instruction bus. Code placed here (using the `IRAM_ATTR` macro) executes significantly faster than code in Flash and is essential for interrupt handlers (ISRs). The executable cartridge buffer `prg32_cart_exec` is explicitly placed in the `.iram1.data` section with 16-byte alignment (`__attribute__((aligned(16)))`) so uploaded games run from this high-speed memory. (The ESP32-P4 bring-up build places the window in `.bss` instead, at `0x4ff40000`, behind the P4's caches; see [platform primitives](../software/platform_port.md).)
- **DRAM (Data RAM):** When the CPU reads or writes variables, it uses the data bus. The exact same physical SRAM is treated as DRAM when accessed this way. 

#### LP SRAM (Low-Power SRAM)
A smaller 16 KB block of memory that remains powered on even when the main CPU goes into deep sleep. 
- **Address Range:** `0x5000_0000` to `0x5000_3FFF`.
- **Usage:** Used for the RTC (Real-Time Clock) controller, wake stubs, and variables that must survive deep sleep (`RTC_DATA_ATTR`).

---

## Memory Analysis Tooling

To help you monitor and optimize PRG32 firmware and games, PRG32 ships a memory analysis tool.

### Running the Tool
You can analyze both the static firmware size and the live dynamic heap usage with a single command:
```bash
python3 -m prg32 esp32c6 memory --url http://192.168.4.1
```

### 1. Static Memory Analysis (Build-time)
When you run the tool, it first inspects the `build-esp32c6/PRG32.map` file generated during your last build. It provides a breakdown of how much Flash and RAM your firmware consumes statically (before it even boots).

**Advanced Static Options:**
- **Component Breakdown (`--details`):** To see exactly which `.o` files are taking up space inside a specific component, use the `--details` flag.
  ```bash
  # See per-file sizes for the PRG32 library (libprg32.a)
  python3 -m prg32 esp32c6 memory --details prg32
  
  # See per-file sizes for the entire project
  python3 -m prg32 esp32c6 memory --details all
  ```
- **Microscopic Symbol View (`--top-symbols`):** To see the absolute largest variables and functions across the entire firmware, use the `--top-symbols N` flag. This uses the RISC-V `nm` tool to parse the ELF file.
  ```bash
  python3 -m prg32 esp32c6 memory --top-symbols 15
  ```
- **Hardware-Aware Filtering (`--symbol-filter`):** When looking at top symbols, you can filter them by memory type. For example, filtering by `ram` will strictly check the hardware addresses to ensure you only see objects taking up precious internal SRAM (including IRAM functions!), completely ignoring huge `.rodata` assets sitting safely in external Flash.
  ```bash
  python3 -m prg32 esp32c6 memory --top-symbols 10 --symbol-filter ram
  ```

### 2. Dynamic Memory Analysis (Run-time)
After the static analysis, the tool makes an HTTP request to the running ESP32-C6 (via the PRG32 web server API) to query the exact state of the dynamic heap in real-time.

**Task Tracking:**
By default, the tool shows total free and allocated heap space. If you want to see exactly which FreeRTOS tasks (e.g., `main`, `wifi`, `httpd`) are hoarding memory, you can enable Heap Task Tracking:
1. If you have not built the project before, run `python3 -m prg32 esp32c6 build`.
2. Run `python3 -m prg32 esp32c6 build -e` (or `--enable-heap-tracking`) and then `python3 -m prg32 esp32c6 flash` (or `python3 -m prg32 esp32c6 build -e && python3 -m prg32 esp32c6 flash`).

When task tracking is compiled into the firmware, the memory command will automatically detect it and print a detailed table of memory consumption per task! Note that allocations made before the FreeRTOS scheduler starts (or by tasks that have been deleted) will be grouped under `System / Startup`.

**Boot Memory Checkpoints (Chronological Timeline):**
When heap tracking is enabled, the firmware also records "Boot Checkpoints." These checkpoints measure the drop in the *global* free heap between major subsystem initializations (e.g., `prg32_display_init`, `wifi_scores_init`).

It is important to understand the difference between these two tables:
- **Task Tracking** shows memory **Ownership**. It tracks exactly which thread's name was active when `malloc()` was called. 
- **Boot Checkpoints** shows a **Chronological Timeline**. It measures the drop in the *global* free heap between two points in time, regardless of who allocated it.

For example, if you look at a checkpoint for Wi-Fi initialization, the global free heap might drop by ~67 KiB. However, the `main` task might only own ~43 KiB total. This perfectly adds up! When `main` initializes Wi-Fi, it asks FreeRTOS to spawn new tasks. The 67 KiB global drop accounts for `main`'s allocations *plus* the OS carving out stacks for the new tasks, *plus* the background allocations made by those new tasks waking up before the initialization function even returns. The checkpoints show you *when* the memory vanished, and the Task Tracker tells you *who* took it.

**Call Stack Breakdown (Heap Tracing):**
> [!WARNING]
> Detailed heap tracing with function-level call stacks is officially disabled and unsupported in ESP-IDF v5.4 and v5.5 for all RISC-V architectures (including the ESP32-C6). This is due to a limitation in the GCC toolchain's `__builtin_return_address` function on RISC-V, which forces the stack depth to be clamped to 0.
> 
> Because of this hardware/toolchain limitation, we do not provide a `--enable-heap-tracing` flag, as it cannot record the Program Counters (PCs) necessary to resolve function names. Task Tracking (`--enable-heap-tracking`) is the deepest level of memory profiling officially supported on this architecture.
