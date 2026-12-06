"""Probe the HTTP save routes of a running board (Phase E increment 10).

Usage: python3 save_http_probe.py http://<board>

It needs no cartridge: it asks for saves that do not exist and sends
malformed queries, then prints one line per check and exits with 1 if any
check fails. It deletes only the save name:probe-none, slot 8, which it
expects not to exist. Run `input-trace --url` for the routes with a real save.
"""

import json
import sys
import urllib.error
import urllib.request


def call(url: str, path: str, post: bool) -> tuple[int, bytes]:
    request = urllib.request.Request(url + path, data=b"" if post else None,
                                     method="POST" if post else "GET")
    try:
        with urllib.request.urlopen(request, timeout=10) as response:
            return response.status, response.read()
    except urllib.error.HTTPError as exc:
        return exc.code, exc.read()


def main() -> int:
    url = sys.argv[1].rstrip("/")
    failures = 0

    def check(name: str, ok: bool, detail: str) -> None:
        nonlocal failures
        failures += not ok
        print(f"{'PASS' if ok else 'FAIL'} {name}: {detail}")

    status, body = call(url, "/api", False)
    paths = [e["path"] for e in json.loads(body)["endpoints"]]
    for path in ("/api/saves/export", "/api/saves/delete"):
        check(f"listed {path}", paths.count(path) == 1, f"{paths.count(path)} time(s)")

    cases = [
        ("export missing save", "/api/saves/export?app=name%3Aprobe-none&slot=8", False, 404, b"save not found"),
        ("delete missing save", "/api/saves/delete?app=name%3Aprobe-none&slot=8", True, 200,
         b'{"ok":true,"deleted":false}'),
        ("no app", "/api/saves/export?slot=0", False, 400, b"invalid save request"),
        ("no slot", "/api/saves/export?app=name%3Ax", False, 400, b"invalid save request"),
        ("empty app", "/api/saves/export?app=&slot=0", False, 400, b"invalid save request"),
        ("slot 9", "/api/saves/export?app=name%3Ax&slot=9", False, 400, b"invalid save request"),
        ("slot not a number", "/api/saves/delete?app=name%3Ax&slot=1a", True, 400, b"invalid save request"),
        ("bad escape", "/api/saves/export?app=name%3&slot=0", False, 400, b"invalid save request"),
        ("NUL escape", "/api/saves/export?app=name%00&slot=0", False, 400, b"invalid save request"),
        ("app of 64 bytes", "/api/saves/export?app=" + "a" * 64 + "&slot=0", False, 400,
         b"invalid save request"),
        ("export by POST", "/api/saves/export?app=name%3Ax&slot=0", True, 405, None),
    ]
    for name, path, post, want, text in cases:
        status, body = call(url, path, post)
        ok = status == want and (text is None or body.strip() == text)
        check(name, ok, f"{status} {body.strip()[:60]!r}")
    print(f"{failures} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
