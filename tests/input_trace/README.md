# Input Trace

The trace cartridge (`trace.c`), the default script (`default.json`) and its
expected trace (`default.expected.txt`). They are used by
`python3 -m prg32 {qemu,esp32p4,esp32c6} input-trace`, which plays the script
on a running target and compares what the cartridge read.

See [Input Trace](../../docs/software/input_trace.md). The host tests are in
`tests/test_input_trace.py`. The trace is not part of `python3 -m prg32 test`,
because it needs a running target.
