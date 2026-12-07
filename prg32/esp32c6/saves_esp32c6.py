"""List, export, import, and delete cartridge saves on a running PRG32.

The commands use the device protocol's save messages
(docs/software/usb_protocol.md, "Save messages"), so they work on the board
over USB and on QEMU over its socket, with or without a cartridge running.
With ``--url`` they use the board's HTTP API instead (docs/software/api.md,
"Saves"; Phase F increment 3), for a board reached only over the network.
An exported save is a `.prg32sav` file (docs/software/save_abi.md): the bytes
the console stores, which any PRG32 can import.
"""

from __future__ import annotations

import argparse
import re
from pathlib import Path

from prg32.esp32c6.find_port import resolve_port
from prg32.save.prg32sav import SLOT_COUNT, SaveFormatError, unpack
from prg32.save.transfer import HttpSaves, ProtocolSaves
from prg32.usb_protocol import ProtocolClient, open_stream
from prg32.utilities.logging import *


def _connect(args: argparse.Namespace) -> ProtocolSaves | HttpSaves:
    """The save transport the arguments name: HTTP with --url, else the
    device protocol on --port."""
    url = getattr(args, "url", None)
    if url:
        saves: ProtocolSaves | HttpSaves = HttpSaves(url, float(args.timeout))
    else:
        if getattr(args, "port_required", False) and not args.port:
            raise SystemExit("--port is required (or --url for HTTP)")
        port = resolve_port(args.port)
        client = ProtocolClient(open_stream(port, int(args.baud), float(args.timeout)), float(args.timeout))
        saves = ProtocolSaves(client)
    try:
        saves.require()
    except SystemExit:
        saves.close()
        raise
    return saves


def _check_slot(slot: int) -> int:
    if not 0 <= slot < SLOT_COUNT:
        raise SystemExit(f"save slot must be 0 to {SLOT_COUNT - 1}")
    return slot


def save_file_name(app: str, slot: int) -> str:
    """A file name for a save: the identity with unsafe characters replaced.

    The identity inside the file is what counts on import; the name is only
    for people, so `name:Pong` becomes `name_Pong.slot3.prg32sav`."""
    safe = re.sub(r"[^A-Za-z0-9._-]", "_", app).strip(".") or "save"
    return f"{safe}.slot{slot}.prg32sav"


def save_list_cli(args: argparse.Namespace) -> None:
    client = _connect(args)
    try:
        reply = client.list(args.app)
    finally:
        client.close()
    saves = reply.get("saves", [])
    print(f"{'APPLICATION':40} {'SLOT':>4} {'BYTES':>6} {'SCHEMA':>6} {'SEQUENCE':>8}")
    for save in saves:
        print(f"{save.get('app', ''):40} {save.get('slot', 0):>4} {save.get('size', 0):>6} "
              f"{save.get('schema', 0):>6} {save.get('sequence', 0):>8}")
    print(f"{len(saves)} saves listed; {reply.get('count', len(saves))} on the device, "
          f"{reply.get('used', 0)} of {reply.get('capacity', 0)} bytes used")
    store = reply.get("store")
    if isinstance(store, dict):
        print(store_summary(store))


def store_summary(store: dict) -> str:
    """One line of the store counters (docs/software/save_abi.md#store-counters)."""
    return (f"store: bank {store.get('bank')} generation {store.get('generation')}, "
            f"{store.get('bank_end')} of {store.get('bank_size')} bank bytes written"
            f"{', compaction pending' if store.get('dirty') else ''}; "
            f"{store.get('appends')} commits (last {store.get('append_last_us')} us), "
            f"{store.get('compactions')} compactions (last {store.get('compact_last_us')} us, "
            f"erase {store.get('erase_last_us')} us), mount {store.get('mount_us')} us, "
            f"{store.get('failures')} flash failures"
            + (f", {store.get('skipped')} writes equal to the stored save skipped"
               if "skipped" in store else "")
            + (f", {store.get('busy')} refused as too soon (PRG32_SAVE_ERR_BUSY)"
               if "busy" in store else "")
            + (f", {store.get('full_deletes')} deleted from a full store by a compaction"
               if store.get("full_deletes") else "")
            + " since boot")


def save_export_cli(args: argparse.Namespace) -> None:
    if args.all == (args.app is not None):
        raise SystemExit("name a save with --app and --slot, or use --all")
    client = _connect(args)
    try:
        if args.all:
            out_dir = Path(args.out_dir or ".")
            out_dir.mkdir(parents=True, exist_ok=True)
            used: set[str] = set()
            saves = client.list().get("saves", [])
            for save in saves:
                name = save_file_name(save["app"], int(save["slot"]))
                stem = name.removesuffix(".prg32sav")
                counter = 2
                while name in used:
                    name = f"{stem}-{counter}.prg32sav"
                    counter += 1
                used.add(name)
                data = client.export(save["app"], int(save["slot"]))
                (out_dir / name).write_bytes(data)
                print(f"{save['app']} slot {save['slot']}: {len(data)} bytes -> {out_dir / name}")
            log_ok(f"exported {len(saves)} saves to {out_dir}")
            return
        if args.slot is None:
            raise SystemExit("--slot is required with --app")
        slot = _check_slot(args.slot)
        data = client.export(args.app, slot)
    finally:
        client.close()
    out = Path(args.out or save_file_name(args.app, slot))
    out.write_bytes(data)
    save = unpack(data)
    log_ok(f"exported {save.app_id} slot {save.slot} ({len(save.payload)} bytes, "
           f"schema {save.schema}) to {out}")


def save_import_cli(args: argparse.Namespace) -> None:
    containers = []
    for path in args.files:
        data = Path(path).read_bytes()
        try:
            unpack(data)
        except SaveFormatError as exc:
            raise SystemExit(f"{path}: not a valid save: {exc}") from exc
        containers.append((path, data))
    client = _connect(args)
    try:
        for path, data in containers:
            stored = client.import_save(data)
            log_ok(f"{path}: stored {stored.get('app')} slot {stored.get('slot')} "
                   f"({stored.get('size')} bytes, sequence {stored.get('sequence')})")
    finally:
        client.close()


def save_delete_cli(args: argparse.Namespace) -> None:
    slot = _check_slot(args.slot)
    client = _connect(args)
    try:
        deleted = client.delete(args.app, slot)
    finally:
        client.close()
    if deleted:
        log_ok(f"deleted {args.app} slot {slot}")
    else:
        log_ok(f"{args.app} slot {slot} had no save")
