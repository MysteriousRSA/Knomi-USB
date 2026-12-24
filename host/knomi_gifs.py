#!/usr/bin/env python3
"""USB-C GIF Pack & Configuration CLI + Client Library for Knomi-USB.

Supports:
- Standard 240x240 `.gif` files AND stock `bigtreetech/KNOMI` `gif_*.c` C-array files
- Live USB-C upload (`@K1G`), delete, and listing with per-chunk + full-file CRC-16
- Persistent device configuration (`@K1C`): theme colors, brightness, rotation, GIF toggles
- One-command download & extraction of official stock KNOMI V2 GIFs
"""

from __future__ import annotations

import argparse
import base64
import json
import os
import pathlib
import re
import sys
import threading
import time
import urllib.request
from typing import Any, Callable, Optional

try:
    import serial as pyserial  # type: ignore
    from serial.tools import list_ports  # type: ignore

    HAS_PYSERIAL = True
except ImportError:
    pyserial = None
    list_ports = None
    HAS_PYSERIAL = False

from knomi_usb_bridge import NonResettingSerial, crc16_ccitt, encode_frame


KNOMI_STOCK_COMMIT = "0c0cda214377b94b90efed274ba51b04d25c6e89"
KNOMI_STOCK_RAW_BASE = f"https://raw.githubusercontent.com/bigtreetech/KNOMI/{KNOMI_STOCK_COMMIT}/src/gif/"

# Official stock KNOMI GIFs mapped to canonical Knomi-USB slot names
STOCK_GIF_FILES: dict[str, str] = {
    "standby": "gif_standby.c",
    "voron": "gif_voron.c",
    "homing": "gif_homing.c",
    "probing": "gif_probing.c",
    "qgling": "gif_qgling.c",
    "heated": "gif_heated.c",
    "printing": "gif_print.c",
    "print_ok": "gif_print_ok.c",
    "printed": "gif_printed.c",
}

CANONICAL_SLOTS: tuple[str, ...] = (
    "standby",
    "voron",
    "homing",
    "probing",
    "qgling",
    "heating_nozzle",
    "heating_bed",
    "printing",
    "printed",
    "paused",
    "error",
)

SLOT_ALIASES: dict[str, str] = {
    "gif_standby": "standby",
    "idle": "standby",
    "gif_voron": "voron",
    "welcome": "voron",
    "boot": "voron",
    "gif_homing": "homing",
    "home": "homing",
    "gif_probing": "probing",
    "probe": "probing",
    "bed_mesh": "probing",
    "gif_qgling": "qgling",
    "qgl": "qgling",
    "leveling": "qgling",
    "gif_heated": "heated",
    "gif_print": "printing",
    "print": "printing",
    "gif_printed": "printed",
    "complete": "printed",
    "gif_print_ok": "print_ok",
    "pause": "paused",
    "err": "error",
    "shutdown": "error",
}

CHUNK_RAW_BYTES = 240  # 320 base64 chars -> fits safely inside 640-byte frame limit


def encode_cmd_frame(prefix: str, payload: dict[str, Any]) -> bytes:
    body = f"{prefix}," + json.dumps(payload, separators=(",", ":"), ensure_ascii=True)
    raw = body.encode("ascii")
    crc = crc16_ccitt(raw)
    return f"{body}*{crc:04X}\n".encode("ascii")


def parse_framed_reply(line: str, expected_prefix: str) -> Optional[dict[str, Any]]:
    idx = line.find(expected_prefix + ",")
    if idx < 0:
        return None
    sub = line[idx:]
    star = sub.rfind("*")
    if star <= len(expected_prefix) + 1 or len(sub) < star + 5:
        return None
    body = sub[:star]
    crc_hex = sub[star + 1 : star + 5]
    try:
        rx_crc = int(crc_hex, 16)
    except ValueError:
        return None
    if crc16_ccitt(body.encode("ascii")) != rx_crc:
        return None
    try:
        obj = json.loads(body[len(expected_prefix) + 1 :])
        return obj if isinstance(obj, dict) else None
    except json.JSONDecodeError:
        return None


def normalize_slot_name(filename_or_slot: str) -> str:
    stem = pathlib.Path(filename_or_slot).stem.lower().strip()
    stem = re.sub(r"[^a-z0-9_]+", "_", stem).strip("_")
    if stem in SLOT_ALIASES:
        return SLOT_ALIASES[stem]
    if stem.startswith("gif_") and len(stem) > 4:
        stripped = stem[4:]
        return SLOT_ALIASES.get(stripped, stripped)
    return stem[:20]


