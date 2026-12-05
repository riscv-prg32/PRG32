"""Compare a running PRG32's audio engine with the golden vectors.

The firmware renders the engine's self-test scenarios
(components/prg32_audio/audio_selftest.c) and replies with the SHA-256 of
each output; this command compares them with tests/golden/vectors.json, where
the host harness recorded the same scenarios. Equal hashes mean the board's
engine produced the same PCM, sample for sample, as the host and QEMU
(docs/software/audio_engine.md#board-pcm-self-test).

Transports: HTTP (``--url``: POST /api/audio/selftest) or the device protocol
(``--port``: the AUDIO_SELFTEST message, on a board's USB or UART port or
QEMU's socket). The device must not be running a cartridge.
"""

from __future__ import annotations

import argparse
import json
import urllib.error
import urllib.request
from pathlib import Path

from prg32.esp32c6.find_port import resolve_port
from prg32.usb_protocol import AUDIO_SELFTEST_TIMEOUT, ProtocolClient, audio_selftest, open_stream
from prg32.utilities.logging import *

VECTORS = Path(__file__).resolve().parents[2] / "tests" / "golden" / "vectors.json"


def load_vectors(path: Path = VECTORS) -> dict:
    data = json.loads(Path(path).read_text())
    return data.get("vectors", data)


def compare(reply: dict, vectors: dict) -> list[dict]:
    """One row per output of the device reply: its golden file, whether the
    size and the SHA-256 equal the recorded vector, and why not. Pure, so the
    unit tests can call it."""
    rows = []
    for output in reply.get("outputs", []):
        name = str(output.get("file", ""))
        expected = vectors.get(name)
        row = {"file": name, "bytes": output.get("bytes"), "sha256": output.get("sha256"),
               "render_us": output.get("render_us"), "match": False, "reason": ""}
        if expected is None:
            row["reason"] = "no golden vector of that name"
        elif output.get("bytes") != expected.get("bytes"):
            row["reason"] = f"{output.get('bytes')} bytes, golden {expected.get('bytes')}"
        elif output.get("sha256") != expected.get("sha256"):
            row["reason"] = "SHA-256 differs"
        else:
            row["match"] = True
        rows.append(row)
    return rows


def _http_selftest(url: str) -> dict:
    endpoint = url.rstrip("/") + "/api/audio/selftest"
    request = urllib.request.Request(endpoint, data=b"", method="POST")
    try:
        with urllib.request.urlopen(request, timeout=AUDIO_SELFTEST_TIMEOUT) as response:
            reply = json.loads(response.read().decode("utf-8"))
    except urllib.error.HTTPError as exc:
        if exc.code == 404:
            raise SystemExit("this PRG32 firmware has no audio self-test (firmware before "
                             "Phase D increment 15)") from exc
        raise SystemExit(f"audio self-test failed: HTTP {exc.code}") from exc
    except urllib.error.URLError as exc:
        raise SystemExit(f"audio self-test failed: {exc}") from exc
    if not reply.get("ok", False):
        raise SystemExit(reply.get("error", "device refused the audio self-test"))
    return reply


def audio_selftest_cli(args: argparse.Namespace) -> None:
    if getattr(args, "url", None):
        reply = _http_selftest(args.url)
    else:
        port = resolve_port(getattr(args, "port", None))
        client = ProtocolClient(open_stream(port, int(args.baud), float(args.timeout)), float(args.timeout))
        try:
            reply = audio_selftest(client)
        finally:
            client.close()
    rows = compare(reply, load_vectors())
    log_info(f"target {reply.get('target')}: {len(rows)} outputs, engine {reply.get('engine_rate')} Hz, "
             f"{reply.get('voices')} voices, rendered in {int(reply.get('render_us', 0)) / 1e6:.2f} s")
    for row in rows:
        mark = "match" if row["match"] else f"DIFFERS ({row['reason']})"
        print(f"  {row['file']:<34} {row['bytes']!s:>7} bytes  {mark}")
    if args.out:
        Path(args.out).write_text(json.dumps({"reply": reply, "rows": rows}, indent=2) + "\n")
    failed = [row for row in rows if not row["match"]]
    if not rows or failed:
        raise SystemExit(f"audio self-test: {len(failed)} of {len(rows)} outputs differ from the golden vectors")
    log_ok(f"audio self-test: all {len(rows)} outputs equal the golden vectors")
