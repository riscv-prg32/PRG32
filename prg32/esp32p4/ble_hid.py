"""Bluetooth LE HID devices on the ESP32-P4: status, pairing, and forgetting
over HTTP (docs/hardware/ble_hid.md).

The firmware's Bluetooth LE HID host runs on the P4 and reaches the
Bluetooth controller of the DEV-KIT's ESP32-C6 companion chip over
ESP-Hosted. Three endpoints drive it:

  GET  /api/ble          state, companion firmware, bonds, open devices (by
                         name), and counters since boot;
  POST /api/ble/pair     look for a HID device in pairing mode for some
                         seconds and connect to the nearest one;
  POST /api/ble/forget   disconnect every device and delete every bond.

`prg32 esp32p4 ble pair` posts the request, then follows the status until
the device is connected, its open failed, or no device in pairing mode was
found. The firmware reports no device address, and neither does this
command.
"""

from __future__ import annotations

import argparse
import json
import time
import urllib.error
import urllib.request

from prg32.utilities.logging import *

DEFAULT_PAIR_SECONDS = 10
MAX_PAIR_SECONDS = 60
# After the scan: the connection may take up to 30 s (esp_hidh's connect
# timeout), then the services and the report map are read.
OPEN_ALLOWANCE_SECONDS = 45.0
POLL_SECONDS = 1.0


def _request(url: str, path: str, body: dict | None = None,
             timeout: float = 10.0) -> tuple[int, dict]:
    data = None if body is None else json.dumps(body).encode("utf-8")
    request = urllib.request.Request(url.rstrip("/") + path, data=data,
                                     method="GET" if body is None else "POST",
                                     headers={"Accept": "application/json",
                                              "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(request, timeout=timeout) as reply:
            return reply.status, json.loads(reply.read().decode("utf-8"))
    except urllib.error.HTTPError as exc:
        text = exc.read().decode("utf-8", "replace")
        try:
            return exc.code, json.loads(text)
        except ValueError:
            return exc.code, {"error": text.strip()}


def status(url: str, timeout: float = 10.0) -> dict:
    """GET /api/ble."""
    code, reply = _request(url, "/api/ble", timeout=timeout)
    if code == 404:
        raise SystemExit("this firmware has no /api/ble (built before Bluetooth LE HID)")
    if code != 200:
        raise SystemExit(f"GET /api/ble: HTTP {code}: {reply}")
    return reply


def describe(reply: dict) -> list[str]:
    """Readable lines for a GET /api/ble reply."""
    if not reply.get("ble_hid"):
        return ["Bluetooth LE HID: not in this firmware (ESP32-P4 builds only)"]
    lines = [
        f"Bluetooth LE HID: {reply['state']}; companion firmware "
        f"{reply.get('companion_firmware') or 'unknown'} (controller init "
        f"{reply['controller_init']}, enable {reply['controller_enable']})",
        f"bonds {reply['bonds']}; since boot: connects {reply['connects']}, disconnects "
        f"{reply['disconnects']}, failed {reply['failed']}, encrypted {reply['encrypted']}, "
        f"reports {reply['reports']} ({reply['changes']} changing the input, "
        f"{reply['unread']} unread), scans {reply['scans']}",
        f"last scan: {reply['last_advertisers']} advertising reports; last pair scan: "
        f"{reply['last_hid']} HID device(s) in pairing mode",
    ]
    devices = reply.get("devices", [])
    if not devices:
        lines.append("no device connected")
    for device in devices:
        parts = [name for name in ("controller", "keyboard", "mouse") if device.get(name)]
        lines.append(f"connected: {device.get('name') or '(no name)'} ({', '.join(parts)})")
    return lines


def pair_outcome(before: dict, now: dict) -> str | None:
    """How a pairing request ended, from the status before it and now:
    'connected', 'failed', 'none' (no device in pairing mode found), or None
    while it is still going."""
    if now["connects"] > before["connects"]:
        return "connected"
    if now["failed"] > before["failed"]:
        return "failed"
    if now["scans"] > before["scans"] and now["state"] == "ready" and now["last_hid"] == 0:
        return "none"
    return None


def ble_cli(args: argparse.Namespace) -> None:
    try:
        before = status(args.url, args.timeout)
    except urllib.error.URLError as exc:
        raise SystemExit(f"ble: cannot reach the device: {exc}") from exc
    if args.action == "status":
        if args.json:
            print(json.dumps(before, indent=2))
        else:
            print("\n".join(describe(before)))
        return
    if not before.get("ble_hid"):
        raise SystemExit("this device has no Bluetooth LE HID host (ESP32-P4 builds only)")
    if args.action == "forget":
        code, reply = _request(args.url, "/api/ble/forget", {}, args.timeout)
        if code != 200:
            raise SystemExit(f"forget refused (HTTP {code}): Bluetooth is {reply.get('state')}")
        time.sleep(2.0)
        print("\n".join(describe(status(args.url, args.timeout))))
        return
    seconds = int(args.seconds)
    if not 1 <= seconds <= MAX_PAIR_SECONDS:
        raise SystemExit(f"--seconds must be 1 to {MAX_PAIR_SECONDS}")
    code, reply = _request(args.url, "/api/ble/pair", {"seconds": seconds}, args.timeout)
    if code != 200:
        raise SystemExit(f"pair refused (HTTP {code}): Bluetooth is {reply.get('state')}")
    log_info(f"looking for a HID device in pairing mode for {seconds} s: put it in pairing mode "
             "now, close to the board")
    deadline = time.monotonic() + seconds + OPEN_ALLOWANCE_SECONDS
    outcome = None
    now = reply
    while outcome is None and time.monotonic() < deadline:
        time.sleep(POLL_SECONDS)
        now = status(args.url, args.timeout)
        outcome = pair_outcome(before, now)
    print("\n".join(describe(now)))
    if outcome == "connected":
        print("PASS  paired and connected")
        return
    if outcome == "none":
        raise SystemExit("FAIL  no HID device in pairing mode was found")
    if outcome == "failed":
        raise SystemExit("FAIL  the device was found but did not open (see the board's log)")
    raise SystemExit("FAIL  timed out waiting for the device")


def add_ble_command(subparsers) -> argparse.ArgumentParser:
    p = subparsers.add_parser(
        "ble",
        help="Bluetooth LE HID devices on the ESP32-P4: status, pair, forget")
    p.add_argument("action", choices=("status", "pair", "forget"),
                   help="status: show the host and its devices; pair: connect a device in "
                        "pairing mode; forget: disconnect every device and delete every bond")
    p.add_argument("--url", required=True, help="Device HTTP URL (/api/ble)")
    p.add_argument("--seconds", type=int, default=DEFAULT_PAIR_SECONDS,
                   help=f"pair: how long to look (1 to {MAX_PAIR_SECONDS}, "
                        f"default {DEFAULT_PAIR_SECONDS})")
    p.add_argument("--json", action="store_true", help="status: print the raw reply")
    p.add_argument("--timeout", type=float, default=10.0, help="HTTP response timeout")
    p.set_defaults(func=ble_cli)
    return p