def extract_gif_bytes(data: bytes, filename: str = "") -> bytes:
    """Accepts raw `.gif` bytes OR a stock `bigtreetech/KNOMI` LVGL `gif_*.c` array."""
    if data[:4] in (b"GIF8",):
        return data

    # Try parsing C hex array (e.g. `0x47, 0x49, 0x46, 0x38, 0x39, 0x61, ...`)
    text = data.decode("utf-8", errors="ignore")
    m = re.search(r"\{([^{}]*0x47\s*,\s*0x49\s*,\s*0x46[^{}]*)\}", text, re.IGNORECASE | re.DOTALL)
    if m:
        hex_vals = re.findall(r"0x([0-9a-fA-F]{2})", m.group(1))
        raw = bytes(int(h, 16) for h in hex_vals)
        if raw[:4] == b"GIF8":
            return raw

    raise ValueError(f"Unsupported GIF file (missing GIF87a/GIF89a header or KNOMI C array): {filename or '<buffer>'}")


def list_serial_ports() -> list[dict[str, Any]]:
    ports: list[dict[str, Any]] = []
    if HAS_PYSERIAL and list_ports is not None:
        for p in list_ports.comports():
            vid_pid = f"{p.vid:04X}:{p.pid:04X}" if (p.vid is not None and p.pid is not None) else ""
            is_knomi = (p.vid == 0x1A86 and p.pid in (0x7522, 0x7523)) or ("CH340" in (p.description or "").upper())
            ports.append(
                {
                    "device": p.device,
                    "description": p.description or p.device,
                    "vid_pid": vid_pid,
                    "is_knomi": is_knomi,
                }
            )
    else:
        import glob

        for dev in sorted(glob.glob("/dev/ttyUSB*") + glob.glob("/dev/ttyACM*")):
            ports.append({"device": dev, "description": dev, "vid_pid": "", "is_knomi": "ttyUSB" in dev})
    # Sort likely KNOMI ports first
    ports.sort(key=lambda x: (not x["is_knomi"], x["device"]))
    return ports


def fetch_stock_gif(slot: str, timeout: float = 20.0) -> bytes:
    if slot not in STOCK_GIF_FILES:
        raise ValueError(f"Unknown stock KNOMI GIF slot: {slot}")
    url = KNOMI_STOCK_RAW_BASE + STOCK_GIF_FILES[slot]
    req = urllib.request.Request(url, headers={"User-Agent": "knomi-usb"})
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        c_data = resp.read()
    return extract_gif_bytes(c_data, STOCK_GIF_FILES[slot])


