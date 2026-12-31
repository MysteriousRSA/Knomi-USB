#!/usr/bin/env python3
"""USB-C GIF Pack & Configuration CLI + Client Library for Knomi-USB.

Supports:
- Standard 240x240 `.gif` files AND LVGL `.c` GIF byte-array files
- Live USB-C upload (`@K1G`), delete, and listing with per-chunk + full-file CRC-16
- Persistent device configuration (`@K1C`): theme colors, brightness, rotation, GIF toggles
"""

from __future__ import annotations

import argparse
import base64
import importlib.util
import io
import json
import logging
import os
import pathlib
import re
import struct
import subprocess
import sys
import tempfile
import threading
import time
from typing import Any, Callable, Optional

HAS_PIL = importlib.util.find_spec("PIL") is not None
LOG = logging.getLogger("knomi_gifs")
HAS_PYSERIAL = importlib.util.find_spec("serial") is not None

from knomi_usb_bridge import (
    NonResettingSerial,
    crc16_ccitt,
    encode_frame,
    encode_prefixed_frame,
    parse_prefixed_reply,
)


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


def encode_cmd_frame(prefix: str, payload: dict[str, Any]) -> bytes:
    return encode_prefixed_frame(prefix, payload)


def parse_framed_reply(line: str, expected_prefix: str) -> Optional[dict[str, Any]]:
    return parse_prefixed_reply(line, expected_prefix)


def normalize_slot_name(filename_or_slot: str) -> str:
    stem = pathlib.Path(filename_or_slot).stem.lower().strip()
    stem = re.sub(r"[^a-z0-9_]+", "_", stem).strip("_")
    if stem in SLOT_ALIASES:
        return SLOT_ALIASES[stem]
    if stem.startswith("gif_") and len(stem) > 4:
        stripped = stem[4:]
        return SLOT_ALIASES.get(stripped, stripped)
    return stem[:20]


def inspect_gif_header(raw: bytes) -> dict[str, Any]:
    if len(raw) < 13 or raw[:4] != b"GIF8":
        raise ValueError("Not a valid GIF file")
    version = raw[:6].decode("ascii", errors="replace")
    width, height, packed = struct.unpack("<HHB", raw[6:11])
    has_gct = bool(packed & 0x80)
    return {"version": version, "width": width, "height": height, "has_gct": has_gct}


