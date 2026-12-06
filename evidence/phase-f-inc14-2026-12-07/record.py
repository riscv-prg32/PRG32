"""Record the C6 UART console with a host timestamp per line, without touching DTR/RTS."""
import sys, time
from prg32.usb_protocol import open_stream
port, secs, out = sys.argv[1], float(sys.argv[2]), sys.argv[3]
s = open_stream(port, 115200, 5)
end = time.time() + secs
partial = b""
with open(out, "w", buffering=1) as f:
    while time.time() < end:
        partial += s.read(4096)
        *lines, partial = partial.split(b"\n")
        for line in lines:
            f.write(time.strftime("%H:%M:%S ") + line.decode("utf-8", "replace").rstrip("\r") + "\n")
s.close()