class KnomiUsbClient:
    """Thread-safe non-resetting USB-C command & telemetry client for Knomi-USB v0.3+."""

    def __init__(self, port: str, baud: int = 115200) -> None:
        self.port = port
        self.baud = baud
        self._lock = threading.RLock()
        self._ser = NonResettingSerial(port=port, vid_pid=None, baud=baud)
        self.last_heartbeat: Optional[dict[str, Any]] = None

    @property
    def is_open(self) -> bool:
        return self._ser.is_open

    def open(self) -> None:
        with self._lock:
            if not self._ser.ensure_open(time.monotonic()):
                raise OSError(f"Failed to open KNOMI serial port {self.port}")
            # Drain stale buffered bytes
            time.sleep(0.05)
            self._ser.read_lines()

    def close(self) -> None:
        with self._lock:
            self._ser.close()

    def __enter__(self) -> "KnomiUsbClient":
        self.open()
        return self

    def __exit__(self, *exc: Any) -> None:
        self.close()

    def _transact(
        self,
        cmd_prefix: str,
        reply_prefix: str,
        payload: dict[str, Any],
        timeout: float = 3.0,
        retries: int = 2,
    ) -> dict[str, Any]:
        frame = encode_cmd_frame(cmd_prefix, payload)
        last_err = "timeout"
        with self._lock:
            if not self._ser.is_open:
                raise OSError("Serial port is not open")
            for attempt in range(retries + 1):
                # Drain any queued heartbeats before sending
                for line in self._ser.read_lines():
                    hb = parse_framed_reply(line, "@K1R")
                    if hb:
                        self.last_heartbeat = hb
                if not self._ser.write_frame(frame):
                    raise OSError("Serial write failed")
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    for line in self._ser.read_lines():
                        hb = parse_framed_reply(line, "@K1R")
                        if hb:
                            self.last_heartbeat = hb
                            continue
                        rep = parse_framed_reply(line, reply_prefix)
                        if rep is not None:
                            return rep
                    time.sleep(0.005)
                last_err = f"Timed out waiting for {reply_prefix} (attempt {attempt + 1})"
        raise TimeoutError(last_err)

    def get_config(self) -> dict[str, Any]:
        return self._transact("@K1C", "@K1CR", {"op": "get"})

    def set_config(self, **fields: Any) -> dict[str, Any]:
        req = {"op": "set", **fields}
        return self._transact("@K1C", "@K1CR", req)

    def reset_config(self) -> dict[str, Any]:
        return self._transact("@K1C", "@K1CR", {"op": "reset"})

    def list_gifs(self) -> dict[str, Any]:
        return self._transact("@K1G", "@K1GR", {"op": "list"})

    def delete_gif(self, slot: str) -> dict[str, Any]:
        slot = normalize_slot_name(slot)
        return self._transact("@K1G", "@K1GR", {"op": "del", "n": slot})

    def upload_gif(
        self,
        slot: str,
        raw_gif: bytes,
        progress_cb: Optional[Callable[[int, int], None]] = None,
    ) -> dict[str, Any]:
        slot = normalize_slot_name(slot)
        gif_bytes = extract_gif_bytes(raw_gif, slot)
        total = len(gif_bytes)
        file_crc = f"{crc16_ccitt(gif_bytes):04X}"

        with self._lock:
            rep = self._transact("@K1G", "@K1GR", {"op": "put", "n": slot, "s": total}, timeout=4.0)
            if not rep.get("ok"):
                raise RuntimeError(f"Device rejected GIF upload start: {rep}")

            sent = 0
            idx = 0
            while sent < total:
                chunk = gif_bytes[sent : sent + CHUNK_RAW_BYTES]
                b64 = base64.b64encode(chunk).decode("ascii")
                rep = self._transact("@K1G", "@K1GR", {"op": "data", "i": idx, "d": b64}, timeout=3.0, retries=3)
                if not rep.get("ok"):
                    raise RuntimeError(f"Chunk {idx} failed: {rep}")
                sent += len(chunk)
                idx += 1
                if progress_cb:
                    progress_cb(sent, total)

            rep = self._transact("@K1G", "@K1GR", {"op": "end", "n": slot, "crc": file_crc}, timeout=5.0)
            if not rep.get("ok"):
                raise RuntimeError(f"GIF verify/commit failed: {rep}")
            return rep

    def send_telemetry(self, payload: dict[str, Any]) -> None:
        with self._lock:
            if not self._ser.is_open:
                raise OSError("Serial port is not open")
            self._ser.write_frame(encode_frame(payload))
            for line in self._ser.read_lines():
                hb = parse_framed_reply(line, "@K1R")
                if hb:
                    self.last_heartbeat = hb


