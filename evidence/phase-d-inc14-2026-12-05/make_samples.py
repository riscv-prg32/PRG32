"""Write the two raw 8-bit samples of handle_probe.json (Phase D increment 14):
click.raw, a 400-byte one-shot click that dies away, and loop.raw, a 256-byte
triangle played looped. Unsigned 8-bit, 128 = silence.

Usage: python3 make_samples.py (in this folder)
"""
from pathlib import Path

HERE = Path(__file__).resolve().parent
click = bytes(128 + (90 if i & 8 else -90) * (400 - i) // 400 for i in range(400))
loop = bytes(i * 2 if i < 128 else 511 - i * 2 for i in range(256))
(HERE / "click.raw").write_bytes(click)
(HERE / "loop.raw").write_bytes(loop)
print(f"click.raw {len(click)} bytes, loop.raw {len(loop)} bytes")
