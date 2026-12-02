# Platform Primitives (`prg32_port`)

`components/prg32/prg32_port.h` and `prg32_port.c` hold the target-specific
operations that the common runtime needs. They are firmware-internal: no
cartridge sees them, and they are not part of the [ABI](abi.md). The
[unified platform plan](../roadmap/unified_platform_plan.md) adds new targets
(the ESP32-P4) by changing this file pair and the drivers, not the runtime.

| Function | Purpose | ESP32-C6 and ESP32-C3 QEMU |
|---|---|---|
| `prg32_port_exec_sync(code, size)` | Make code just copied into the cartridge execution window visible to instruction fetch. The loader calls it after the copy and before the first entry call. | `fence.i`: the window is internal SRAM with no instruction cache in front of it |
| `prg32_port_time_us()` | Monotonic microseconds since boot | `esp_timer_get_time()` |
| `prg32_ticks_ms()` | The cartridge ABI clock (index 0), wrapping 32-bit milliseconds | `esp_timer_get_time() / 1000`; previously defined identically in each display backend |
| `prg32_port_get_caps(&caps)` | Capability descriptor of the build: target, display backend, execution window base and size, logical framebuffer, slots, CPU cores, audio mode, voices, and rate | Filled from `sdkconfig`; nothing probed at run time |
| `prg32_port_log_caps()` | Prints the descriptor once, when the cartridge runtime starts | — |

The boot console shows the descriptor, for example on QEMU:

```text
I (1124) prg32_port: target=esp32c3 cores=1 display=qemu-rgb game=320x200 exec=0x40381a80+131072 slots=8 audio=mono voices=8 rate=22050
```

Rules:

- The cartridge execution window (`prg32_cart_exec` in `prg32_cart.c`) stays
  where it is. Legacy absolute-import cartridges depend on its address
  (`0x408023a0` on the ESP32-C6 `breadboard1` build); see
  [ABI compatibility](../agents/cartridge_abi_compatibility.md).
- Add a primitive only when common code needs it. Synchronization and DMA
  primitives arrive with the first code that uses them (ESP32-P4 bring-up).
- Golden vectors and the ABI freeze ([golden vectors](golden_vectors.md)) must
  pass unchanged after any move into this layer.