def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Knomi-USB GIF Pack & Config CLI (over USB-C)")
    sub = parser.add_subparsers(dest="cmd", required=True)

    sub.add_parser("ports", help="List available serial ports")

    p_list = sub.add_parser("list", help="List installed GIFs and storage info on KNOMI")
    p_list.add_argument("--port", default="COM7")

    p_push = sub.add_parser("push", help="Upload a .gif or stock gif_*.c file to a KNOMI slot")
    p_push.add_argument("slot", help="Target slot name (e.g. standby, homing, probing, qgling, printed)")
    p_push.add_argument("file", help="Path to .gif or stock gif_*.c file")
    p_push.add_argument("--port", default="COM7")

    p_sync = sub.add_parser("sync", help="Upload all .gif / gif_*.c files from a folder")
    p_sync.add_argument("folder", help="Folder containing KNOMI .gif or gif_*.c files")
    p_sync.add_argument("--port", default="COM7")

    p_del = sub.add_parser("delete", help="Delete an installed GIF slot")
    p_del.add_argument("slot")
    p_del.add_argument("--port", default="COM7")

    p_fetch = sub.add_parser("fetch-stock", help="Download & extract official stock BTT KNOMI GIFs")
    p_fetch.add_argument("out_dir", help="Destination folder for extracted .gif files")
    p_fetch.add_argument("--slots", nargs="*", default=None, help="Optional subset of stock slots")

    p_cg = sub.add_parser("config-get", help="Read current persisted device config")
    p_cg.add_argument("--port", default="COM7")

    p_cs = sub.add_parser("config-set", help="Update device config (persisted to flash)")
    p_cs.add_argument("--port", default="COM7")
    p_cs.add_argument("--accent", default=None, help="Hex accent color (e.g. #C02F30)")
    p_cs.add_argument("--value", default=None, help="Hex value color (e.g. #FFD164)")
    p_cs.add_argument("--bed", default=None, help="Hex bed color (e.g. #38BDF8)")
    p_cs.add_argument("--bg", default=None, help="Hex background color (e.g. #000000)")
    p_cs.add_argument("--brightness", type=int, default=None)
    p_cs.add_argument("--stale-brightness", type=int, default=None)
    p_cs.add_argument("--rotation", type=int, choices=[0, 1, 2, 3], default=None)
    p_cs.add_argument("--default-page", type=int, choices=[0, 1, 2], default=None)
    p_cs.add_argument("--use-gifs", choices=["true", "false"], default=None)
    p_cs.add_argument("--print-gif", choices=["true", "false"], default=None)

    p_cr = sub.add_parser("config-reset", help="Reset device config to stock KNOMI defaults")
    p_cr.add_argument("--port", default="COM7")

    args = parser.parse_args(argv)

    if args.cmd == "ports":
        for p in list_serial_ports():
            tag = " [KNOMI/CH340]" if p["is_knomi"] else ""
            print(f"{p['device']:10s} {p['vid_pid']:10s} {p['description']}{tag}")
        return 0

    if args.cmd == "fetch-stock":
        out = pathlib.Path(args.out_dir)
        out.mkdir(parents=True, exist_ok=True)
        slots = args.slots or list(STOCK_GIF_FILES.keys())
        for slot in slots:
            raw = fetch_stock_gif(slot)
            dst = out / f"{slot}.gif"
            dst.write_bytes(raw)
            print(f"Extracted {slot}.gif ({len(raw):,} bytes) -> {dst}")
        return 0

    with KnomiUsbClient(args.port) as cli:
        if args.cmd == "list":
            print(json.dumps(cli.list_gifs(), indent=2))
            return 0
        if args.cmd == "delete":
            print(json.dumps(cli.delete_gif(args.slot), indent=2))
            return 0
        if args.cmd == "push":
            path = pathlib.Path(args.file)
            raw = extract_gif_bytes(path.read_bytes(), path.name)
            t0 = time.monotonic()

            def _prog(done: int, total: int) -> None:
                pct = (done * 100) // max(total, 1)
                sys.stdout.write(f"\rUploading {args.slot}.gif: {done:,}/{total:,} bytes ({pct}%)")
                sys.stdout.flush()

            rep = cli.upload_gif(args.slot, raw, progress_cb=_prog)
            dt = time.monotonic() - t0
            print(f"\nInstalled {rep['n']}.gif ({rep['s']:,} B, CRC {rep['crc']}) in {dt:.1f}s")
            return 0
        if args.cmd == "sync":
            folder = pathlib.Path(args.folder)
            files = sorted(list(folder.glob("*.gif")) + list(folder.glob("*.c")))
            if not files:
                print(f"No .gif or gif_*.c files found in {folder}")
                return 1
            for f in files:
                slot = normalize_slot_name(f.name)
                try:
                    raw = extract_gif_bytes(f.read_bytes(), f.name)
                except ValueError as exc:
                    print(f"Skipping {f.name}: {exc}")
                    continue
                t0 = time.monotonic()
                rep = cli.upload_gif(slot, raw)
                print(f"Installed {f.name} -> {rep['n']}.gif ({rep['s']:,} B) in {time.monotonic() - t0:.1f}s")
            return 0
        if args.cmd == "config-get":
            print(json.dumps(cli.get_config(), indent=2))
            return 0
        if args.cmd == "config-reset":
            print(json.dumps(cli.reset_config(), indent=2))
            return 0
        if args.cmd == "config-set":
            fields: dict[str, Any] = {}
            if args.accent:
                fields["accent"] = args.accent
            if args.value:
                fields["value"] = args.value
            if args.bed:
                fields["bed"] = args.bed
            if args.bg:
                fields["bg"] = args.bg
            if args.brightness is not None:
                fields["brightness"] = args.brightness
            if args.stale_brightness is not None:
                fields["stale_brightness"] = args.stale_brightness
            if args.rotation is not None:
                fields["rotation"] = args.rotation
            if args.default_page is not None:
                fields["default_page"] = args.default_page
            if args.use_gifs is not None:
                fields["use_gifs"] = args.use_gifs == "true"
            if args.print_gif is not None:
                fields["print_gif"] = args.print_gif == "true"
            print(json.dumps(cli.set_config(**fields), indent=2))
            return 0
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
