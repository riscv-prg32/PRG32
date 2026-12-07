"""Save transfers to and from a running PRG32, over either link.

Two transports offer the same five calls (list, export, import, delete, and
the store counters), so the `save-*` commands and `save-faults` work the same
way over both:

* ``ProtocolSaves``: the device protocol's save messages
  (docs/software/usb_protocol.md, "Save messages"), on a board's USB or UART
  port or QEMU's socket;
* ``HttpSaves``: the board's HTTP API (docs/software/api.md, "Saves"):
  ``GET /api/saves``, ``GET /api/saves/export``, ``POST /api/saves/import``
  and ``POST /api/saves/delete``, for a board reached only over the network.

``import_save(container, check=False)`` sends a container without the host's
own check, so that ``save-limits`` can see the device refuse a malformed one.

Both return the device's own JSON: ``list()`` gives ``count``, ``capacity``,
``used``, the limits, ``saves`` and, since Phase F increment 3, ``store``
(the store counters, docs/software/save_abi.md#store-counters).
``runtime()`` gives the board's runtime fields (HELLO's ``runtime`` or
``GET /api/runtime``); since Phase F increment 14 both have ``uptime_ms``
and ``reset_reason``, so a test can tell whether and why the board restarted.
"""

from __future__ import annotations

import json
import urllib.error
import urllib.parse
import urllib.request

from prg32.save.prg32sav import SaveFormatError, unpack


class ProtocolSaves:
    """Saves over the device protocol, through an open ProtocolClient."""

    def __init__(self, client) -> None:
        self.client = client

    def require(self) -> dict:
        from prg32.usb_protocol import require_saves

        return require_saves(self.client)

    def list(self, app: str | None = None) -> dict:
        from prg32.usb_protocol import save_list

        return save_list(self.client, app)

    def export(self, app: str, slot: int) -> bytes:
        from prg32.usb_protocol import save_export

        return save_export(self.client, app, slot)

    def import_save(self, container: bytes, check: bool = True) -> dict:
        from prg32.usb_protocol import save_import

        return save_import(self.client, container, check=check)

    def delete(self, app: str, slot: int) -> bool:
        from prg32.usb_protocol import save_delete

        return save_delete(self.client, app, slot)

    def runtime(self) -> dict:
        from prg32.usb_protocol import hello

        reply = hello(self.client).get("runtime")
        return reply if isinstance(reply, dict) else {}

    def close(self) -> None:
        self.client.close()


class HttpSaves:
    """Saves over the board's HTTP API."""

    NEEDED = ("/api/saves", "/api/saves/export", "/api/saves/import", "/api/saves/delete")

    def __init__(self, url: str, timeout: float = 10.0) -> None:
        self.url = url.rstrip("/")
        self.timeout = timeout

    def request(self, path: str, data: bytes | None = None, *, timeout: float | None = None,
                content_type: str = "application/octet-stream") -> bytes:
        headers = {"Content-Type": content_type} if data is not None else {}
        request = urllib.request.Request(self.url + path, data=data, headers=headers,
                                         method="POST" if data is not None else "GET")
        try:
            with urllib.request.urlopen(request, timeout=timeout or self.timeout) as response:
                return response.read()
        except urllib.error.HTTPError as exc:
            reason = exc.read().decode("utf-8", errors="replace").strip() or exc.reason
            raise SystemExit(f"{path}: HTTP {exc.code}: {reason}") from exc
        except (urllib.error.URLError, OSError) as exc:
            raise SystemExit(f"cannot reach {self.url}: {exc}") from exc

    def request_json(self, path: str, data: bytes | None = None, *,
                     timeout: float | None = None) -> dict:
        body = self.request(path, data, timeout=timeout)
        try:
            reply = json.loads(body.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise SystemExit(f"{path}: the device returned invalid JSON") from exc
        if not isinstance(reply, dict) or not reply.get("ok", False):
            raise SystemExit(f"{path}: {reply.get('error', 'refused') if isinstance(reply, dict) else 'refused'}")
        return reply

    def require(self) -> dict:
        """The /api index, or stop when the firmware lacks the save routes."""
        try:
            index = json.loads(self.request("/api").decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise SystemExit("/api: the device returned invalid JSON") from exc
        paths = {entry.get("path") for entry in index.get("endpoints", []) if entry.get("available")}
        missing = [path for path in self.NEEDED if path not in paths]
        if missing:
            raise SystemExit("this PRG32 firmware has no " + ", ".join(missing)
                             + " (save transfers over HTTP need Phase F increment 3 firmware)")
        return index

    def list(self, app: str | None = None) -> dict:
        reply = self.request_json("/api/saves")
        if app:
            reply["saves"] = [save for save in reply.get("saves", []) if save.get("app") == app]
        return reply

    @staticmethod
    def _query(app: str, slot: int) -> str:
        return urllib.parse.urlencode({"app": app, "slot": slot})

    def export(self, app: str, slot: int) -> bytes:
        data = self.request("/api/saves/export?" + self._query(app, slot))
        try:
            unpack(data)
        except SaveFormatError as exc:
            raise SystemExit(f"the device exported a damaged save: {exc}") from exc
        return data

    def import_save(self, container: bytes, check: bool = True) -> dict:
        try:
            if check:
                unpack(container)
        except SaveFormatError as exc:
            raise SystemExit(f"not a valid save: {exc}") from exc
        # A compaction erases a 256 KiB bank before the reply: allow for it.
        reply = self.request_json("/api/saves/import", container, timeout=max(self.timeout, 30.0))
        saved = reply.get("saved")
        if not isinstance(saved, dict):
            raise SystemExit("device did not confirm the stored save")
        return saved

    def delete(self, app: str, slot: int) -> bool:
        reply = self.request_json("/api/saves/delete?" + self._query(app, slot), b"")
        return bool(reply.get("deleted", False))

    def runtime(self) -> dict:
        try:
            reply = json.loads(self.request("/api/runtime").decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise SystemExit("/api/runtime: the device returned invalid JSON") from exc
        return reply if isinstance(reply, dict) else {}

    def close(self) -> None:
        pass