def normalize_gif_for_lvgl(
    raw: bytes,
    max_dim: int = 240,
    bg_hex: str = "#000000",
) -> tuple[bytes, str]:
    """Ensure a GIF is 100% compatible with LVGL's gifdec (GIF89a + Global Color Table + <=240x240).

    Returns (normalized_bytes, note_string). Passes already-compatible <=240x240 GIF89a+GCT untouched.
    """
    info = inspect_gif_header(raw)
    w, h = info["width"], info["height"]
    needs_fix = (info["version"] != "GIF89a") or (not info["has_gct"]) or (w > max_dim) or (h > max_dim)
    if not needs_fix:
        return raw, ""

    reasons = []
    if info["version"] != "GIF89a":
        reasons.append(info["version"])
    if not info["has_gct"]:
        reasons.append("no global color table")
    if w > max_dim or h > max_dim:
        reasons.append(f"{w}x{h}")

    if not HAS_PIL:
        raise ValueError(
            f"GIF is incompatible with display ({', '.join(reasons)}); install python3-pil on host for auto-conversion."
        )

    from PIL import Image, ImageSequence  # type: ignore

    # Parse background color for clean alpha compositing
    bg_clean = bg_hex.lstrip("#")
    if len(bg_clean) == 6:
        bg_rgb = (int(bg_clean[0:2], 16), int(bg_clean[2:4], 16), int(bg_clean[4:6], 16))
    else:
        bg_rgb = (0, 0, 0)

    im = Image.open(io.BytesIO(raw))
    scale = min(1.0, max_dim / max(w, h, 1))
    tw = max(1, int(round(w * scale)))
    th = max(1, int(round(h * scale)))

    rgba_frames: list[Any] = []
    durations: list[int] = []
    loop = int(im.info.get("loop", 0))

    resample = getattr(Image, "Resampling", Image).LANCZOS
    for frame in ImageSequence.Iterator(im):
        dur = int(frame.info.get("duration", im.info.get("duration", 80)))
        durations.append(max(20, dur))
        fr = frame.convert("RGBA")
        # Composite onto solid background so disposal/alpha artifacts never leave trails
        canvas = Image.new("RGBA", fr.size, (*bg_rgb, 255))
        canvas.alpha_composite(fr)
        rgb = canvas.convert("RGB")
        if (tw, th) != rgb.size:
            rgb = rgb.resize((tw, th), resample)
        rgba_frames.append(rgb)

    if not rgba_frames:
        raise ValueError("GIF contains zero decodable frames")

    # Build a single shared 256-color Global Color Table across sampled frames
    sample_count = min(len(rgba_frames), 8)
    step = max(1, len(rgba_frames) // sample_count)
    samples = rgba_frames[::step][:sample_count]
    strip = Image.new("RGB", (tw * len(samples), th))
    for i, s in enumerate(samples):
        strip.paste(s, (i * tw, 0))
    pal_img = strip.quantize(colors=255, method=Image.Quantize.MEDIANCUT if hasattr(Image, "Quantize") else 0)
    dither = getattr(Image, "Dither", Image).NONE

    p_frames = [f.quantize(palette=pal_img, dither=dither) for f in rgba_frames]

    buf = io.BytesIO()
    p_frames[0].save(
        buf,
        format="GIF",
        save_all=True,
        append_images=p_frames[1:],
        duration=durations,
        loop=loop,
        optimize=True,
        disposal=1,
    )
    out = buf.getvalue()

    # Verify Pillow emitted a Global Color Table (packed byte bit 7)
    out_info = inspect_gif_header(out)
    if not out_info["has_gct"] or out_info["version"] != "GIF89a":
        raise ValueError("Auto-converted GIF still lacks GIF89a Global Color Table")

    note = f"Auto-converted ({', '.join(reasons)}, {len(raw)/1024:.0f} KB -> {tw}x{th} GIF89a+GCT, {len(out)/1024:.0f} KB)"
    LOG.info("%s", note)
    return out, note


def normalize_gif_for_lvgl_isolated(
    raw: bytes,
    max_dim: int = 240,
    bg_hex: str = "#000000",
) -> tuple[bytes, str]:
    """Normalize GIFs in a short-lived subprocess so Pillow's ~10 MB codecs never stay resident in the daemon."""
    info = inspect_gif_header(raw)
    needs_fix = (
        (info["version"] != "GIF89a")
        or (not info["has_gct"])
        or (info["width"] > max_dim)
        or (info["height"] > max_dim)
    )
    if not needs_fix:
        return raw, ""

    if not HAS_PIL:
        return normalize_gif_for_lvgl(raw, max_dim=max_dim, bg_hex=bg_hex)

    in_path: Optional[str] = None
    out_path: Optional[str] = None
    try:
        fd_in, in_path = tempfile.mkstemp(prefix="knomi_gif_in_", suffix=".gif")
        with os.fdopen(fd_in, "wb") as f:
            f.write(raw)
        fd_out, out_path = tempfile.mkstemp(prefix="knomi_gif_out_", suffix=".gif")
        os.close(fd_out)

        host_dir = str(pathlib.Path(__file__).resolve().parent)
        script = (
            "import pathlib, sys\n"
            f"sys.path.insert(0, {host_dir!r})\n"
            "from knomi_gifs import normalize_gif_for_lvgl\n"
            "raw = pathlib.Path(sys.argv[1]).read_bytes()\n"
            "out, note = normalize_gif_for_lvgl(raw, max_dim=int(sys.argv[3]), bg_hex=sys.argv[4])\n"
            "pathlib.Path(sys.argv[2]).write_bytes(out)\n"
            "print(note, end='')\n"
        )
        proc = subprocess.run(
            [sys.executable, "-c", script, in_path, out_path, str(max_dim), bg_hex],
            capture_output=True,
            text=True,
            timeout=60,
        )
        if proc.returncode != 0:
            detail = (proc.stderr or proc.stdout or f"exit {proc.returncode}").strip().splitlines()[-1]
            raise ValueError(f"GIF conversion failed: {detail}")
        out_bytes = pathlib.Path(out_path).read_bytes()
        note = proc.stdout.strip()
        if note:
            LOG.info("%s", note)
        return out_bytes, note
    finally:
        for p in (in_path, out_path):
            if p and os.path.exists(p):
                try:
                    os.unlink(p)
                except OSError:
                    pass


def extract_gif_bytes(data: bytes, filename: str = "") -> bytes:
    """Accepts raw `.gif` bytes OR an LVGL `.c` GIF hex array."""
    if data[:4] == b"GIF8":
        return data

    text = data.decode("utf-8", errors="ignore")
    m = re.search(r"\{([^{}]*0x47\s*,\s*0x49\s*,\s*0x46[^{}]*)\}", text, re.IGNORECASE | re.DOTALL)
    if m:
        hex_vals = re.findall(r"0x([0-9a-fA-F]{2})", m.group(1))
        raw = bytes(int(h, 16) for h in hex_vals)
        if raw[:4] == b"GIF8":
            return raw

    raise ValueError(f"Unsupported GIF file (missing GIF87a/GIF89a header or LVGL C array): {filename or '<buffer>'}")


def list_serial_ports() -> list[dict[str, Any]]:
    ports: list[dict[str, Any]] = []
    if HAS_PYSERIAL:
        from serial.tools import list_ports  # type: ignore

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
    ports.sort(key=lambda x: (not x["is_knomi"], x["device"]))
    return ports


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
            time.sleep(0.05)
            for line in self._ser.read_lines():
                hb = parse_framed_reply(line, "@K1R")
                if hb:
                    self.last_heartbeat = hb

    def close(self) -> None:
        with self._lock:
            self._ser.close()

    def __enter__(self) -> "KnomiUsbClient":
        self.open()
        return self

    def __exit__(self, *exc: Any) -> None:
        self.close()

    def _chunk_size(self) -> int:
        fw = str((self.last_heartbeat or {}).get("fw") or "")
        try:
            parts = tuple(int(x) for x in fw.split(".")[:2])
            if parts >= (0, 4):
                return 512
        except ValueError:
            pass
        return 240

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
                    self._ser.wait_readable(0.005)
                last_err = f"Timed out waiting for {reply_prefix} (attempt {attempt + 1})"
        raise TimeoutError(last_err)

    def get_config(self) -> dict[str, Any]:
        return self._transact("@K1C", "@K1CR", {"op": "get"})

    def set_config(self, **fields: Any) -> dict[str, Any]:
        return self._transact("@K1C", "@K1CR", {"op": "set", **fields})

    def reset_config(self) -> dict[str, Any]:
        return self._transact("@K1C", "@K1CR", {"op": "reset"})

    def reboot_device(self) -> dict[str, Any]:
        try:
            rep = self._transact("@K1C", "@K1CR", {"op": "reboot"}, timeout=2.0, retries=0)
            self.last_heartbeat = None
            return {"ok": 1, "method": "soft", "reply": rep}
        except Exception:
            return self.hard_reset_device()

    def hard_reset_device(self) -> dict[str, Any]:
        with self._lock:
            self._ser.pulse_hardware_reset(0.12)
            self.last_heartbeat = None
        return {"ok": 1, "method": "hard_rts"}

    def factory_reset_device(self) -> dict[str, Any]:
        rep = self._transact("@K1C", "@K1CR", {"op": "factory_reset"}, timeout=5.0, retries=0)
        self.last_heartbeat = None
        return {"ok": 1, "method": "factory_reset", "reply": rep}

    def list_gifs(self) -> dict[str, Any]:
        return self._transact("@K1G", "@K1GR", {"op": "list"})

    def delete_gif(self, slot: str) -> dict[str, Any]:
        return self._transact("@K1G", "@K1GR", {"op": "del", "n": normalize_slot_name(slot)})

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
        chunk_sz = self._chunk_size()

        with self._lock:
            rep = self._transact("@K1G", "@K1GR", {"op": "put", "n": slot, "s": total}, timeout=4.0)
            if not rep.get("ok"):
                raise RuntimeError(f"Device rejected GIF upload start: {rep}")

            sent = 0
            idx = 0
            while sent < total:
                chunk = gif_bytes[sent : sent + chunk_sz]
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

    p_push = sub.add_parser("push", help="Upload a .gif or LVGL .c GIF array to a slot")
    p_push.add_argument("slot", help="Target slot name (e.g. standby, homing, probing, qgling, printed)")
    p_push.add_argument("file", help="Path to .gif or LVGL .c file")
    p_push.add_argument("--port", default="COM7")

    p_sync = sub.add_parser("sync", help="Upload all .gif / .c GIF files from a folder")
    p_sync.add_argument("folder", help="Folder containing .gif or LVGL .c files")
    p_sync.add_argument("--port", default="COM7")

    p_del = sub.add_parser("delete", help="Delete an installed GIF slot")
    p_del.add_argument("slot")
    p_del.add_argument("--port", default="COM7")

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
    p_cs.add_argument("--rotation", type=int, choices=range(8), default=None,
                      help="Rotation ID. 0–3 select 0°, 90°, 180°, 270°; 4–7 add 45° to each.")
    p_cs.add_argument("--default-page", type=int, choices=[0, 1, 2], default=None)
    p_cs.add_argument("--use-gifs", choices=["true", "false"], default=None)
    p_cs.add_argument("--print-gif", choices=["true", "false"], default=None)
    p_cs.add_argument("--gif-temps", choices=["true", "false"], default=None)

    p_cr = sub.add_parser("config-reset", help="Reset device config to defaults")
    p_cr.add_argument("--port", default="COM7")

    p_rb = sub.add_parser("reboot", help="Soft reboot display (falls back to hardware RTS reset)")
    p_rb.add_argument("--port", default="COM7")

    p_hr = sub.add_parser("hard-reset", help="Hardware CHIP_PU reset via CH340K RTS pulse")
    p_hr.add_argument("--port", default="COM7")

    args = parser.parse_args(argv)

    if args.cmd == "ports":
        for p in list_serial_ports():
            tag = " [CH340]" if p["is_knomi"] else ""
            print(f"{p['device']:10s} {p['vid_pid']:10s} {p['description']}{tag}")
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
            raw, note = normalize_gif_for_lvgl(raw)
            if note:
                print(note)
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
                print(f"No .gif or .c GIF files found in {folder}")
                return 1
            for f in files:
                slot = normalize_slot_name(f.name)
                try:
                    raw = extract_gif_bytes(f.read_bytes(), f.name)
                    raw, note = normalize_gif_for_lvgl(raw)
                    if note:
                        print(f"{f.name}: {note}")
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
        if args.cmd == "reboot":
            print(json.dumps(cli.reboot_device(), indent=2))
            return 0
        if args.cmd == "hard-reset":
            print(json.dumps(cli.hard_reset_device(), indent=2))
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
            if args.gif_temps is not None:
                fields["gif_temps"] = args.gif_temps == "true"
            print(json.dumps(cli.set_config(**fields), indent=2))
            return 0
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
