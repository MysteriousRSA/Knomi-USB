#!/usr/bin/env python3
"""Knomi-USB Config Studio — Browser-based USB-C UI with interactive 240x240 display simulator
and persistent Save/Share Presets.

Works in TWO modes:
1. Embedded inside `knomi_usb_bridge.py --web-port 6969` on the Linux Klipper host
   (shares the live serial port seamlessly with zero contention & live Klipper telemetry).
2. Standalone (`python knomi_studio.py --port 6969`) on Windows/Linux for bench setup.
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import json
import logging
import pathlib
import re
import threading
import urllib.parse
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any, Optional

from knomi_gifs import (
    CANONICAL_SLOTS,
    KnomiUsbClient,
    extract_gif_bytes,
    list_serial_ports,
    normalize_gif_for_lvgl_isolated,
    normalize_slot_name,
)

LOG = logging.getLogger("knomi_studio")

DEFAULT_GIFS_DIR = pathlib.Path(__file__).resolve().parent / "default_gifs"
GIF_PACKS_DIR = pathlib.Path(__file__).resolve().parent / "gif_packs"


def _describe_pack(pack_id: str, name: str, description: str, directory: pathlib.Path, is_default: bool) -> dict[str, Any]:
    gifs = sorted(directory.glob("*.gif")) if directory.is_dir() else []
    slots = [g.stem for g in gifs]
    total_kb = round(sum(g.stat().st_size for g in gifs) / 1024.0, 1)
    preview_slot = "standby" if "standby" in slots else (slots[0] if slots else "")
    return {
        "id": pack_id,
        "name": name,
        "description": description,
        "is_default": is_default,
        "count": len(gifs),
        "total_kb": total_kb,
        "slots": slots,
        "preview_slot": preview_slot,
    }


def discover_gif_packs() -> list[dict[str, Any]]:
    """Return built-in default GIF pack first, followed by any optional packs under host/gif_packs/."""
    packs: list[dict[str, Any]] = [
        _describe_pack(
            "default",
            "Stealth Visor (Default)",
            "Lightweight procedural Stealth Visor icons matching the AB-1 UI.",
            DEFAULT_GIFS_DIR,
            True,
        )
    ]
    if GIF_PACKS_DIR.is_dir():
        for sub in sorted(GIF_PACKS_DIR.iterdir()):
            if not sub.is_dir() or sub.name.startswith("."):
                continue
            if not list(sub.glob("*.gif")):
                continue
            meta_file = sub / "pack.json"
            name = sub.name.replace("-", " ").replace("_", " ").title()
            desc = ""
            if meta_file.is_file():
                try:
                    meta = json.loads(meta_file.read_text(encoding="utf-8"))
                    if isinstance(meta, dict):
                        name = str(meta.get("name") or name)
                        desc = str(meta.get("description") or "")
                except Exception:
                    pass
            packs.append(_describe_pack(sub.name, name, desc, sub, False))
    return packs


def resolve_gif_pack(pack_id: str) -> tuple[pathlib.Path, dict[str, Any]]:
    pid = str(pack_id or "").strip()
    if not pid or "/" in pid or "\\" in pid or ".." in pid:
        raise ValueError(f"Invalid GIF pack id: {pack_id!r}")
    for p in discover_gif_packs():
        if p["id"] == pid:
            directory = DEFAULT_GIFS_DIR if pid == "default" else (GIF_PACKS_DIR / pid)
            return directory, p
    raise ValueError(f"Unknown GIF pack: {pid}")
PRESET_SCHEMA = "knomi-usb-preset-v1"
PRESET_KEYS = (
    "accent",
    "value",
    "bed",
    "bg",
    "brightness",
    "stale_brightness",
    "rotation",
    "rotation_deg",
    "default_page",
    "use_gifs",
    "gif_temps",
    "print_gif",
    "sleep_min",
    "sleep_brightness",
    "complete_sec",
)

BUILTIN_PRESETS: list[dict[str, Any]] = [
    {
        "id": "stealth-ring",
        "name": "Stealth Ring",
        "builtin": True,
        "config": {
            "accent": "#FB0E2A",
            "value": "#F8FAFC",
            "bed": "#2563EB",
            "bg": "#000000",
            "brightness": 16,
            "stale_brightness": 10,
            "rotation": 0,
            "default_page": 0,
            "use_gifs": True,
            "gif_temps": True,
            "print_gif": False,
        },
    },
    {
        "id": "classic-crimson",
        "name": "Classic Crimson",
        "builtin": True,
        "config": {
            "accent": "#C02F30",
            "value": "#FFD164",
            "bed": "#38BDF8",
            "bg": "#000000",
            "brightness": 16,
            "stale_brightness": 10,
            "rotation": 0,
            "default_page": 0,
            "use_gifs": True,
            "gif_temps": True,
            "print_gif": False,
        },
    },
    {
        "id": "ruby-stealth",
        "name": "Ruby Stealth",
        "builtin": True,
        "config": {
            "accent": "#E11D48",
            "value": "#F8FAFC",
            "bed": "#38BDF8",
            "bg": "#000000",
            "brightness": 14,
            "stale_brightness": 6,
            "rotation": 0,
            "default_page": 0,
            "use_gifs": True,
            "gif_temps": True,
            "print_gif": False,
        },
    },
    {
        "id": "cyber-cyan",
        "name": "Cyber Cyan",
        "builtin": True,
        "config": {
            "accent": "#06B6D4",
            "value": "#FDE047",
            "bed": "#818CF8",
            "bg": "#000000",
            "brightness": 16,
            "stale_brightness": 10,
            "rotation": 0,
            "default_page": 0,
            "use_gifs": True,
            "gif_temps": True,
            "print_gif": False,
        },
    },
    {
        "id": "matrix-green",
        "name": "Matrix",
        "builtin": True,
        "config": {
            "accent": "#22C55E",
            "value": "#BBF7D0",
            "bed": "#38BDF8",
            "bg": "#000000",
            "brightness": 15,
            "stale_brightness": 8,
            "rotation": 0,
            "default_page": 0,
            "use_gifs": True,
            "gif_temps": True,
            "print_gif": False,
        },
    },
    {
        "id": "amber-night",
        "name": "Amber Night",
        "builtin": True,
        "config": {
            "accent": "#F59E0B",
            "value": "#FEF08A",
            "bed": "#FB7185",
            "bg": "#000000",
            "brightness": 8,
            "stale_brightness": 4,
            "rotation": 0,
            "default_page": 0,
            "use_gifs": True,
            "gif_temps": True,
            "print_gif": False,
        },
    },
    {
        "id": "light-ceramic",
        "name": "Light Ceramic",
        "builtin": True,
        "config": {
            "accent": "#C02F30",
            "value": "#B45309",
            "bed": "#0284C7",
            "bg": "#FFFFFF",
            "brightness": 16,
            "stale_brightness": 10,
            "rotation": 0,
            "default_page": 0,
            "use_gifs": True,
            "gif_temps": True,
            "print_gif": False,
            "sleep_min": 0,
        },
    },
    {
        "id": "ultraviolet",
        "name": "Ultraviolet",
        "builtin": True,
        "config": {
            "accent": "#A855F7",
            "value": "#F0ABFC",
            "bed": "#38BDF8",
            "bg": "#000000",
            "brightness": 16,
            "stale_brightness": 10,
            "rotation": 0,
            "default_page": 0,
            "use_gifs": True,
            "gif_temps": True,
            "print_gif": False,
        },
    },
]

PREVIEW_PRESETS: dict[str, dict[str, Any]] = {
    "standby": {"st": "standby", "ks": "ready", "nt": 32.0, "ntg": 0.0, "bt": 29.0, "btg": 0.0, "pr": 0.0, "v": 0.0, "ev": 0.0, "a": 12000, "fu": 0.0},
    "homing": {"st": "standby", "ks": "ready", "act": "homing", "nt": 45.0, "ntg": 0.0, "bt": 40.0, "btg": 0.0, "pr": 0.0, "v": 100.0, "ev": 0.0, "a": 8000, "fu": 0.0},
    "probing": {"st": "standby", "ks": "ready", "act": "probing", "nt": 150.0, "ntg": 150.0, "bt": 60.0, "btg": 60.0, "pr": 0.0, "v": 50.0, "ev": 0.0, "a": 8000, "fu": 0.0},
    "qgling": {"st": "standby", "ks": "ready", "act": "qgling", "nt": 150.0, "ntg": 150.0, "bt": 60.0, "btg": 60.0, "pr": 0.0, "v": 80.0, "ev": 0.0, "a": 8000, "fu": 0.0},
    "heating_nozzle": {"st": "standby", "ks": "ready", "act": "heating_nozzle", "nt": 168.0, "ntg": 220.0, "bt": 60.0, "btg": 60.0, "pr": 0.0, "v": 0.0, "ev": 0.0, "a": 12000, "fu": 0.0},
    "heating_bed": {"st": "standby", "ks": "ready", "act": "heating_bed", "nt": 42.0, "ntg": 0.0, "bt": 48.0, "btg": 80.0, "pr": 0.0, "v": 0.0, "ev": 0.0, "a": 12000, "fu": 0.0},
    "printing": {"st": "printing", "ks": "ready", "nt": 220.2, "ntg": 220.0, "bt": 60.0, "btg": 60.0, "ct": 42.1, "ctg": 45.0, "pr": 0.62, "fn": "stealthburner", "et": 3720, "rem": 2280, "ly": 84, "lt": 140, "fan": 80, "v": 235.0, "ev": 14.2, "a": 15000, "fu": 4820.0},
    "paused": {"st": "paused", "ks": "ready", "nt": 215.0, "ntg": 220.0, "bt": 60.0, "btg": 60.0, "ct": 41.5, "ctg": 45.0, "pr": 0.62, "fn": "stealthburner", "et": 3720, "rem": 2280, "ly": 84, "lt": 140, "fan": 50, "v": 0.0, "ev": 0.0, "a": 15000, "fu": 4820.0},
    "complete": {"st": "complete", "ks": "ready", "nt": 180.0, "ntg": 0.0, "bt": 52.0, "btg": 0.0, "pr": 1.0, "v": 0.0, "ev": 0.0, "a": 12000, "fu": 7850.0},
    "error": {"st": "error", "ks": "shutdown", "nt": 35.0, "ntg": 0.0, "bt": 30.0, "btg": 0.0, "pr": 0.0, "v": 0.0, "ev": 0.0, "a": 0, "fu": 0.0},
}


def sanitize_preset_config(raw: dict[str, Any]) -> dict[str, Any]:
    """Extract and validate known config fields for a portable preset."""
    out: dict[str, Any] = {}
    for color_key, alias_key in (("accent", "primary"), ("bed", "secondary"), ("value", None), ("bg", None)):
        raw_val = raw.get(color_key)
        if (raw_val is None or str(raw_val).strip() == "") and alias_key:
            raw_val = raw.get(alias_key)
        val = str(raw_val or "").strip()
        if re.fullmatch(r"#?[0-9a-fA-F]{6}", val):
            out[color_key] = ("#" + val.lstrip("#")).upper()
    if "brightness" in raw:
        out["brightness"] = max(1, min(16, int(raw["brightness"])))
    if "stale_brightness" in raw:
        out["stale_brightness"] = max(1, min(16, int(raw["stale_brightness"])))
    if "rotation" in raw:
        out["rotation"] = max(0, int(raw["rotation"])) % 8
    if "rotation_deg" in raw:
        out["rotation_deg"] = int(raw["rotation_deg"]) % 360
    if "default_page" in raw:
        out["default_page"] = max(0, min(5, int(raw["default_page"])))
    if "sleep_min" in raw:
        out["sleep_min"] = max(0, min(120, int(raw["sleep_min"])))
    if "sleep_brightness" in raw:
        out["sleep_brightness"] = max(0, min(15, int(raw["sleep_brightness"])))
    if "complete_sec" in raw:
        out["complete_sec"] = max(0, min(7200, int(raw["complete_sec"])))
    for bool_key in ("use_gifs", "gif_temps", "print_gif"):
        if bool_key in raw:
            out[bool_key] = bool(raw[bool_key])
    if isinstance(raw.get("presets"), dict):
        pr_in = raw["presets"]
        pr_out: dict[str, list[int]] = {}
        for mat in ("pla", "petg", "abs"):
            pair = pr_in.get(mat)
            if isinstance(pair, (list, tuple)) and len(pair) >= 2:
                noz = max(0, min(320, int(pair[0])))
                bed = max(0, min(130, int(pair[1])))
                pr_out[mat] = [noz, bed]
        if pr_out:
            out["presets"] = pr_out
    if not out:
        raise ValueError("Preset contains no valid display settings")
    return out


def encode_share_code(name: str, config: dict[str, Any]) -> str:
    """Encode a preset into a compact copyable `KNOMI1:<base64url>` share code."""
    doc = {"schema": PRESET_SCHEMA, "name": name[:40], "config": sanitize_preset_config(config)}
    raw = json.dumps(doc, separators=(",", ":"), ensure_ascii=True).encode("utf-8")
    b64 = base64.urlsafe_b64encode(raw).decode("ascii").rstrip("=")
    return f"KNOMI1:{b64}"


def decode_share_payload(text_or_obj: Any) -> dict[str, Any]:
    """Decode either a `KNOMI1:<base64url>` share code or a JSON preset object."""
    if isinstance(text_or_obj, str):
        s = text_or_obj.strip()
        # Accept full share URL containing ?preset=KNOMI1:...
        if "preset=" in s:
            parsed = urllib.parse.urlparse(s)
            qs = urllib.parse.parse_qs(parsed.query)
            if qs.get("preset"):
                s = qs["preset"][0].strip()
        if s.upper().startswith("KNOMI1:"):
            b64 = s[7:].strip()
            pad = "=" * ((4 - len(b64) % 4) % 4)
            raw = base64.urlsafe_b64decode(b64 + pad)
            obj = json.loads(raw.decode("utf-8"))
        else:
            obj = json.loads(s)
    elif isinstance(text_or_obj, dict):
        obj = text_or_obj
    else:
        raise ValueError("Invalid preset payload")

    if not isinstance(obj, dict):
        raise ValueError("Preset must be a JSON object")

    name = str(obj.get("name") or "Imported Preset").strip()[:40] or "Imported Preset"
    cfg_src = obj.get("config") if isinstance(obj.get("config"), dict) else obj
    cfg = sanitize_preset_config(cfg_src)
    return {"schema": PRESET_SCHEMA, "name": name, "config": cfg}


class PresetStore:
    """Thread-safe JSON file store for user-saved presets on the host."""

    def __init__(self, path: Optional[pathlib.Path] = None) -> None:
        self.path = path or (pathlib.Path(__file__).resolve().parent / "presets.json")
        self._lock = threading.RLock()

    def _load_user(self) -> list[dict[str, Any]]:
        if not self.path.is_file():
            return []
        try:
            data = json.loads(self.path.read_text(encoding="utf-8"))
            if isinstance(data, list):
                return [p for p in data if isinstance(p, dict) and p.get("id") and p.get("name") and isinstance(p.get("config"), dict)]
        except Exception as exc:
            LOG.warning("Failed reading %s: %s", self.path, exc)
        return []

    def _save_user(self, items: list[dict[str, Any]]) -> None:
        self.path.parent.mkdir(parents=True, exist_ok=True)
        tmp = self.path.with_suffix(".tmp")
        tmp.write_text(json.dumps(items, indent=2) + "\n", encoding="utf-8")
        tmp.replace(self.path)

    def list_all(self) -> list[dict[str, Any]]:
        with self._lock:
            out: list[dict[str, Any]] = []
            for p in BUILTIN_PRESETS:
                item = dict(p)
                item["share_code"] = encode_share_code(item["name"], item["config"])
                out.append(item)
            for p in self._load_user():
                item = {
                    "id": str(p["id"]),
                    "name": str(p["name"])[:40],
                    "builtin": False,
                    "config": sanitize_preset_config(p["config"]),
                }
                item["share_code"] = encode_share_code(item["name"], item["config"])
                out.append(item)
            return out

    def save(self, name: str, config: dict[str, Any], preset_id: Optional[str] = None) -> dict[str, Any]:
        clean_name = name.strip()[:40]
        if not clean_name:
            raise ValueError("Preset name is required")
        clean_cfg = sanitize_preset_config(config)
        slug = re.sub(r"[^a-z0-9]+", "-", clean_name.lower()).strip("-") or "preset"
        pid = preset_id or f"user-{slug}"
        if any(b["id"] == pid for b in BUILTIN_PRESETS):
            pid = f"user-{slug}"

        with self._lock:
            items = self._load_user()
            entry = {"id": pid, "name": clean_name, "config": clean_cfg}
            replaced = False
            for idx, existing in enumerate(items):
                if existing.get("id") == pid or existing.get("name", "").lower() == clean_name.lower():
                    items[idx] = entry
                    replaced = True
                    break
            if not replaced:
                items.append(entry)
            self._save_user(items)
            return {**entry, "builtin": False, "share_code": encode_share_code(clean_name, clean_cfg)}

    def delete(self, preset_id: str) -> bool:
        if any(b["id"] == preset_id for b in BUILTIN_PRESETS):
            raise ValueError("Built-in presets cannot be deleted")
        with self._lock:
            items = self._load_user()
            new_items = [p for p in items if p.get("id") != preset_id]
            if len(new_items) == len(items):
                return False
            self._save_user(new_items)
            return True


class StandaloneBackend:
    """Direct USB-C backend when running `knomi_studio.py` standalone."""

    def __init__(self, preset_store: Optional[PresetStore] = None) -> None:
        self.embedded = False
        self.lock = threading.RLock()
        self.client: Optional[KnomiUsbClient] = None
        self.port: Optional[str] = None
        self.preview_seq = 0
        self.presets = preset_store or PresetStore()
        self._job_seq = 0
        self.upload_progress: dict[str, Any] = {
            "busy": False,
            "state": "idle",
            "job_id": 0,
            "slot": "",
            "done": 0,
            "total": 0,
            "kbps": 0.0,
            "message": "",
            "error": "",
        }

    def connect(self, port: str) -> dict[str, Any]:
        with self.lock:
            self.disconnect()
            cli = KnomiUsbClient(port)
            cli.open()
            try:
                cfg = cli.get_config()
                gifs = cli.list_gifs()
            except Exception:
                cli.close()
                raise
            self.client = cli
            self.port = port
            return {"connected": True, "port": port, "config": cfg, "gifs": gifs}

    def disconnect(self) -> None:
        with self.lock:
            if self.client is not None:
                self.client.close()
                self.client = None
                self.port = None

    def telemetry(self) -> dict[str, Any]:
        return {
            "embedded": False,
            "connected": bool(self.client and self.client.is_open),
            "port": self.port,
            "heartbeat": self.client.last_heartbeat if self.client else None,
            "upload": dict(self.upload_progress),
        }

    def snapshot(self, force: bool = False) -> dict[str, Any]:
        with self.lock:
            ports = list_serial_ports()
            base: dict[str, Any] = {
                "embedded": False,
                "connected": bool(self.client and self.client.is_open),
                "port": self.port if (self.client and self.client.is_open) else None,
                "ports": ports,
                "slots": list(CANONICAL_SLOTS),
                "presets": self.presets.list_all(),
                "packs": discover_gif_packs(),
                "upload": dict(self.upload_progress),
            }
            if self.client and self.client.is_open:
                base["config"] = self.client.get_config()
                base["gifs"] = self.client.list_gifs()
                base["heartbeat"] = self.client.last_heartbeat
            return base

    def _require(self) -> KnomiUsbClient:
        if self.client is None or not self.client.is_open:
            raise ValueError("Display is not connected")
        return self.client

    def set_config(self, body: dict[str, Any]) -> dict[str, Any]:
        with self.lock:
            return self._require().set_config(**body)

    def reset_config(self) -> dict[str, Any]:
        with self.lock:
            return self._require().reset_config()

    def reboot_device(self) -> dict[str, Any]:
        with self.lock:
            return self._require().reboot_device()

    def hard_reset_device(self) -> dict[str, Any]:
        with self.lock:
            return self._require().hard_reset_device()

    def factory_reset_device(self) -> dict[str, Any]:
        with self.lock:
            return self._require().factory_reset_device()

    def preview(self, preset: str) -> dict[str, Any]:
        with self.lock:
            cli = self._require()
            if preset not in PREVIEW_PRESETS:
                raise ValueError(f"Unknown preview preset: {preset}")
            self.preview_seq += 1
            payload = dict(PREVIEW_PRESETS[preset])
            payload["seq"] = self.preview_seq
            cli.send_telemetry(payload)
            return {"ok": 1, "preset": preset, "seq": self.preview_seq}

    def clear_preview(self) -> dict[str, Any]:
        return {"ok": 1}

    def start_upload_gif(self, slot: str, gif_bytes: bytes) -> dict[str, Any]:
        import time

        if self.upload_progress.get("busy"):
            raise RuntimeError("An upload or restore is already in progress.")
        self._job_seq += 1
        jid = self._job_seq
        total = len(gif_bytes)
        self.upload_progress = {
            "busy": True, "state": "running", "job_id": jid, "slot": slot,
            "done": 0, "total": total, "kbps": 0.0,
            "message": f"Starting upload of {slot}.gif...", "error": "",
        }

        def _worker() -> None:
            t0 = time.monotonic()

            def _cb(done: int, tot: int) -> None:
                dt = max(0.05, time.monotonic() - t0)
                kbps = round((done / 1024.0) / dt, 1)
                self.upload_progress = {
                    "busy": True, "state": "running", "job_id": jid, "slot": slot,
                    "done": done, "total": tot, "kbps": kbps,
                    "message": f"Uploading {slot}.gif ({done/1024:.1f} / {tot/1024:.1f} KB • {kbps} KB/s)",
                    "error": "",
                }

            try:
                with self.lock:
                    rep = self._require().upload_gif(slot, gif_bytes, progress_cb=_cb)
                self.upload_progress = {
                    "busy": False, "state": "done", "job_id": jid, "slot": slot,
                    "done": total, "total": total, "kbps": self.upload_progress.get("kbps", 0.0),
                    "message": f"Installed {rep['n']}.gif ({rep['s']/1024:.1f} KB, CRC {rep['crc']})",
                    "error": "",
                }
            except Exception as exc:
                self.upload_progress = {
                    "busy": False, "state": "error", "job_id": jid, "slot": slot,
                    "done": 0, "total": total, "kbps": 0.0,
                    "message": f"Upload failed: {exc}", "error": str(exc),
                }

        threading.Thread(target=_worker, daemon=True).start()
        return {"started": True, "job_id": jid, "slot": slot, "total": total}

    def start_restore_defaults(self) -> dict[str, Any]:
        if self.upload_progress.get("busy"):
            raise RuntimeError("An upload or restore is already in progress.")
        gif_files = sorted(DEFAULT_GIFS_DIR.glob("*.gif")) if DEFAULT_GIFS_DIR.is_dir() else []
        total = max(1, sum(f.stat().st_size for f in gif_files))
        self._job_seq += 1
        jid = self._job_seq
        self.upload_progress = {
            "busy": True, "state": "running", "job_id": jid, "slot": "defaults",
            "done": 0, "total": total, "kbps": 0.0,
            "message": "Restoring default settings & GIF pack...", "error": "",
        }

        def _worker() -> None:
            try:
                with self.lock:
                    cli = self._require()
                    cli.reset_config()
                    for idx, gf in enumerate(gif_files, start=1):
                        self.upload_progress["message"] = f"[{idx}/{len(gif_files)}] Installing {gf.name}..."
                        cli.upload_gif(gf.stem, gf.read_bytes())
                self.upload_progress = {
                    "busy": False, "state": "done", "job_id": jid, "slot": "defaults",
                    "done": total, "total": total, "kbps": 0.0,
                    "message": f"Restored default settings & {len(gif_files)} default GIFs!", "error": "",
                }
            except Exception as exc:
                self.upload_progress = {
                    "busy": False, "state": "error", "job_id": jid, "slot": "defaults",
                    "done": 0, "total": total, "kbps": 0.0,
                    "message": f"Restore failed: {exc}", "error": str(exc),
                }

        threading.Thread(target=_worker, daemon=True).start()
        return {"started": True, "job_id": jid, "files": [f.stem for f in gif_files], "total": total}

    def start_install_pack(self, pack_id: str) -> dict[str, Any]:
        if self.upload_progress.get("busy"):
            raise RuntimeError("An upload or restore is already in progress.")
        pack_dir, meta = resolve_gif_pack(pack_id)
        gif_files = sorted(pack_dir.glob("*.gif")) if pack_dir.is_dir() else []
        if not gif_files:
            raise ValueError(f"Pack '{meta['name']}' contains no .gif files")
        total = max(1, sum(f.stat().st_size for f in gif_files))
        self._job_seq += 1
        jid = self._job_seq
        self.upload_progress = {
            "busy": True, "state": "running", "job_id": jid, "slot": "pack",
            "done": 0, "total": total, "kbps": 0.0,
            "message": f"Installing '{meta['name']}'...", "error": "",
        }

        def _worker() -> None:
            try:
                with self.lock:
                    cli = self._require()
                    for idx, gf in enumerate(gif_files, start=1):
                        self.upload_progress["message"] = f"[{idx}/{len(gif_files)}] Installing {gf.name}..."
                        cli.upload_gif(gf.stem, gf.read_bytes())
                self.upload_progress = {
                    "busy": False, "state": "done", "job_id": jid, "slot": "pack",
                    "done": total, "total": total, "kbps": 0.0,
                    "message": f"Installed '{meta['name']}' ({len(gif_files)} GIFs)!", "error": "",
                }
            except Exception as exc:
                self.upload_progress = {
                    "busy": False, "state": "error", "job_id": jid, "slot": "pack",
                    "done": 0, "total": total, "kbps": 0.0,
                    "message": f"Pack install failed: {exc}", "error": str(exc),
                }

        threading.Thread(target=_worker, daemon=True).start()
        return {"started": True, "job_id": jid, "pack": meta["name"], "files": [f.stem for f in gif_files], "total": total}

    def delete_gif(self, slot: str) -> dict[str, Any]:
        with self.lock:
            return self._require().delete_gif(slot)


class EmbeddedBridgeBackend:
    """Adapter used when the Web UI runs inside `knomi_usb_bridge.py` on the Linux Klipper host."""

    def __init__(self, ctrl: Any, preset_store: Optional[PresetStore] = None) -> None:
        self.embedded = True
        self.ctrl = ctrl
        self.presets = preset_store or PresetStore()
        self._can_flash: Optional[bool] = None

    def connect(self, port: str) -> dict[str, Any]:
        return self.snapshot(force=True)

    def disconnect(self) -> None:
        return None

    def telemetry(self) -> dict[str, Any]:
        if self._can_flash is None:
            from knomi_usb_bridge import find_esptool_cmd

            self._can_flash = bool(find_esptool_cmd())

        ser = self.ctrl.ser
        printer = self.ctrl.moonraker.snapshot()
        return {
            "embedded": True,
            "has_hbb": getattr(self.ctrl, "hbb", None) is not None,
            "connected": bool(ser is not None and ser.is_open),
            "port": (ser.active_port if ser.is_open else ser.configured_port or ser.vid_pid) if ser else None,
            "heartbeat": self.ctrl.last_heartbeat,
            "upload": dict(self.ctrl.upload_progress),
            "control_enabled": bool(self.ctrl.control_enabled),
            "can_flash": self._can_flash,
            "flashing": bool(getattr(self.ctrl, "is_flashing", False)),
            "capabilities": self.ctrl.get_capabilities(printer),
            "klipper": {
                "connected": printer.connected,
                "app": printer.info.get("app", "Klipper"),
                "hostname": printer.info.get("hostname", ""),
                "version": printer.info.get("software_version", ""),
                "telemetry": self.ctrl.last_payload if printer.connected else None,
            },
            "moonraker": {
                "url": printer.settings.url,
                "has_api_key": bool(printer.settings.api_key),
                "error": printer.error,
            },
        }

    def hbb_state(self) -> dict[str, Any]:
        return self.ctrl.hbb.snapshot()

    def set_hbb(self, body: dict[str, Any]) -> dict[str, Any]:
        if not isinstance(body, dict):
            raise ValueError("Invalid HBB settings")
        return self.ctrl.hbb.save(body.get("bindings"))

    def set_moonraker(self, body: dict[str, Any]) -> dict[str, Any]:
        if not isinstance(body, dict) or ("api_key" in body and not isinstance(body["api_key"], str)):
            raise ValueError("Invalid Moonraker settings")
        printer = self.ctrl.moonraker.configure(body.get("url", ""), body.get("api_key"))
        return {"url": printer.settings.url, "has_api_key": bool(printer.settings.api_key)}

    def start_flash_firmware(self, fw_bytes: bytes, filename: str = "firmware.bin") -> dict[str, Any]:
        return self.ctrl.start_flash_firmware(fw_bytes, filename)

    def set_control_enabled(self, enabled: bool) -> dict[str, Any]:
        return self.ctrl.set_control_enabled(enabled)

    def execute_action(self, body: dict[str, Any]) -> dict[str, Any]:
        return self.ctrl.execute_action(body, notify_display=True)

    def snapshot(self, force: bool = False) -> dict[str, Any]:
        out = self.telemetry()
        out["ports"] = []
        out["slots"] = list(CANONICAL_SLOTS)
        out["presets"] = self.presets.list_all()
        out["packs"] = discover_gif_packs()
        if out["connected"]:
            try:
                out["config"] = self.ctrl.get_config(force=force)
                out["gifs"] = self.ctrl.list_gifs(force=force)
            except Exception as exc:
                out["device_error"] = str(exc)
        return out

    def set_config(self, body: dict[str, Any]) -> dict[str, Any]:
        return self.ctrl.set_config(**body)

    def reset_config(self) -> dict[str, Any]:
        return self.ctrl.reset_config()

    def reboot_device(self) -> dict[str, Any]:
        return self.ctrl.reboot_device()

    def hard_reset_device(self) -> dict[str, Any]:
        return self.ctrl.hard_reset_device()

    def factory_reset_device(self) -> dict[str, Any]:
        return self.ctrl.factory_reset_device()

    def preview(self, preset: str) -> dict[str, Any]:
        if preset not in PREVIEW_PRESETS:
            raise ValueError(f"Unknown preview preset: {preset}")
        self.ctrl.set_preview(PREVIEW_PRESETS[preset], duration=8.0)
        return {"ok": 1, "preset": preset, "duration": 8.0}

    def clear_preview(self) -> dict[str, Any]:
        self.ctrl.clear_preview()
        return {"ok": 1}

    def start_upload_gif(self, slot: str, gif_bytes: bytes) -> dict[str, Any]:
        return self.ctrl.start_upload_gif(slot, gif_bytes)

    def start_restore_defaults(self) -> dict[str, Any]:
        return self.ctrl.start_restore_defaults(DEFAULT_GIFS_DIR)

    def start_install_pack(self, pack_id: str) -> dict[str, Any]:
        pack_dir, meta = resolve_gif_pack(pack_id)
        return self.ctrl.start_install_pack(pack_dir, meta["name"], clear_other=True)

    def delete_gif(self, slot: str) -> dict[str, Any]:
        return self.ctrl.delete_gif(slot)


HTML_PAGE = r"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width, initial-scale=1" />
<title>Knomi-USB Studio</title>
<style>
  :root {
    --bg: #06080d;
    --panel: #0d111a;
    --panel-2: #121723;
    --border: #1e2534;
    --border-hi: #2f3a52;
    --text: #f8fafc;
    --muted: #94a3b8;
    --subtle: #64748b;
    --primary: #c02f30;
    --primary-fg: #ffffff;
    --primary-glow: rgba(192, 47, 48, 0.22);
    --secondary: #38bdf8;
    --ok: #22c55e;
    --warn: #f59e0b;
    --err: #ef4444;
  }
  * { box-sizing: border-box; }
  body {
    margin: 0;
    font-family: system-ui, -apple-system, "Segoe UI", Roboto, sans-serif;
    background:
      radial-gradient(900px 520px at 14% -8%, var(--primary-glow), transparent 60%),
      radial-gradient(700px 440px at 90% 108%, rgba(56, 189, 248, 0.08), transparent 60%),
      var(--bg);
    background-attachment: fixed;
    color: var(--text);
    padding: 18px;
    min-height: 100vh;
  }
  .wrap { max-width: 1180px; margin: 0 auto; }

  /* Stealth Header */
  header {
    display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between;
    gap: 12px; padding: 12px 18px;
    background: rgba(13, 17, 26, 0.88);
    backdrop-filter: blur(12px);
    border: 1px solid var(--border);
    border-radius: 18px;
    margin-bottom: 14px;
  }
  .brand { display: flex; align-items: center; gap: 10px; flex-wrap: wrap; }
  .brand-title {
    font-size: 15px; font-weight: 800; letter-spacing: .12em; text-transform: uppercase;
    display: inline-flex; align-items: center; gap: 9px;
  }
  .dot {
    width: 9px; height: 9px; border-radius: 50%; background: var(--err);
    box-shadow: 0 0 0 3px rgba(239, 68, 68, 0.16); display: inline-block;
    transition: .2s;
  }
  .dot.on {
    background: var(--ok);
    box-shadow: 0 0 0 3px rgba(34, 197, 94, 0.18), 0 0 10px rgba(34, 197, 94, 0.65);
  }
  .meta-pill {
    font-size: 11px; font-weight: 600; color: var(--muted);
    padding: 4px 10px; border-radius: 999px;
    background: var(--panel-2); border: 1px solid var(--border);
    white-space: nowrap;
  }
  .meta-pill.klip { color: #e2e8f0; border-color: var(--border-hi); }
  .unsaved-badge {
    font-size: 10px; font-weight: 700; letter-spacing: .08em; text-transform: uppercase;
    padding: 3px 9px; border-radius: 999px;
    background: rgba(245, 158, 11, 0.16); border: 1px solid rgba(245, 158, 11, 0.45);
    color: #fcd34d; display: none;
  }

  .row { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; }
  .row-between { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; justify-content: space-between; }

  /* Buttons & Inputs */
  select, input[type="text"], input[type="number"], input[type="url"], input[type="password"], button {
    font-family: inherit;
    background: var(--panel-2); color: var(--text);
    border: 1px solid var(--border);
    border-radius: 10px; padding: 7px 12px; font-size: 13px;
    outline: none; transition: border-color .15s, background .15s, filter .15s, box-shadow .15s;
  }
  select:focus, input[type="text"]:focus, input[type="number"]:focus, input[type="url"]:focus, input[type="password"]:focus {
    border-color: var(--border-hi);
  }
  button {
    cursor: pointer; font-weight: 600; border-radius: 999px;
    padding: 7px 14px; font-size: 12.5px;
    display: inline-flex; align-items: center; justify-content: center; gap: 6px;
  }
  button:hover { border-color: var(--border-hi); background: #192031; }
  button.primary {
    background: var(--primary); border-color: var(--primary); color: var(--primary-fg);
    box-shadow: 0 4px 16px var(--primary-glow);
  }
  button.primary:hover { filter: brightness(1.1); }
  button.ghost { background: transparent; border-color: var(--border); color: var(--muted); }
  button.ghost:hover { color: var(--text); background: var(--panel-2); }
  button.danger {
    background: rgba(127, 29, 29, 0.25); border-color: rgba(239, 68, 68, 0.35); color: #fca5a5;
  }
  button.danger:hover { background: rgba(127, 29, 29, 0.45); border-color: rgba(239, 68, 68, 0.6); }
  button.xs { padding: 5px 11px; font-size: 11.5px; }
  button:disabled { opacity: .42; cursor: not-allowed; box-shadow: none; }

  /* Global Progress Banner */
  .job-banner {
    display: none; margin-bottom: 14px; padding: 11px 16px;
    background: var(--panel); border: 1px solid var(--border-hi); border-radius: 14px;
  }
  .job-banner.err { border-color: rgba(239, 68, 68, 0.55); }
  .job-banner.ok { border-color: rgba(34, 197, 94, 0.45); }
  .bar { width: 100%; height: 6px; background: #182030; border-radius: 999px; overflow: hidden; margin-top: 7px; }
  .bar > div { height: 100%; background: var(--primary); border-radius: 999px; transition: width .15s; }
  .bar.ok > div { background: var(--ok); }

  /* Main 2-Column Layout */
  .layout {
    display: grid;
    grid-template-columns: 340px 1fr;
    gap: 18px;
    align-items: start;
  }
  @media (max-width: 920px) {
    .layout { grid-template-columns: 1fr; }
    .stage-card { position: static !important; }
  }

  .card {
    background: var(--panel);
    border: 1px solid var(--border);
    border-radius: 18px;
    padding: 18px;
  }
  .stage-card { position: sticky; top: 18px; }
  .sec-title {
    margin: 0 0 12px;
    font-size: 11px; font-weight: 700;
    letter-spacing: .12em; text-transform: uppercase;
    color: var(--muted);
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
  }
  .sub-meta { font-size: 12px; color: var(--muted); line-height: 1.45; }

  /* Machined Stealth Ring Bezel */
  .bezel-wrap { display: flex; flex-direction: column; align-items: center; gap: 13px; }
  .bezel {
    width: 268px; height: 268px; border-radius: 50%;
    background: radial-gradient(circle at 30% 25%, #282f3f, #090b10 72%);
    padding: 14px;
    box-shadow:
      0 18px 42px rgba(0, 0, 0, .72),
      0 0 0 1px rgba(255, 255, 255, .07),
      0 0 36px var(--primary-glow),
      inset 0 1px 1px rgba(255, 255, 255, .14);
    display: flex; align-items: center; justify-content: center;
    cursor: pointer; position: relative;
  }
  .screen-clip {
    width: 240px; height: 240px; border-radius: 50%; overflow: hidden;
    position: relative; background: #000;
    box-shadow: inset 0 0 16px rgba(0, 0, 0, .85);
    transition: filter .2s ease;
  }
  #simCanvas { width: 240px; height: 240px; display: block; transition: transform .2s ease; }
  #gifPreviewImg {
    position: absolute; inset: 0; width: 240px; height: 240px; object-fit: contain;
    display: none; pointer-events: none;
  }

  /* Segmented Pills (echoing on-screen NOZ | BED | CHM) */
  .seg {
    display: inline-flex; align-items: center; gap: 2px;
    padding: 3px; border-radius: 999px;
    background: #080b11; border: 1px solid var(--border);
  }
  .seg.full { display: flex; width: 100%; }
  .seg.full button { flex: 1; }
  .seg button {
    border: none; background: transparent; color: var(--muted);
    padding: 6px 11px; font-size: 11.5px; font-weight: 700;
    border-radius: 999px; letter-spacing: .02em;
    box-shadow: none;
  }
  .seg button:hover { color: var(--text); background: rgba(255, 255, 255, 0.04); }
  .seg button.active {
    background: var(--primary); color: var(--primary-fg);
    box-shadow: 0 2px 10px var(--primary-glow);
  }
  .seg.neutral button.active {
    background: #1e2636; color: var(--text); box-shadow: none;
    border: 1px solid var(--border-hi);
  }
  .seg.compact button { padding: 4px 8px; font-size: 11px; }

  .stage-actions {
    width: 100%; display: flex; gap: 8px; margin-top: 4px;
    padding-top: 12px; border-top: 1px solid var(--border);
  }
  .stage-actions button.primary { flex: 1; padding: 10px 14px; font-size: 13px; }

  /* Right Workspace Tabs */
  .workspace { display: flex; flex-direction: column; gap: 14px; }
  .tab-pane { display: none; flex-direction: column; gap: 14px; }
  .tab-pane.active { display: flex; }
  .hbb-bindings { display: grid; gap: 8px; margin: 12px 0; }
  .hbb-row { display: grid; grid-template-columns: 26px minmax(0, 1fr) minmax(0, 1fr); align-items: center; gap: 8px; }
  .hbb-row select { width: 100%; min-width: 0; }
  .hbb-key { text-align: center; padding: 4px 0; border-radius: 6px; font-weight: 700; }
  .hbb-key.active { background: var(--primary); color: var(--primary-fg); }
  .hbb-actions { justify-content: flex-end; }

  /* 2x2 Color Cards */
  .color-grid { display: grid; grid-template-columns: repeat(2, 1fr); gap: 10px; }
  @media (max-width: 520px) { .color-grid { grid-template-columns: 1fr; } }
  .color-card {
    display: flex; align-items: center; justify-content: space-between; gap: 10px;
    padding: 12px 14px; background: var(--panel-2);
    border: 1px solid var(--border); border-radius: 14px;
    cursor: pointer; transition: border-color .15s;
  }
  .color-card:hover { border-color: var(--border-hi); }
  .color-info { display: flex; align-items: center; gap: 12px; min-width: 0; }
  .color-swatch-wrap {
    width: 34px; height: 34px; border-radius: 50%; overflow: hidden; flex-shrink: 0;
    border: 2px solid rgba(255, 255, 255, 0.16); position: relative;
    box-shadow: 0 2px 10px rgba(0, 0, 0, .4);
  }
  .color-swatch-wrap input[type="color"] {
    position: absolute; inset: -6px; width: 48px; height: 48px;
    border: none; padding: 0; background: none; cursor: pointer;
  }
  .color-name { font-size: 13.5px; font-weight: 700; color: var(--text); }
  .color-hint { font-size: 11px; color: var(--subtle); margin-top: 1px; }
  .color-hex {
    font-family: ui-monospace, SFMono-Regular, Consolas, monospace;
    font-size: 11.5px; font-weight: 600; color: var(--muted);
    background: #090c13; border: 1px solid var(--border);
    padding: 4px 8px; border-radius: 8px;
  }

  /* Presets 2-col Grid */
  .preset-grid {
    display: grid; grid-template-columns: repeat(2, 1fr); gap: 8px;
    margin-top: 12px;
  }
  @media (max-width: 560px) { .preset-grid { grid-template-columns: 1fr; } }
  .preset-row {
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
    padding: 10px 12px; background: var(--panel-2);
    border: 1px solid var(--border); border-radius: 12px;
  }
  .swatches { display: inline-flex; gap: 3px; align-items: center; flex-shrink: 0; }
  .swatches span { width: 10px; height: 10px; border-radius: 50%; border: 1px solid rgba(255,255,255,.15); display: inline-block; }
  .preset-title { font-size: 12.5px; font-weight: 600; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }

  /* Form Fields & Pill Toggles */
  .field {
    display: flex; align-items: center; justify-content: space-between;
    gap: 12px; padding: 8px 0;
    border-bottom: 1px solid rgba(30, 37, 52, 0.55);
  }
  .field:last-child { border-bottom: none; padding-bottom: 0; }
  .field:first-of-type { padding-top: 2px; }
  .field label { font-size: 13px; color: #cbd5e1; }
  .field .field-sub { font-size: 11px; color: var(--subtle); display: block; margin-top: 2px; }
  .slider-wrap { display: flex; align-items: center; gap: 10px; }
  .slider-val {
    font-family: ui-monospace, SFMono-Regular, Consolas, monospace;
    font-size: 12px; font-weight: 700; color: var(--text);
    min-width: 44px; text-align: right;
  }
  input[type="range"] { width: 150px; accent-color: var(--primary); cursor: pointer; }

  .switch { position: relative; display: inline-flex; width: 42px; height: 24px; flex-shrink: 0; cursor: pointer; }
  .switch input { opacity: 0; width: 0; height: 0; }
  .switch span {
    position: absolute; inset: 0; border-radius: 999px;
    background: #1a2130; border: 1px solid var(--border-hi);
    transition: .18s;
  }
  .switch span::before {
    content: ""; position: absolute; width: 18px; height: 18px; left: 2px; top: 2px;
    border-radius: 50%; background: #94a3b8; transition: .18s;
  }
  .switch input:checked + span { background: var(--primary); border-color: var(--primary); }
  .switch input:checked + span::before { transform: translateX(18px); background: var(--primary-fg); }

  /* Preheat Grid */
  .preheat-grid { display: grid; grid-template-columns: repeat(3, 1fr); gap: 10px; }
  @media (max-width: 560px) { .preheat-grid { grid-template-columns: 1fr; } }
  .preheat-card {
    background: var(--panel-2); border: 1px solid var(--border);
    border-radius: 12px; padding: 10px 12px;
  }
  .preheat-card .mat { font-size: 11px; font-weight: 700; letter-spacing: .1em; color: var(--muted); margin-bottom: 8px; }
  .preheat-card input[type="number"] { width: 100%; padding: 6px 8px; text-align: center; font-weight: 600; }

  /* GIF Pack Box & Slots Grid */
  .pack-box {
    padding: 13px 14px; background: var(--panel-2);
    border: 1px solid var(--border); border-radius: 14px;
    margin-bottom: 12px;
  }
  .slot-grid { display: grid; grid-template-columns: repeat(2, 1fr); gap: 8px; }
  @media (max-width: 560px) { .slot-grid { grid-template-columns: 1fr; } }
  .slot-row {
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
    padding: 9px 12px; background: var(--panel-2);
    border: 1px solid var(--border); border-radius: 12px;
  }
  .slot-name { font-weight: 700; font-size: 12.5px; display: flex; align-items: center; gap: 6px; flex-wrap: wrap; }
  .pill {
    font-size: 10.5px; font-weight: 600; padding: 2px 8px; border-radius: 999px;
    background: #182030; color: var(--muted); border: 1px solid var(--border);
  }
  .pill.installed { background: rgba(34, 197, 94, 0.14); border-color: rgba(34, 197, 94, 0.35); color: #86efac; }

  .toast {
    position: fixed; bottom: 18px; right: 18px; z-index: 60;
    background: #121826; border: 1px solid var(--border-hi);
    box-shadow: 0 12px 30px rgba(0, 0, 0, .55);
    padding: 10px 16px; border-radius: 999px; font-size: 12.5px; font-weight: 600;
    display: none; max-width: 420px;
  }
  code {
    font-family: ui-monospace, SFMono-Regular, Consolas, monospace;
    font-size: 11.5px; color: #cbd5e1;
    background: #090c13; padding: 1px 5px; border-radius: 5px; border: 1px solid var(--border);
  }
</style>
</head>
<body>
<div class="wrap">
  <header>
    <div class="brand">
      <span class="brand-title"><span id="connDot" class="dot"></span> KNOMI-USB</span>
      <span id="hwInfo" class="meta-pill">Connecting...</span>
      <span id="unsavedBadge" class="unsaved-badge">Unsaved</span>
    </div>
    <div class="row">
      <span id="klipperPill" class="meta-pill klip" style="display:none;">Klipper: --</span>
      <div id="portControls" class="row">
        <select id="portSelect"></select>
        <button id="btnConnect" class="primary" onclick="toggleConnect()">Connect USB-C</button>
      </div>
      <button class="ghost xs" onclick="loadFullState(true)">Refresh</button>
    </div>
  </header>

  <div id="jobBanner" class="job-banner">
    <div class="row-between">
      <span id="uploadMsg" style="font-size:12.5px; font-weight:600; color:var(--text);"></span>
      <span id="uploadPct" class="meta-pill" style="display:none;">0%</span>
    </div>
    <div id="upBarWrap" class="bar" style="display:none;"><div id="upBar" style="width:0%"></div></div>
  </div>

  <div class="layout">
    <!-- Left Sticky Display Twin Stage -->
    <div class="card stage-card">
      <div class="sec-title">
        <span>Live Display Twin</span>
        <span id="stageBlBadge" class="pill">BL 16</span>
      </div>
      <div class="bezel-wrap">
        <div class="bezel" title="Click screen to cycle pages" onclick="cycleSimPage()">
          <div class="screen-clip" id="screenClip">
            <canvas id="simCanvas" width="240" height="240"></canvas>
            <img id="gifPreviewImg" alt="GIF preview" />
          </div>
        </div>

        <div class="seg neutral compact full" role="tablist" aria-label="Simulator pages">
          <button id="tabP0" class="active" onclick="setSimPage(0)">Home</button>
          <button id="tabP1" onclick="setSimPage(1)">Temps</button>
          <button id="tabP2" onclick="setSimPage(2)">Ext</button>
          <button id="tabP3" onclick="setSimPage(3)">Move</button>
          <button id="tabP4" onclick="setSimPage(4)">Set</button>
          <button id="tabP5" onclick="setSimPage(5)">Pro</button>
        </div>

        <div class="row-between" style="width:100%;">
          <span style="font-size:12px; color:var(--muted);">Preview State</span>
          <select id="simStateSel" onchange="onSimStateChange()" style="flex:1; max-width:190px; padding:5px 10px; font-size:12px;">
            <option value="standby">Standby (Eyes / GIF)</option>
            <option value="heating_nozzle">Heating Nozzle</option>
            <option value="heating_bed">Heating Bed</option>
            <option value="printing" selected>Printing (62%)</option>
            <option value="paused">Paused</option>
            <option value="complete">Complete</option>
            <option value="error">Shutdown / Error</option>
            <option value="stale">Stale (&gt;3 s)</option>
            <option value="idle">Idle (Dim / Sleep)</option>
          </select>
        </div>

        <div class="row" style="width:100%; justify-content:center;">
          <button class="xs ghost" id="btnPushPreview" onclick="pushSelectedPreview()">Test on Screen (8s)</button>
          <button class="xs ghost" id="btnLiveKlipper" onclick="clearPreview()" style="display:none;">Live Klipper</button>
        </div>

        <div class="stage-actions">
          <button class="primary" onclick="saveConfig()">Apply &amp; Save to Display</button>
          <button class="ghost" onclick="resetConfig()" title="Reset theme &amp; settings to defaults">Reset</button>
        </div>
      </div>
    </div>

    <!-- Right Tabbed Workspace -->
    <div class="workspace">
      <div class="seg full" role="tablist" aria-label="Studio sections">
        <button id="navAppearance" class="active" onclick="setStudioTab('appearance')">Appearance</button>
        <button id="navDisplay" onclick="setStudioTab('display')">Display</button>
        <button id="navGifs" onclick="setStudioTab('gifs')">GIFs</button>
        <button id="navHbb" hidden onclick="setStudioTab('hbb')">HBB</button>
        <button id="navSystem" onclick="setStudioTab('system')">System</button>
      </div>

      <!-- TAB 1: APPEARANCE -->
      <div id="paneAppearance" class="tab-pane active">
        <div class="card">
          <div class="sec-title"><span>Theme Colors</span><span style="font-weight:500; letter-spacing:0; text-transform:none; color:var(--subtle);">Live preview updates instantly</span></div>
          <div class="color-grid">
            <label class="color-card" for="cAccent">
              <div class="color-info">
                <div class="color-swatch-wrap" id="swAccent"><input type="color" id="cAccent" value="#C02F30" oninput="onDraftEdit()" /></div>
                <div>
                  <div class="color-name">Primary</div>
                  <div class="color-hint">Rings &amp; nozzle</div>
                </div>
              </div>
              <span class="color-hex" id="hexAccent">#C02F30</span>
            </label>

            <label class="color-card" for="cBed">
              <div class="color-info">
                <div class="color-swatch-wrap" id="swBed"><input type="color" id="cBed" value="#38BDF8" oninput="onDraftEdit()" /></div>
                <div>
                  <div class="color-name">Secondary</div>
                  <div class="color-hint">Bed &amp; retract</div>
                </div>
              </div>
              <span class="color-hex" id="hexBed">#38BDF8</span>
            </label>

            <label class="color-card" for="cValue">
              <div class="color-info">
                <div class="color-swatch-wrap" id="swValue"><input type="color" id="cValue" value="#FFD164" oninput="onDraftEdit()" /></div>
                <div>
                  <div class="color-name">Values</div>
                  <div class="color-hint">Numeric highlights</div>
                </div>
              </div>
              <span class="color-hex" id="hexValue">#FFD164</span>
            </label>

            <label class="color-card" for="cBg">
              <div class="color-info">
                <div class="color-swatch-wrap" id="swBg"><input type="color" id="cBg" value="#000000" oninput="onDraftEdit()" /></div>
                <div>
                  <div class="color-name">Background</div>
                  <div class="color-hint">Screen backdrop</div>
                </div>
              </div>
              <span class="color-hex" id="hexBg">#000000</span>
            </label>
          </div>
        </div>

        <div class="card">
          <div class="sec-title"><span>Presets &amp; Sharing</span></div>
          <div class="row">
            <input type="text" id="presetName" placeholder="Preset name (e.g. Night Mode)" style="flex:1; min-width:160px;" />
            <button class="primary" onclick="saveCurrentPreset()">Save Preset</button>
          </div>
          <div class="row" style="margin-top:9px;">
            <button class="xs ghost" onclick="copyDraftShareCode()">Copy Code</button>
            <button class="xs ghost" onclick="copyDraftShareUrl()">Copy Link</button>
            <button class="xs ghost" onclick="importFromPrompt()">Import Code</button>
            <button class="xs ghost" onclick="document.getElementById('presetFilePicker').click()">Import .json</button>
            <button class="xs ghost" onclick="exportDraftJson()">Export .json</button>
          </div>
          <div class="preset-grid" id="presetList"></div>
        </div>
      </div>

      <!-- TAB 2: DISPLAY -->
      <div id="paneDisplay" class="tab-pane">
        <div class="card">
          <div class="sec-title"><span>Backlight &amp; Idle Power</span></div>

          <div class="field">
            <label>Live Backlight<span class="field-sub">Active brightness during normal use</span></label>
            <div class="slider-wrap">
              <input type="range" id="rBl" min="1" max="16" value="16" oninput="document.getElementById('lblBl').textContent=this.value+'/16'; onDraftEdit()" />
              <span class="slider-val" id="lblBl">16/16</span>
            </div>
          </div>

          <div class="field">
            <label>Stale Backlight<span class="field-sub">Used when USB telemetry pauses &gt;3 s</span></label>
            <div class="slider-wrap">
              <input type="range" id="rStaleBl" min="1" max="16" value="10" oninput="document.getElementById('lblStaleBl').textContent=this.value+'/16'; onDraftEdit()" />
              <span class="slider-val" id="lblStaleBl">10/16</span>
            </div>
          </div>

          <div class="field">
            <label>Idle Timeout<span class="field-sub">Wait before dimming or sleeping (never during prints)</span></label>
            <select id="selSleep" onchange="onDraftEdit()">
              <option value="0">Off (Always On)</option>
              <option value="1">1 minute</option>
              <option value="5">5 minutes</option>
              <option value="10">10 minutes</option>
              <option value="15">15 minutes</option>
              <option value="30">30 minutes</option>
              <option value="60">60 minutes</option>
            </select>
          </div>

          <div class="field">
            <label>Idle Mode<span class="field-sub">Long-press the SLP/DIM pill on screen to toggle</span></label>
            <div class="seg neutral compact" role="radiogroup" aria-label="Idle mode">
              <button type="button" id="btnIdleSleep" class="active" onclick="setIdleMode('sleep')">Sleep (Off)</button>
              <button type="button" id="btnIdleDim" onclick="setIdleMode('dim')">Dim</button>
            </div>
          </div>

          <div class="field" id="dimBlRow" style="display:none;">
            <label>Dim Brightness<span class="field-sub">Backlight level while idle in Dim mode</span></label>
            <div class="slider-wrap">
              <input type="range" id="rDimBl" min="1" max="15" value="2" oninput="document.getElementById('lblDimBl').textContent=this.value+'/16'; onDraftEdit()" />
              <span class="slider-val" id="lblDimBl">2/16</span>
            </div>
          </div>
        </div>

        <div class="card">
          <div class="sec-title"><span>Orientation &amp; GIF Playback</span></div>

          <div class="field">
            <label for="rotationDeg">Screen Rotation (°)<span class="field-sub">0–359° clockwise</span></label>
            <input type="number" id="rotationDeg" min="0" max="359" step="1" value="0" required oninput="onDraftEdit()" />
          </div>

          <div class="field">
            <label>Default Boot Page</label>
            <select id="selPage" onchange="setSimPage(Number(this.value)); onDraftEdit()">
              <option value="0">Home (GIFs / Eyes / Print)</option>
              <option value="1">Temps (Circular Dial)</option>
              <option value="2">Extrude</option>
              <option value="3">Move &amp; Level</option>
              <option value="4">Settings &amp; Info</option>
              <option value="5">Pro Telemetry</option>
            </select>
          </div>

          <div class="field">
            <label>Play installed GIFs on Home<span class="field-sub">Uses LittleFS GIFs when available, else vector eyes</span></label>
            <label class="switch"><input type="checkbox" id="chkUseGifs" checked onchange="onDraftEdit()" /><span></span></label>
          </div>

          <div class="field">
            <label>Show temp pill below standby GIF<span class="field-sub">Compact nozzle / bed readout over standby animation</span></label>
            <label class="switch"><input type="checkbox" id="chkGifTemps" checked onchange="onDraftEdit()" /><span></span></label>
          </div>

          <div class="field">
            <label>Use printing.gif over 360° gauge<span class="field-sub">Show custom printing animation during active jobs</span></label>
            <label class="switch"><input type="checkbox" id="chkPrintGif" onchange="onDraftEdit()" /><span></span></label>
          </div>

          <div class="field">
            <label for="selCompleteSec">Completed Animation Time<span class="field-sub">How long to show completed state before returning to idle</span></label>
            <select id="selCompleteSec" onchange="onDraftEdit()">
              <option value="0">Until cleared (Always)</option>
              <option value="30">30 seconds</option>
              <option value="60">1 minute</option>
              <option value="120">2 minutes</option>
              <option value="180" selected>3 minutes (default)</option>
              <option value="300">5 minutes</option>
              <option value="600">10 minutes</option>
              <option value="900">15 minutes</option>
              <option value="1800">30 minutes</option>
              <option value="3600">60 minutes</option>
            </select>
          </div>
        </div>

        <div class="card">
          <div class="sec-title"><span>Touch Preheat Presets</span><span style="font-weight:500; letter-spacing:0; text-transform:none; color:var(--subtle);">Nozzle / Bed (°C)</span></div>
          <div class="preheat-grid">
            <div class="preheat-card">
              <div class="mat">PLA</div>
              <div class="row" style="gap:6px; flex-wrap:nowrap;">
                <input type="number" id="prePlaNoz" min="0" max="320" value="210" title="PLA nozzle °C" oninput="onDraftEdit()" />
                <span class="sub-meta">/</span>
                <input type="number" id="prePlaBed" min="0" max="130" value="60" title="PLA bed °C" oninput="onDraftEdit()" />
              </div>
            </div>
            <div class="preheat-card">
              <div class="mat">PETG</div>
              <div class="row" style="gap:6px; flex-wrap:nowrap;">
                <input type="number" id="prePetgNoz" min="0" max="320" value="240" title="PETG nozzle °C" oninput="onDraftEdit()" />
                <span class="sub-meta">/</span>
                <input type="number" id="prePetgBed" min="0" max="130" value="80" title="PETG bed °C" oninput="onDraftEdit()" />
              </div>
            </div>
            <div class="preheat-card">
              <div class="mat">ABS</div>
              <div class="row" style="gap:6px; flex-wrap:nowrap;">
                <input type="number" id="preAbsNoz" min="0" max="320" value="255" title="ABS nozzle °C" oninput="onDraftEdit()" />
                <span class="sub-meta">/</span>
                <input type="number" id="preAbsBed" min="0" max="130" value="105" title="ABS bed °C" oninput="onDraftEdit()" />
              </div>
            </div>
          </div>
        </div>
      </div>

      <!-- TAB 3: GIFs -->
      <div id="paneGifs" class="tab-pane">
        <div class="card">
          <div class="sec-title">
            <span>Storage &amp; Packs</span>
            <button class="xs ghost" id="btnRestoreDefaults" onclick="restoreDefaultPack()">Restore Defaults</button>
          </div>
          <div id="fsText" class="sub-meta">Flash storage: connect display via USB-C</div>
          <div class="bar" style="margin-bottom:14px;"><div id="fsBar" style="width:0%"></div></div>

          <div id="packBox" class="pack-box" style="display:none;">
            <div class="row-between" style="margin-bottom:8px;">
              <span style="font-size:12.5px; font-weight:700;">GIF Packs</span>
              <span id="packMeta" class="sub-meta"></span>
            </div>
            <div class="row" style="gap:8px;">
              <select id="packSelect" style="flex:1; min-width:150px;" onchange="onPackSelectChange()"></select>
              <button class="xs ghost" onclick="previewSelectedPack()">Preview</button>
              <button class="xs primary" id="btnInstallPack" onclick="installSelectedPack()">Install Pack</button>
            </div>
            <div id="packDesc" class="sub-meta" style="margin-top:7px;"></div>
          </div>

          <div class="sec-title" style="margin-top:6px;"><span>State Slots</span><span style="font-weight:500; letter-spacing:0; text-transform:none; color:var(--subtle);">240×240 .gif or .c array</span></div>
          <div class="slot-grid" id="slotList"></div>
        </div>
      </div>

      <div id="paneHbb" class="tab-pane">
        <div class="card">
          <div class="row-between">
            <div class="sec-title" style="margin:0;">HBB button bindings</div>
            <div id="hbbStatus" class="sub-meta" role="status">Checking USB…</div>
          </div>
          <div id="hbbMessage" class="sub-meta" role="status" style="margin-top:8px;" hidden></div>
          <form id="hbbForm" onsubmit="saveHbb(); return false;">
            <div class="hbb-bindings">
              <div class="hbb-row sub-meta"><span>Key</span><span>Press / tap</span><span>Hold · 0.75 s</span></div>
              <div id="hbbRows" class="hbb-bindings" style="margin:0;"></div>
            </div>
            <div class="sub-meta">With a hold action assigned, tap runs on release. The emergency stop key stops the printer on press. When Klipper is shut down or in error, tap for a firmware restart or hold to restart the Klipper service.</div>
            <div class="row hbb-actions" style="margin-top:12px;">
              <button type="button" class="xs ghost" id="btnHbbDefaults" disabled onclick="resetHbbDraft()">Load defaults</button>
              <button type="submit" class="xs primary" id="btnHbbSave" disabled>Save bindings</button>
            </div>
          </form>
        </div>
      </div>

      <div id="paneSystem" class="tab-pane">
        <div class="card" id="klipperBanner" style="display:none;">
          <div class="sec-title"><span>Moonraker Connection</span></div>
          <div id="klipperInfo" role="status" style="font-size:13.5px; font-weight:700; margin-bottom:4px;">Connecting to Moonraker…</div>
          <div id="klipperTelem" class="sub-meta" style="margin-bottom:10px;">--</div>
          <div id="capPills" class="row" style="gap:5px; margin-bottom:10px;"></div>
          <form id="moonrakerForm" onsubmit="saveMoonraker(); return false;">
            <div class="field">
              <label for="moonrakerUrl">Moonraker URL / Port</label>
              <input type="url" id="moonrakerUrl" required spellcheck="false" placeholder="http://127.0.0.1:7125" style="width:min(100%, 290px);" />
            </div>
            <div class="field">
              <label for="moonrakerKey">API Key<span class="field-sub" id="moonrakerKeyState">Optional for trusted clients</span></label>
              <input type="password" id="moonrakerKey" autocomplete="new-password" style="width:min(100%, 290px);" />
            </div>
            <div class="row" style="margin:10px 0; justify-content:flex-end;">
              <label id="moonrakerClearLabel" hidden><input type="checkbox" id="moonrakerClear" onchange="document.getElementById('moonrakerKey').disabled = this.checked" /> Clear saved key</label>
              <button type="submit" id="btnMoonrakerSave" class="xs primary">Save Connection</button>
            </div>
          </form>
          <div class="field" style="border-top:1px solid rgba(30,37,52,.55); padding-top:12px;">
            <label>Printer Control<span class="field-sub">Allow the display and HBB to control the printer</span></label>
            <label class="switch"><input type="checkbox" id="chkControlEnabled" checked onchange="toggleControlMode(this.checked)" /><span></span></label>
          </div>
        </div>

        <div class="card">
          <div class="row-between" style="margin-bottom:6px;">
            <span class="sec-title" style="margin:0;">Firmware Update (.bin)</span>
            <button class="xs primary" id="btnFwUpload" onclick="pickFirmwareUpload()">Upload .bin</button>
          </div>
          <div class="sub-meta">Flashes <code>app0</code> at <code>0x10000</code> via host <code>esptool</code>. Installed GIFs and saved settings are preserved.</div>
        </div>

        <div class="card">
          <div class="sec-title"><span>Device Maintenance</span></div>
          <div class="row">
            <button class="ghost" onclick="rebootDevice()">Reboot Display</button>
            <button class="ghost" onclick="hardResetDevice()" title="Hardware CHIP_PU reset via USB RTS pin (works even if frozen)">Hard Reset (RTS)</button>
            <button class="danger" onclick="factoryResetDevice()">Factory Reset</button>
          </div>
        </div>

        <div class="card">
          <div class="row-between" style="margin-bottom:6px;">
            <span class="sec-title" style="margin:0;">_KNOMI_STATUS Macro Helper</span>
            <button class="xs ghost" onclick="copyKnomiMacro()">Copy Macro</button>
          </div>
          <div class="sub-meta">Add to <code>printer.cfg</code> to trigger homing, probing, and QGL animations automatically.</div>
          <details style="margin-top:8px;">
            <summary class="sub-meta" style="cursor:pointer; color:var(--text);">View snippet</summary>
            <pre id="knomiMacroSnippet" style="margin:8px 0 0; padding:10px 12px; background:#080b11; border:1px solid var(--border); border-radius:10px; font-size:11.5px; overflow-x:auto; color:#cbd5e1;">[gcode_macro _KNOMI_STATUS]
variable_homing: False
variable_probing: False
variable_qgling: False
variable_heating_nozzle: False
variable_heating_bed: False
gcode:</pre>
          </details>
        </div>
      </div>
    </div>
  </div>
</div>

<input type="file" id="filePicker" accept=".gif,.c" style="display:none" />
<input type="file" id="fwPicker" accept=".bin" style="display:none" />
<input type="file" id="presetFilePicker" accept=".json" style="display:none" />
<div id="toast" class="toast"></div>

<script>
let connected = false;
let embedded = false;
let pendingSlot = null;
let dirty = false;
let simPage = 0;
let idleMode = 'sleep';
let localGifUrl = null;
let installedGifs = {};
let allPresets = [];
let allPacks = [];
let seenJobId = 0;
let activeJobTimer = null;
let moonrakerUrlInitialized = false;
let hbbState = null;
let hbbLoading = false;

function toast(msg) {
  const el = document.getElementById('toast');
  el.textContent = msg;
  el.style.display = 'block';
  clearTimeout(window._tt);
  window._tt = setTimeout(() => el.style.display = 'none', 3600);
}

async function api(path, body) {
  const opts = body !== undefined
    ? { method: 'POST', headers: {'Content-Type':'application/json'}, body: JSON.stringify(body) }
    : { method: 'GET' };
  const r = await fetch(path, opts);
  const data = await r.json();
  if (!r.ok) throw new Error(data.error || r.statusText);
  return data;
}

const hbbPositions = ['top left', 'top right', 'middle right', 'center', 'middle left', 'bottom left', 'bottom right'];

function renderHbbBindings(bindings, actions) {
  const rows = document.getElementById('hbbRows');
  rows.replaceChildren();
  bindings.forEach((binding, index) => {
    const key = index + 1;
    const row = document.createElement('div');
    row.className = 'hbb-row';
    const number = document.createElement('span');
    number.className = 'hbb-key';
    number.id = `hbbKey${key}`;
    number.textContent = key;
    number.title = hbbPositions[index];
    row.append(number);
    for (const [gesture, label] of [['tap', 'Press / tap'], ['hold', 'Hold']]) {
      const select = document.createElement('select');
      select.id = `hbb-${gesture}-${key}`;
      select.setAttribute('aria-label', `Key ${key} (${hbbPositions[index]}) ${label}`);
      for (const [action, name] of Object.entries(actions)) {
        if (gesture === 'hold' && action === 'emergency_stop') continue;
        select.add(new Option(name, action));
      }
      select.value = binding[gesture];
      row.append(select);
    }
    const tap = row.querySelector(`#hbb-tap-${key}`);
    const hold = row.querySelector(`#hbb-hold-${key}`);
    const updateHold = () => {
      hold.disabled = tap.value === 'emergency_stop';
      hold.options[0].textContent = hold.disabled ? 'Restart service when down' : actions.none;
      if (hold.disabled) hold.value = 'none';
    };
    tap.addEventListener('change', updateHold);
    updateHold();
    rows.append(row);
  });
  document.getElementById('btnHbbSave').disabled = false;
  document.getElementById('btnHbbDefaults').disabled = false;
}

function renderHbbStatus(state) {
  let status = state.connected ? 'HBB connected' : 'Waiting for HBB';
  if (!state.control_enabled) status += ' · Read-only';
  else if (!state.printer_ready) status += {
    shutdown: ' · Klipper shut down',
    error: ' · Klipper error',
    disconnected: ' · Klipper disconnected',
    startup: ' · Klipper starting',
  }[state.klippy_state] || ' · Printer offline';
  document.getElementById('hbbStatus').textContent = status;
  const message = document.getElementById('hbbMessage');
  const last = state.last_event;
  message.textContent = state.config_error || state.message || (last ? `Last input: key ${last.button} ${last.event}` : '');
  message.hidden = !message.textContent;
  document.querySelectorAll('.hbb-key').forEach(el => {
    el.classList.toggle('active', state.connected && el.id === `hbbKey${last?.button}`);
  });
}

async function pollHbb() {
  if (hbbLoading) return;
  hbbLoading = true;
  try {
    const state = await api('/api/hbb');
    if (!hbbState) renderHbbBindings(state.bindings, state.actions);
    hbbState = state;
    renderHbbStatus(state);
  } catch (e) {
    document.getElementById('hbbStatus').textContent = e.message;
  } finally {
    hbbLoading = false;
  }
}

function resetHbbDraft() {
  renderHbbBindings(hbbState.defaults, hbbState.actions);
  renderHbbStatus(hbbState);
}

async function saveHbb() {
  const button = document.getElementById('btnHbbSave');
  button.disabled = true;
  const bindings = hbbPositions.map((_, index) => ({
    tap: document.getElementById(`hbb-tap-${index + 1}`).value,
    hold: document.getElementById(`hbb-hold-${index + 1}`).value,
  }));
  try {
    hbbState = await api('/api/hbb', {bindings});
    renderHbbStatus(hbbState);
    toast('HBB bindings saved');
  } catch (e) {
    toast(e.message);
  } finally {
    button.disabled = false;
  }
}

async function saveMoonraker() {
  const url = document.getElementById('moonrakerUrl');
  const key = document.getElementById('moonrakerKey');
  const clear = document.getElementById('moonrakerClear');
  const button = document.getElementById('btnMoonrakerSave');
  const body = {url: url.value.trim()};
  if (clear.checked) body.api_key = '';
  else if (key.value.trim()) body.api_key = key.value.trim();
  button.disabled = true;
  try {
    const saved = await api('/api/moonraker', body);
    url.value = saved.url;
    key.value = '';
    key.disabled = false;
    clear.checked = false;
    toast('Moonraker settings saved');
    await pollTelemetry();
  } catch (e) {
    toast(e.message);
  } finally {
    button.disabled = false;
  }
}

function isLightHex(hex) {
  const n = parseInt((hex || '#000000').replace('#',''), 16);
  const r = (n >> 16) & 255, g = (n >> 8) & 255, b = n & 255;
  return ((r * 299 + g * 587 + b * 114) / 1000) >= 145;
}

function isVeryDarkHex(hex) {
  const n = parseInt((hex || '#000000').replace('#',''), 16);
  const r = (n >> 16) & 255, g = (n >> 8) & 255, b = n & 255;
  return ((r * 299 + g * 587 + b * 114) / 1000) < 35;
}

function hexToRgba(hex, a) {
  const n = parseInt((hex || '#C02F30').replace('#',''), 16);
  const r = (n >> 16) & 255, g = (n >> 8) & 255, b = n & 255;
  return `rgba(${r},${g},${b},${a})`;
}

function dimHexStr(hex, scale) {
  const n = parseInt((hex || '#000000').replace('#',''), 16);
  const r = Math.round(((n >> 16) & 255) * scale);
  const g = Math.round(((n >> 8) & 255) * scale);
  const b = Math.round((n & 255) * scale);
  return `rgb(${r},${g},${b})`;
}

function hexDim(hex, scale) {
  return dimHexStr(hex, scale);
}

function syncThemeTokens(cfg) {
  const root = document.documentElement.style;
  const p = isVeryDarkHex(cfg.accent) ? '#C02F30' : cfg.accent;
  const pFg = isLightHex(p) ? '#0B0F17' : '#FFFFFF';
  root.setProperty('--primary', p);
  root.setProperty('--primary-fg', pFg);
  root.setProperty('--primary-glow', hexToRgba(p, 0.24));
  root.setProperty('--secondary', isVeryDarkHex(cfg.bed) ? '#38BDF8' : cfg.bed);

  const pairs = [
    ['Accent', cfg.accent],
    ['Bed', cfg.bed],
    ['Value', cfg.value],
    ['Bg', cfg.bg],
  ];
  pairs.forEach(([k, hex]) => {
    const sw = document.getElementById('sw' + k);
    const hx = document.getElementById('hex' + k);
    if (sw) sw.style.background = hex;
    if (hx) hx.textContent = hex;
  });

  const blBadge = document.getElementById('stageBlBadge');
  const st = document.getElementById('simStateSel').value;
  if (blBadge) {
    if (st === 'idle') blBadge.textContent = cfg.sleep_brightness > 0 ? `DIM ${cfg.sleep_brightness}` : 'SLEEP';
    else if (st === 'stale') blBadge.textContent = `STALE ${cfg.stale_brightness}`;
    else blBadge.textContent = `BL ${cfg.brightness}`;
  }
}

function setStudioTab(tab) {
  const map = {
    appearance: ['navAppearance', 'paneAppearance'],
    display: ['navDisplay', 'paneDisplay'],
    gifs: ['navGifs', 'paneGifs'],
    hbb: ['navHbb', 'paneHbb'],
    system: ['navSystem', 'paneSystem'],
  };
  Object.entries(map).forEach(([k, [navId, paneId]]) => {
    document.getElementById(navId).classList.toggle('active', k === tab);
    document.getElementById(paneId).classList.toggle('active', k === tab);
  });
  if (tab === 'hbb') pollHbb();
}

function setIdleMode(mode, markDirty = true) {
  idleMode = (mode === 'dim') ? 'dim' : 'sleep';
  document.getElementById('btnIdleSleep').classList.toggle('active', idleMode === 'sleep');
  document.getElementById('btnIdleDim').classList.toggle('active', idleMode === 'dim');
  document.getElementById('dimBlRow').style.display = (idleMode === 'dim') ? 'flex' : 'none';
  if (markDirty) onDraftEdit();
  else drawSimulator();
}

let savedRotation = null;
let supportsFineRotation = false;

function configRotation(c) {
  if (c.rotation_deg !== undefined) return c.rotation_deg;
  if (c.rotation !== undefined) return (c.rotation % 4) * 90 + (c.rotation >= 4 ? 45 : 0);
  return null;
}

function getDraft() {
  const degrees = Number(document.getElementById('rotationDeg').value);
  const preset = Math.round(degrees / 45) % 8;
  return {
    accent: document.getElementById('cAccent').value.toUpperCase(),
    value: document.getElementById('cValue').value.toUpperCase(),
    bed: document.getElementById('cBed').value.toUpperCase(),
    bg: document.getElementById('cBg').value.toUpperCase(),
    brightness: Number(document.getElementById('rBl').value),
    stale_brightness: Number(document.getElementById('rStaleBl').value),
    rotation: Math.floor(preset / 2) + (preset % 2) * 4,
    rotation_deg: degrees,
    default_page: Number(document.getElementById('selPage').value),
    sleep_min: Number(document.getElementById('selSleep').value || 0),
    sleep_brightness: idleMode === 'dim' ? Number(document.getElementById('rDimBl').value || 2) : 0,
    complete_sec: Number(document.getElementById('selCompleteSec').value),
    use_gifs: document.getElementById('chkUseGifs').checked,
    gif_temps: document.getElementById('chkGifTemps').checked,
    print_gif: document.getElementById('chkPrintGif').checked,
    presets: {
      pla:  [Number(document.getElementById('prePlaNoz').value || 210), Number(document.getElementById('prePlaBed').value || 60)],
      petg: [Number(document.getElementById('prePetgNoz').value || 240), Number(document.getElementById('prePetgBed').value || 80)],
      abs:  [Number(document.getElementById('preAbsNoz').value || 255), Number(document.getElementById('preAbsBed').value || 105)],
    },
  };
}

function applyConfigToForm(c, markDirty = false) {
  if (!c) return;
  const pri = c.accent || c.primary;
  const sec = c.bed || c.secondary;
  if (pri) document.getElementById('cAccent').value = pri;
  if (c.value) document.getElementById('cValue').value = c.value;
  if (sec) document.getElementById('cBed').value = sec;
  if (c.bg) document.getElementById('cBg').value = c.bg;
  if (c.brightness !== undefined) {
    document.getElementById('rBl').value = c.brightness;
    document.getElementById('lblBl').textContent = c.brightness + '/16';
  }
  if (c.stale_brightness !== undefined) {
    document.getElementById('rStaleBl').value = c.stale_brightness;
    document.getElementById('lblStaleBl').textContent = c.stale_brightness + '/16';
  }
  const degrees = configRotation(c);
  if (degrees !== null) document.getElementById('rotationDeg').value = degrees;
  if (c.default_page !== undefined) {
    document.getElementById('selPage').value = String(c.default_page);
    setSimPage(Number(c.default_page));
  }
  if (c.sleep_min !== undefined) {
    const sel = document.getElementById('selSleep');
    const sv = String(c.sleep_min);
    if (!Array.from(sel.options).some(o => o.value === sv)) {
      const o = document.createElement('option');
      o.value = sv; o.textContent = `${sv} minutes`;
      sel.appendChild(o);
    }
    sel.value = sv;
  }
  if (c.sleep_brightness !== undefined) {
    const sb = Number(c.sleep_brightness) || 0;
    if (sb > 0) {
      document.getElementById('rDimBl').value = String(Math.min(15, sb));
      document.getElementById('lblDimBl').textContent = `${Math.min(15, sb)}/16`;
      setIdleMode('dim', false);
    } else {
      setIdleMode('sleep', false);
    }
  }
  if (c.use_gifs !== undefined) document.getElementById('chkUseGifs').checked = !!c.use_gifs;
  if (c.gif_temps !== undefined) document.getElementById('chkGifTemps').checked = !!c.gif_temps;
  if (c.print_gif !== undefined) document.getElementById('chkPrintGif').checked = !!c.print_gif;
  if (c.complete_sec !== undefined) {
    const csel = document.getElementById('selCompleteSec');
    const cv = String(c.complete_sec);
    if (!Array.from(csel.options).some(o => o.value === cv)) {
      const o = document.createElement('option');
      o.value = cv; o.textContent = `${cv} seconds`;
      csel.appendChild(o);
    }
    csel.value = cv;
  }
  if (c.presets) {
    if (c.presets.pla && c.presets.pla.length >= 2) {
      document.getElementById('prePlaNoz').value = c.presets.pla[0];
      document.getElementById('prePlaBed').value = c.presets.pla[1];
    }
    if (c.presets.petg && c.presets.petg.length >= 2) {
      document.getElementById('prePetgNoz').value = c.presets.petg[0];
      document.getElementById('prePetgBed').value = c.presets.petg[1];
    }
    if (c.presets.abs && c.presets.abs.length >= 2) {
      document.getElementById('preAbsNoz').value = c.presets.abs[0];
      document.getElementById('preAbsBed').value = c.presets.abs[1];
    }
  }
  setDirty(markDirty);
  drawSimulator();
}

async function toggleControlMode(enabled) {
  try {
    const res = await api('/api/control/mode', { enabled: !!enabled });
    toast(res.control_enabled ? 'Touch printer control ENABLED' : 'Touch printer control DISABLED (read-only)');
    pollTelemetry();
  } catch (e) {
    toast('Failed to update control mode: ' + e.message);
  }
}

function setDirty(flag) {
  dirty = flag;
  document.getElementById('unsavedBadge').style.display = dirty ? 'inline-block' : 'none';
}

function onDraftEdit() {
  setDirty(true);
  drawSimulator();
}

function setSimPage(p) {
  simPage = ((p % 6) + 6) % 6;
  for (let i = 0; i < 6; i++) {
    const el = document.getElementById('tabP' + i);
    if (el) el.classList.toggle('active', i === simPage);
  }
  drawSimulator();
}

function cycleSimPage() { setSimPage((simPage + 1) % 6); }

function onSimStateChange() {
  if (localGifUrl && document.getElementById('simStateSel').value !== 'standby') {
    if (localGifUrl.startsWith('blob:')) URL.revokeObjectURL(localGifUrl);
    localGifUrl = null;
    document.getElementById('gifPreviewImg').style.display = 'none';
  }
  drawSimulator();
}

function drawSimulator() {
  const cfg = getDraft();
  syncThemeTokens(cfg);

  const st = document.getElementById('simStateSel').value;
  const isStale = (st === 'stale');
  const isIdle = (st === 'idle');
  const canvas = document.getElementById('simCanvas');
  const ctx = canvas.getContext('2d');
  const now = performance.now();

  const deg = cfg.rotation_deg;
  canvas.style.transform = `rotate(${deg}deg)`;
  const gifImg = document.getElementById('gifPreviewImg');
  gifImg.style.transform = `rotate(${deg}deg)`;

  if (isIdle && cfg.sleep_brightness === 0) {
    gifImg.style.display = 'none';
    document.getElementById('screenClip').style.filter = 'brightness(1)';
    ctx.fillStyle = '#000000';
    ctx.fillRect(0, 0, 240, 240);
    ctx.save();
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillStyle = '#334155';
    ctx.font = '700 12px system-ui, sans-serif';
    ctx.fillText('SLEEPING', 120, 113);
    ctx.fillStyle = '#1e293b';
    ctx.font = '600 10px system-ui, sans-serif';
    ctx.fillText('BACKLIGHT OFF', 120, 130);
    ctx.restore();
    return;
  }

  let filterVal = 1.0;
  if (isIdle && cfg.sleep_brightness > 0) {
    filterVal = 0.12 + (cfg.sleep_brightness / 16) * 0.55;
  } else {
    const activeBl = isStale ? cfg.stale_brightness : cfg.brightness;
    filterVal = 0.35 + (activeBl / 16) * 0.65;
  }
  document.getElementById('screenClip').style.filter = `brightness(${filterVal.toFixed(2)})`;

  ctx.fillStyle = cfg.bg;
  ctx.fillRect(0, 0, 240, 240);

  // Mirror firmware Concept AB-1 Stealth Ring adaptive light/dark palette
  const isLight = isLightHex(cfg.bg);
  const txtCol  = isLight ? '#0F172A' : '#F8FAFC';
  const muted   = isLight ? '#64748B' : '#94A3B8';
  const cardBg  = isLight ? '#F1F5F9' : (cfg.bg.toLowerCase() === '#000000' ? '#161B26' : hexDim(cfg.bg, 0.75));
  const divider = isLight ? '#CBD5E1' : '#262E3D';
  const tickCol = isLight ? '#CBD5E1' : '#334155';
  const accCol  = (isLight && isLightHex(cfg.accent)) ? dimHexStr(cfg.accent, 0.55) : cfg.accent;
  const bedCol  = (isLight && isLightHex(cfg.bed))    ? dimHexStr(cfg.bed, 0.55)    : cfg.bed;
  const accDk   = isLight ? '#E2E8F0' : '#1E2533';
  const bedDk   = isLight ? '#DBEAFE' : hexDim(cfg.bed, 0.25);
  const okCol   = isLight ? '#15803D' : '#22C55E';
  const warnCol = isLight ? '#B45309' : '#F59E0B';
  const errCol  = isLight ? '#B91C1C' : '#EF4444';
  const visorFill = isLight ? '#121826' : '#0B0F17';
  const visorRim  = isLight ? '#334155' : '#404A5C';

  const drawArc = (r, lw, startDeg, endDeg, pct, trackCol, indCol, opa = 1) => {
    const toRad = d => (d * Math.PI) / 180;
    ctx.save();
    ctx.lineCap = 'round';
    ctx.lineWidth = lw;
    if (trackCol) {
      ctx.strokeStyle = trackCol;
      ctx.beginPath();
      ctx.arc(120, 120, r, toRad(startDeg), toRad(endDeg));
      ctx.stroke();
    }
    if (pct > 0) {
      ctx.globalAlpha = opa;
      ctx.strokeStyle = indCol;
      ctx.beginPath();
      ctx.arc(120, 120, r, toRad(startDeg), toRad(startDeg + (endDeg - startDeg) * pct));
      ctx.stroke();
    }
    ctx.restore();
  };
  const drawTicks = (rOuter, count, startDeg, spanDeg, majorEvery, col) => {
    ctx.save();
    ctx.strokeStyle = col;
    for (let i = 0; i <= count; i++) {
      const a = ((startDeg + (spanDeg * i) / count) * Math.PI) / 180;
      const major = (i % majorEvery === 0);
      const rIn = rOuter - (major ? 7 : 4);
      ctx.lineWidth = major ? 1.5 : 1;
      ctx.beginPath();
      ctx.moveTo(120 + Math.cos(a) * rIn, 120 + Math.sin(a) * rIn);
      ctx.lineTo(120 + Math.cos(a) * rOuter, 120 + Math.sin(a) * rOuter);
      ctx.stroke();
    }
    ctx.restore();
  };
  const drawStealthVisor = (cx, cy, glanceX, expr, glowCol, eyeCol, glowOpa) => {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.fillStyle = visorFill;
    ctx.strokeStyle = visorRim;
    ctx.lineWidth = 2;
    ctx.beginPath();
    ctx.moveTo(-61, -11); ctx.lineTo(-68, -13); ctx.lineTo(-66, 6); ctx.lineTo(-60, 9); ctx.closePath();
    ctx.fill(); ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(61, -11); ctx.lineTo(68, -13); ctx.lineTo(66, 6); ctx.lineTo(60, 9); ctx.closePath();
    ctx.fill(); ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(0, -22);
    ctx.bezierCurveTo(31, -27, 56, -24, 57, -2);
    ctx.bezierCurveTo(58, 19, 45, 26, 26, 22);
    ctx.bezierCurveTo(13, 19, 7, 13, 0, 13);
    ctx.bezierCurveTo(-7, 13, -13, 19, -26, 22);
    ctx.bezierCurveTo(-45, 26, -58, 19, -57, -2);
    ctx.bezierCurveTo(-56, -24, -31, -27, 0, -22);
    ctx.closePath();
    ctx.fillStyle = visorFill;
    ctx.fill();
    ctx.lineWidth = 2.5;
    ctx.strokeStyle = visorRim;
    ctx.stroke();
    [-31, 31].forEach((ex, idx) => {
      const side = idx === 0 ? -1 : 1;
      ctx.save();
      ctx.translate(ex + glanceX, 0);
      ctx.shadowColor = glowCol;
      ctx.shadowBlur = 14 * glowOpa;
      ctx.fillStyle = eyeCol;
      ctx.strokeStyle = eyeCol;
      if (expr === 'blink') {
        ctx.beginPath(); ctx.roundRect(-14, -1.5, 28, 3, 1.5); ctx.fill();
      } else if (expr === 'alert') {
        ctx.beginPath(); ctx.roundRect(-12, -12, 24, 24, 10); ctx.fill();
      } else if (expr === 'focus') {
        ctx.beginPath(); ctx.roundRect(-15, -4.5, 30, 9, 3); ctx.fill();
      } else if (expr === 'sleepy') {
        ctx.beginPath();
        ctx.moveTo(-14, -2); ctx.lineTo(14, -2);
        ctx.arc(0, -2, 14, 0, Math.PI, false);
        ctx.closePath(); ctx.fill();
      } else if (expr === 'happy') {
        ctx.lineWidth = 4.5; ctx.lineCap = 'round';
        ctx.beginPath(); ctx.arc(0, 7, 13, Math.PI * 1.09, Math.PI * 1.91, false); ctx.stroke();
      } else if (expr === 'error') {
        ctx.beginPath();
        ctx.moveTo(-14 * side, -6);
        ctx.lineTo(14 * side, 0.5);
        ctx.lineTo(12 * side, 6.5);
        ctx.lineTo(0, 7.5);
        ctx.lineTo(-11 * side, 4.5);
        ctx.closePath(); ctx.fill();
      } else {
        ctx.beginPath();
        ctx.arc(0, 5, 14, Math.PI, 0, false);
        ctx.quadraticCurveTo(0, 1, -14, 5);
        ctx.closePath(); ctx.fill();
      }
      ctx.restore();
    });
    ctx.restore();
  };
  const drawNozzleIco = (cx, cy, col) => {
    ctx.save(); ctx.fillStyle = col;
    ctx.fillRect(cx - 2, cy - 6, 4, 2);
    ctx.beginPath(); ctx.roundRect(cx - 4.5, cy - 4, 9, 4.5, 1); ctx.fill();
    ctx.beginPath(); ctx.moveTo(cx - 3, cy + 1); ctx.lineTo(cx + 3, cy + 1); ctx.lineTo(cx + 1, cy + 5.5); ctx.lineTo(cx - 1, cy + 5.5); ctx.closePath(); ctx.fill();
    ctx.beginPath(); ctx.arc(cx, cy + 7, 1.3, 0, Math.PI * 2); ctx.fill();
    ctx.restore();
  };
  const drawBedIco = (cx, cy, col) => {
    ctx.save(); ctx.fillStyle = col; ctx.strokeStyle = col; ctx.lineWidth = 1.4;
    ctx.beginPath(); ctx.roundRect(cx - 6, cy + 3, 12, 3, 1); ctx.fill();
    [-3.5, 0, 3.5].forEach(dx => {
      ctx.beginPath(); ctx.moveTo(cx + dx, cy + 1);
      ctx.bezierCurveTo(cx + dx - 1.5, cy - 2, cx + dx + 1.5, cy - 4, cx + dx, cy - 6);
      ctx.stroke();
    });
    ctx.restore();
  };
  const drawText = (txt, x, y, size, col, weight = 600, opa = 1) => {
    ctx.save();
    ctx.globalAlpha = opa;
    ctx.fillStyle = col;
    ctx.font = `${weight} ${size}px system-ui, sans-serif`;
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText(txt, x, y);
    ctx.restore();
  };
  const drawRoundRect = (x, y, w, h, r, fill, stroke = null, lw = 1) => {
    ctx.beginPath();
    ctx.roundRect(x, y, w, h, r);
    if (fill) { ctx.fillStyle = fill; ctx.fill(); }
    if (stroke) { ctx.strokeStyle = stroke; ctx.lineWidth = lw; ctx.stroke(); }
  };

  const showingLocalGif = !!(localGifUrl && simPage === 0);
  gifImg.style.display = showingLocalGif ? 'block' : 'none';

  if (simPage === 0) {
    if (showingLocalGif) {
      if (cfg.gif_temps) {
        drawRoundRect(47, 190, 146, 22, 11, cardBg, divider, 1);
        drawText('N 32°  B 29°  C 24°', 120, 201, 11, txtCol, 600);
      }
    } else if (st === 'printing') {
      drawArc(105, 9, -90, 270, 0.62, accDk, accCol);
      drawText('stealthburner', 120, 46, 11, muted, 600);
      drawText('62%', 120, 82, 46, txtCol, 700);
      drawRoundRect(77, 120, 86, 20, 10, cardBg, divider, 1);
      drawText('38m LEFT', 120, 130, 10, txtCol, 600);
      drawText('L 84/140 • 80%', 120, 152, 11, muted, 600);
      drawRoundRect(61, 166, 118, 24, 12, cardBg, divider, 1);
      drawNozzleIco(78, 178, accCol);
      drawText('220°', 102, 178, 11, txtCol, 600);
      drawBedIco(134, 178, bedCol);
      drawText('60°', 158, 178, 11, txtCol, 600);
    } else if (st === 'heating_nozzle' || st === 'heating_bed') {
      const noz = (st === 'heating_nozzle');
      const col = noz ? accCol : bedCol;
      const dk  = noz ? accDk : bedDk;
      const ratio = noz ? 168 / 220 : 48 / 80;
      drawArc(105, 9, -90, 270, ratio, dk, col);
      if (noz) drawNozzleIco(120, 48, col); else drawBedIco(120, 48, col);
      drawText(noz ? 'HEATING NOZZLE' : 'HEATING BED', 120, 70, 11, muted, 600);
      drawText(noz ? '168°' : '48°', 120, 114, 44, txtCol, 700);
      drawRoundRect(58, 145, 124, 10, 5, dk);
      drawRoundRect(58, 145, Math.round(124 * ratio), 10, 5, col);
      drawText(noz ? '/ 220°' : '/ 80°', 120, 176, 15, muted, 600);
    } else {
      const pulse = 0.78 + 0.22 * Math.sin(now * 0.0022);
      const isErr = (st === 'error'), isDone = (st === 'complete'), isPaused = (st === 'paused');
      const ringCol = isStale ? '#F59E0B' : (isErr ? errCol : (isDone ? okCol : (isPaused ? warnCol : accCol)));
      const ringDk  = isStale ? '#3B2306' : (isDone ? '#0B2E19' : (isPaused ? '#3B2306' : accDk));
      drawTicks(98, 60, -90, 360, 5, tickCol);
      drawArc(105, 4, -90, 270, isPaused ? 0.62 : 1.0, ringDk, ringCol, isStale ? 0.7 : pulse);

      const blink = (!isIdle && !isStale && !isErr && !isPaused && !isDone && (now % 4200 > 4030 && now % 4200 < 4160));
      const glance = (!isIdle && !isStale && !isErr && !isPaused) ? ([0,-5,0,5,0][Math.floor(now/2000)%5]) : 0;
      const expr = (isStale || isPaused || isIdle) ? 'sleepy' : (isErr ? 'error' : (isDone ? 'happy' : (blink ? 'blink' : 'standby')));
      const glowCol = isStale ? warnCol : (isErr ? errCol : (isDone ? okCol : (isPaused ? warnCol : accCol)));
      const eyeCol = isDone ? '#DCFCE7' : (isStale || isPaused ? '#FEF3C7' : (isErr ? '#FEE2E2' : '#FFE4E8'));
      drawStealthVisor(120, 106, glance, expr, glowCol, eyeCol, isStale ? 0.45 : (blink ? 0.25 : 0.75));
      if (isIdle || isStale || isErr || isDone || isPaused) {
        const label = isIdle ? `DIM ${cfg.sleep_brightness}/16` : (isStale ? 'STALE 3s' : (isErr ? 'SHUTDOWN' : (isDone ? 'COMPLETE' : 'PAUSED')));
        drawText(label, 120, 150, 11.5, isStale ? warnCol : (isErr ? errCol : (isDone ? okCol : muted)), 700);
      }
      drawRoundRect(58, 163, 124, 22, 11, cardBg, divider, 1);
      drawText(cfg.use_gifs && installedGifs.standby ? 'GIF active on device' : 'N 26°  B 24°  C 38°', 120, 174, 10.5, txtCol, 600, isStale ? 0.5 : 1);
    }
  } else if (simPage === 1) {
    drawArc(104.5, 7, 135, 405, 215 / 320, accDk, accCol);
    drawRoundRect(63, 51, 114, 22, 11, cardBg, divider, 1);
    drawRoundRect(65, 53, 36, 18, 9, accCol);
    drawText('NOZ', 83, 62, 10, '#FFFFFF', 700);
    drawText('BED', 120, 62, 10, muted, 600);
    drawText('CHM', 157, 62, 10, muted, 600);
    drawText('NOW 168°', 120, 84, 11, muted, 600);
    drawRoundRect(38, 94, 36, 36, 18, cardBg, divider, 1);
    drawText('−', 56, 112, 19, txtCol, 600);
    drawText('215°', 120, 112, 28, txtCol, 700);
    drawRoundRect(166, 94, 36, 36, 18, cardBg, divider, 1);
    drawText('+', 184, 112, 19, txtCol, 600);
    ['PLA','PETG','ABS'].forEach((lbl, i) => {
      const cx = 74 + i * 46;
      drawRoundRect(cx - 21, 134, 42, 24, 12, cardBg, i === 0 ? accCol : divider, 1);
      drawText(lbl, cx, 146, 10, i === 0 ? txtCol : muted, 600);
    });
    drawRoundRect(78, 164, 36, 36, 18, accCol);
    drawText('✓', 96, 182, 16, '#FFFFFF', 700);
    drawRoundRect(126, 164, 36, 36, 18, cardBg, divider, 1);
    drawText('✕', 144, 182, 14, txtCol, 700);
  } else if (simPage === 2) {
    drawArc(105, 4, 212, 268, 1.0, null, bedCol);
    drawArc(105, 4, 272, 328, 1.0, null, accCol);
    drawRoundRect(43, 64, 34, 24, 12, cardBg, divider, 1);
    drawText('10', 60, 76, 11, txtCol, 600);
    drawText('25mm', 120, 76, 22, txtCol, 700);
    drawRoundRect(163, 64, 34, 24, 12, cardBg, divider, 1);
    drawText('50', 180, 76, 11, txtCol, 600);
    ctx.beginPath(); ctx.arc(78, 128, 32, 0, Math.PI * 2); ctx.fillStyle = bedCol; ctx.fill();
    drawText('↑', 78, 119, 22, '#FFFFFF', 700);
    drawText('RET', 78, 142, 11, '#FFFFFF', 700);
    ctx.beginPath(); ctx.arc(162, 128, 32, 0, Math.PI * 2); ctx.fillStyle = accCol; ctx.fill();
    drawText('↓', 162, 119, 22, '#FFFFFF', 700);
    drawText('EXT', 162, 142, 11, '#FFFFFF', 700);
    drawRoundRect(61, 168, 54, 24, 12, cardBg, divider, 1);
    drawText('UNLOAD', 88, 180, 9.5, txtCol, 600);
    drawRoundRect(125, 168, 54, 24, 12, cardBg, divider, 1);
    drawText('LOAD', 152, 180, 9.5, txtCol, 600);
  } else if (simPage === 3) {
    const drawSector = (a0Deg, a1Deg) => {
      const a0 = (a0Deg * Math.PI) / 180, a1 = (a1Deg * Math.PI) / 180;
      ctx.save();
      ctx.beginPath();
      ctx.arc(120, 120, 96, a0, a1, false);
      ctx.arc(120, 120, 44, a1, a0, true);
      ctx.closePath();
      ctx.fillStyle = cardBg;
      ctx.fill();
      ctx.lineWidth = 1.5;
      ctx.strokeStyle = divider;
      ctx.stroke();
      ctx.restore();
    };
    drawSector(154, 266);
    drawSector(274, 386);
    drawSector(34, 146);
    drawText('↕', 58, 80, 20, bedCol, 700);
    drawText('Z-TILT', 56, 102, 10, txtCol, 600);
    drawText('▦', 182, 80, 20, txtCol, 700);
    drawText('MESH', 184, 102, 10, txtCol, 600);
    drawText('⏻', 120, 180, 19, muted, 700);
    drawText('OFF', 120, 200, 10, txtCol, 600);
    ctx.beginPath(); ctx.arc(120, 120, 36, 0, Math.PI * 2); ctx.fillStyle = accCol; ctx.fill();
    drawText('⌂', 120, 111, 20, '#FFFFFF', 700);
    drawText('HOME', 120, 134, 11, '#FFFFFF', 700);
  } else if (simPage === 4) {
    drawArc(107.5, 3, -90, 270, 1.0, accDk, divider);
    drawText('SETTINGS', 120, 40, 11, muted, 700);
    drawRoundRect(45, 58, 34, 28, 14, cardBg, divider, 1);
    drawText('−', 62, 72, 16, txtCol, 700);
    drawText(`BL ${cfg.brightness}`, 120, 72, 13, txtCol, 700);
    drawRoundRect(161, 58, 34, 28, 14, cardBg, divider, 1);
    drawText('+', 178, 72, 16, txtCol, 700);
    drawRoundRect(44, 95, 72, 30, 15, cardBg, divider, 1);
    drawText(`ROT ${deg}°`, 80, 110, 11, txtCol, 600);
    drawRoundRect(124, 95, 72, 30, 15, cardBg, divider, 1);
    drawText(cfg.use_gifs ? 'GIF ON' : 'GIF OFF', 160, 110, 11, txtCol, 600);
    drawRoundRect(44, 133, 72, 30, 15, cardBg, divider, 1);
    const dimMode = cfg.sleep_brightness > 0;
    const pwrTxt = cfg.sleep_min ? `${dimMode ? 'DIM' : 'SLP'} ${cfg.sleep_min}m` : (dimMode ? 'DIM OFF' : 'SLP OFF');
    drawText(pwrTxt, 80, 148, 11, txtCol, 600);
    drawRoundRect(124, 133, 72, 30, 15, cardBg, divider, 1);
    drawText('INFO', 160, 148, 11, txtCol, 600);
    drawRoundRect(82, 173, 76, 26, 13, cardBg, divider, 1);
    drawText('REBOOT', 120, 186, 10, txtCol, 600);
  } else {
    drawArc(104.5, 7, 135, 405, st === 'printing' ? 0.62 : 0.0, accDk, isStale ? warnCol : accCol);
    drawRoundRect(79, 36, 82, 18, 9, isStale ? '#3B2306' : cardBg, isStale ? warnCol : divider, 1);
    drawText(isStale ? 'STALE 3s' : 'PRINTING', 120, 45, 9.5, isStale ? warnCol : txtCol, 700);
    drawNozzleIco(64, 67, accCol);
    drawText('NOZ', 88, 67, 11, muted, 700);
    drawText('220°', 80, 88, 22, txtCol, 700, isStale ? 0.5 : 1);
    drawText('/ 220°', 80, 108, 11, muted, 500);
    drawBedIco(144, 67, bedCol);
    drawText('BED', 168, 67, 11, muted, 700);
    drawText('60°', 160, 88, 22, txtCol, 700, isStale ? 0.5 : 1);
    drawText('/ 60°', 160, 108, 11, muted, 500);
    ctx.fillStyle = divider; ctx.fillRect(52, 120, 136, 1);
    drawText('SPEED', 80, 132, 11, muted, 600);
    drawText('235', 80, 151, 19, txtCol, 700, isStale ? 0.5 : 1);
    drawText('EXTRUDE', 160, 132, 11, muted, 600);
    drawText('+14.2', 160, 151, 19, okCol, 700, isStale ? 0.5 : 1);
    drawText('CHM 42°  FAN 80%', 120, 173, 11, muted, 600, isStale ? 0.5 : 1);
    drawText(isStale ? 'NO SIGNAL' : '62.0%   4.8m', 120, 196, 13, isStale ? warnCol : accCol, 700);
  }

  [-25, -15, -5, 5, 15, 25].forEach((dx, i) => {
    const w = (i === simPage) ? 8 : 4;
    drawRoundRect(120 + dx - w/2, 222, w, 4, 2, (i === simPage) ? accCol : divider);
  });
}

function renderPresets(presets) {
  allPresets = presets || [];
  const root = document.getElementById('presetList');
  root.innerHTML = '';
  allPresets.forEach(p => {
    const c = p.config || {};
    const row = document.createElement('div');
    row.className = 'preset-row';
    const safeName = p.name.replace(/'/g, '');
    row.innerHTML = `
      <div class="row" style="gap:8px; min-width:0; flex:1; flex-wrap:nowrap;">
        <span class="swatches">
          <span style="background:${c.accent||'#C02F30'}"></span>
          <span style="background:${c.bed||'#38BDF8'}"></span>
          <span style="background:${c.value||'#FFD164'}"></span>
          <span style="background:${c.bg||'#000000'}"></span>
        </span>
        <span class="preset-title">${p.name}</span>
      </div>
      <div class="row" style="gap:4px; flex-shrink:0;">
        <button class="xs ghost" onclick="loadPresetById('${p.id}')">Use</button>
        <button class="xs ghost" onclick="copyText('${p.share_code}', 'Copied code for ${safeName}')">Share</button>
        ${p.builtin ? '' : `<button class="xs danger" onclick="deletePreset('${p.id}')">Del</button>`}
      </div>`;
    root.appendChild(row);
  });
}

function loadPresetById(id) {
  const p = allPresets.find(x => x.id === id);
  if (!p) return;
  applyConfigToForm(p.config, true);
  toast(`Loaded "${p.name}" — click Apply & Save to push to display`);
}

async function saveCurrentPreset() {
  const name = document.getElementById('presetName').value.trim();
  if (!name) return toast('Enter a preset name first');
  try {
    await api('/api/presets/save', { name, config: getDraft() });
    document.getElementById('presetName').value = '';
    toast(`Saved preset "${name}"`);
    await loadFullState(false);
  } catch (e) { toast('Error: ' + e.message); }
}

async function deletePreset(id) {
  try {
    await api('/api/presets/delete', { id });
    toast('Deleted preset');
    await loadFullState(false);
  } catch (e) { toast('Error: ' + e.message); }
}

function legacyExecCopy(txt) {
  const ta = document.createElement('textarea');
  ta.value = txt;
  ta.readOnly = true;
  ta.style.position = 'fixed';
  ta.style.top = '0';
  ta.style.left = '0';
  ta.style.width = '1px';
  ta.style.height = '1px';
  ta.style.padding = '0';
  ta.style.border = 'none';
  ta.style.outline = 'none';
  ta.style.boxShadow = 'none';
  ta.style.background = 'transparent';
  ta.style.opacity = '0';
  document.body.appendChild(ta);
  ta.focus();
  ta.select();
  ta.setSelectionRange(0, txt.length);
  let ok = false;
  try { ok = document.execCommand('copy'); } catch (_) { ok = false; }
  document.body.removeChild(ta);
  return ok;
}

function copyText(txt, okMsg) {
  if (navigator.clipboard && window.isSecureContext) {
    return navigator.clipboard.writeText(txt).then(
      () => toast(okMsg),
      () => {
        if (legacyExecCopy(txt)) toast(okMsg);
        else prompt('Copy text:', txt);
      }
    );
  }
  if (legacyExecCopy(txt)) {
    toast(okMsg);
    return Promise.resolve();
  }
  prompt('Copy text:', txt);
  return Promise.resolve();
}

async function copyDraftShareCode() {
  try {
    const name = document.getElementById('presetName').value.trim() || 'Custom Theme';
    const res = await api('/api/presets/encode', { name, config: getDraft() });
    await copyText(res.share_code, 'Copied share code to clipboard!');
  } catch (e) { toast('Error: ' + e.message); }
}

async function copyDraftShareUrl() {
  try {
    const name = document.getElementById('presetName').value.trim() || 'Custom Theme';
    const res = await api('/api/presets/encode', { name, config: getDraft() });
    const url = `${window.location.origin}/?preset=${encodeURIComponent(res.share_code)}`;
    await copyText(url, 'Copied share link to clipboard!');
  } catch (e) { toast('Error: ' + e.message); }
}

function exportDraftJson() {
  const name = document.getElementById('presetName').value.trim() || 'custom-theme';
  const doc = { schema: 'knomi-usb-preset-v1', name, config: getDraft() };
  const blob = new Blob([JSON.stringify(doc, null, 2)], { type: 'application/json' });
  const a = document.createElement('a');
  a.href = URL.createObjectURL(blob);
  a.download = `knomi-preset-${name.toLowerCase().replace(/[^a-z0-9]+/g,'-')}.json`;
  a.click();
  URL.revokeObjectURL(a.href);
  toast('Exported preset JSON');
}

async function importPresetPayload(payload, saveToHost = true) {
  const res = await api('/api/presets/import', { payload, save: saveToHost });
  applyConfigToForm(res.config, true);
  toast(`Imported "${res.name}" — click Apply & Save to push to display`);
  if (saveToHost) await loadFullState(false);
}

async function importFromPrompt() {
  const txt = prompt('Paste a KNOMI1:... share code, share URL, or preset JSON:');
  if (!txt) return;
  try { await importPresetPayload(txt, true); } catch (e) { toast('Import failed: ' + e.message); }
}

document.getElementById('presetFilePicker').addEventListener('change', async (ev) => {
  const f = ev.target.files[0];
  if (!f) return;
  try {
    const txt = await f.text();
    await importPresetPayload(txt, true);
  } catch (e) { toast('Import failed: ' + e.message); }
  ev.target.value = '';
});

function showJobBanner(msg, state = 'running', pct = null) {
  const banner = document.getElementById('jobBanner');
  const msgEl = document.getElementById('uploadMsg');
  const pctEl = document.getElementById('uploadPct');
  const barWrap = document.getElementById('upBarWrap');
  const bar = document.getElementById('upBar');
  banner.style.display = 'block';
  banner.className = 'job-banner' + (state === 'error' ? ' err' : (state === 'done' ? ' ok' : ''));
  msgEl.style.color = state === 'error' ? '#fca5a5' : (state === 'done' ? '#86efac' : '#f8fafc');
  msgEl.textContent = msg;
  if (pct !== null) {
    barWrap.style.display = 'block';
    barWrap.className = 'bar' + (state === 'done' ? ' ok' : '');
    bar.style.width = pct + '%';
    pctEl.style.display = 'inline-block';
    pctEl.textContent = pct + '%';
  } else {
    barWrap.style.display = 'none';
    pctEl.style.display = 'none';
  }
}

function renderTelemetryOnly(s) {
  connected = !!s.connected;
  embedded = !!s.embedded;
  document.getElementById('navHbb').hidden = !s.has_hbb;
  document.getElementById('connDot').className = 'dot' + (connected ? ' on' : '');
  document.getElementById('btnLiveKlipper').style.display = embedded ? 'inline-flex' : 'none';

  const fw = (s.heartbeat && s.heartbeat.fw) ? `v${s.heartbeat.fw}` : (connected ? 'Online' : 'Offline');
  document.getElementById('hwInfo').textContent = connected
    ? `${s.port} • ${fw} • ok ${s.heartbeat?.ok ?? 0}`
    : (embedded ? `Waiting (${s.port || '1a86:7522'})` : 'Disconnected');

  if (embedded) {
    const kb = document.getElementById('klipperBanner');
    kb.style.display = 'block';
    const k = s.klipper || {};
    const t = k.telemetry || {};
    const kp = document.getElementById('klipperPill');
    kp.style.display = 'inline-block';
    if (k.connected && t.st) {
      kp.textContent = `${k.app || 'Klipper'} • N ${t.nt}° / B ${t.bt}° • ${t.st}`;
    } else if (k.connected) {
      kp.textContent = `${k.app || 'Klipper'} • connected`;
    } else {
      kp.textContent = 'Klipper offline';
    }

    const moonraker = s.moonraker || {};
    if (!moonrakerUrlInitialized && moonraker.url) {
      document.getElementById('moonrakerUrl').value = moonraker.url;
      moonrakerUrlInitialized = true;
    }
    document.getElementById('moonrakerClearLabel').hidden = !moonraker.has_api_key;
    document.getElementById('moonrakerKeyState').textContent = moonraker.has_api_key
      ? 'Key saved for this URL' : 'Optional for trusted clients';
    document.getElementById('klipperInfo').textContent =
      k.connected
        ? `Connected (${k.app || 'Klipper'} ${k.version || ''} on ${k.hostname || 'host'})`
        : moonraker.error || 'Connecting to Moonraker…';
    const chmTxt = (t.ct !== undefined)
      ? ` • Chamber ${t.ct}°${t.ctg !== undefined ? '/' + t.ctg + '°C' : 'C'}`
      : '';
    document.getElementById('klipperTelem').textContent = t.st
      ? `State: ${t.st} • Nozzle ${t.nt}°/${t.ntg}°C • Bed ${t.bt}°/${t.btg}°C${chmTxt} • ${t.v} mm/s`
      : 'Waiting for Klipper telemetry...';
    const chk = document.getElementById('chkControlEnabled');
    if (chk && s.control_enabled !== undefined) chk.checked = !!s.control_enabled;
    const capEl = document.getElementById('capPills');
    if (capEl && s.capabilities) {
      const caps = s.capabilities;
      const pills = [];
      if (caps.has_qgl) pills.push('QGL');
      if (caps.has_ztilt) pills.push('Z-TILT');
      if (caps.has_bed_mesh) pills.push('MESH');
      if (caps.has_chamber) pills.push(caps.has_chamber_heater ? 'CHAMBER HTR' : 'CHAMBER');
      if (caps.has_load_macro || caps.has_unload_macro) pills.push('FILAMENT');
      if (caps.can_extrude) pills.push('EXTRUDE OK');
      capEl.innerHTML = pills.map(p => `<span class="pill installed">${p}</span>`).join('');
    }
  }

  const up = s.upload || {};
  const restoreBtn = document.getElementById('btnRestoreDefaults');
  if (restoreBtn) restoreBtn.disabled = !connected || !!up.busy;
  const packBtn = document.getElementById('btnInstallPack');
  if (packBtn) packBtn.disabled = !connected || !!up.busy;

  if (up.busy) {
    const pct = up.total > 0 ? Math.min(100, Math.round((up.done / up.total) * 100)) : 0;
    showJobBanner(up.message || `Uploading ${up.slot}.gif...`, 'running', pct);
  } else if (up.job_id && up.job_id !== seenJobId && (up.state === 'done' || up.state === 'error')) {
    seenJobId = up.job_id;
    if (activeJobTimer) { clearInterval(activeJobTimer); activeJobTimer = null; }
    showJobBanner(up.message || (up.state === 'done' ? 'Done!' : 'Failed'), up.state, up.state === 'done' ? 100 : null);
    toast(up.message || (up.state === 'done' ? 'Done!' : 'Upload failed'));
    if (up.state === 'done') {
      if (up.slot === 'defaults') setDirty(false);
      loadFullState(true);
    }
  }
}

function renderPacks(packs) {
  allPacks = packs || [];
  const box = document.getElementById('packBox');
  const sel = document.getElementById('packSelect');
  if (!box || !sel) return;
  if (!allPacks.length) { box.style.display = 'none'; return; }
  box.style.display = 'block';
  const prev = sel.value;
  sel.innerHTML = '';
  allPacks.forEach(p => {
    const o = document.createElement('option');
    o.value = p.id;
    o.textContent = `${p.name} (${p.count} GIFs, ${p.total_kb} KB)`;
    sel.appendChild(o);
  });
  if (prev && allPacks.some(p => p.id === prev)) sel.value = prev;
  onPackSelectChange();
}

function onPackSelectChange() {
  const sel = document.getElementById('packSelect');
  const p = allPacks.find(x => x.id === (sel ? sel.value : ''));
  const desc = document.getElementById('packDesc');
  const meta = document.getElementById('packMeta');
  if (desc) desc.textContent = p ? (p.description || '') : '';
  if (meta) meta.textContent = p ? `${p.count} slots • ${p.total_kb} KB` : '';
}

function previewSelectedPack() {
  const sel = document.getElementById('packSelect');
  const p = allPacks.find(x => x.id === (sel ? sel.value : ''));
  if (!p || !p.preview_slot) return toast('No preview GIF available');
  document.getElementById('simStateSel').value = 'standby';
  setSimPage(0);
  if (localGifUrl && localGifUrl.startsWith('blob:')) URL.revokeObjectURL(localGifUrl);
  localGifUrl = `/api/packs/preview/${encodeURIComponent(p.id)}/${encodeURIComponent(p.preview_slot)}?t=${Date.now()}`;
  const img = document.getElementById('gifPreviewImg');
  img.src = localGifUrl;
  img.style.display = 'block';
  toast(`Previewing "${p.name}" (${p.preview_slot}.gif)`);
}

async function installSelectedPack() {
  if (!connected) return toast('Connect display via USB-C first');
  const sel = document.getElementById('packSelect');
  const p = allPacks.find(x => x.id === (sel ? sel.value : ''));
  if (!p) return;
  if (!confirm(`Install GIF pack "${p.name}" (${p.count} GIFs, ${p.total_kb} KB)?\n\nYour theme colors and presets will be preserved.`)) return;
  try {
    await api('/api/packs/install', { id: p.id });
    if (activeJobTimer) clearInterval(activeJobTimer);
    activeJobTimer = setInterval(pollTelemetry, 350);
    pollTelemetry();
    toast(`Installing "${p.name}" over USB-C...`);
  } catch (e) {
    showJobBanner('Pack install failed: ' + e.message, 'error', null);
    toast('Pack install failed: ' + e.message);
  }
}

function renderFullState(s) {
  renderTelemetryOnly(s);
  if (s.presets) renderPresets(s.presets);
  if (s.packs) renderPacks(s.packs);

  const pc = document.getElementById('portControls');
  if (embedded) {
    if (pc) pc.style.display = 'none';
  } else {
    if (pc) pc.style.display = 'flex';
    document.getElementById('btnConnect').textContent = connected ? 'Disconnect' : 'Connect USB-C';
    document.getElementById('btnConnect').className = connected ? 'danger' : 'primary';
    const sel = document.getElementById('portSelect');
    const prev = sel.value;
    sel.innerHTML = '';
    (s.ports || []).forEach(p => {
      const o = document.createElement('option');
      o.value = p.device;
      o.textContent = `${p.device} — ${p.description}${p.is_knomi ? ' ★' : ''}`;
      sel.appendChild(o);
    });
    if (s.port) sel.value = s.port;
    else if (prev) sel.value = prev;
  }

  if (!connected) {
    document.getElementById('fsText').textContent = 'Flash storage: connect display via USB-C';
    document.getElementById('fsBar').style.width = '0%';
    installedGifs = {};
    renderSlots(s.slots || [], []);
    drawSimulator();
    return;
  }

  if (!dirty && s.config) {
    savedRotation = configRotation(s.config);
    supportsFineRotation = s.config.rotation_deg !== undefined;
    applyConfigToForm(s.config, false);
  }

  const g = s.gifs || {};
  const used = g.used || 0;
  const total = g.total || 1;
  const pct = Math.min(100, Math.round((used / total) * 100));
  document.getElementById('fsBar').style.width = pct + '%';
  document.getElementById('fsText').textContent =
    `LittleFS ${(used/1024).toFixed(0)} / ${(total/1024).toFixed(0)} KB (${pct}%) • PSRAM ${((g.psram||0)/(1024*1024)).toFixed(0)} MB`;

  installedGifs = {};
  (g.files || []).forEach(f => installedGifs[f.n] = f.s);
  renderSlots(s.slots || [], g.files || []);
  drawSimulator();
}

function renderSlots(slots, files) {
  const byName = {};
  files.forEach(f => byName[f.n] = f.s);
  const all = Array.from(new Set([...slots, ...Object.keys(byName)]));
  const root = document.getElementById('slotList');
  root.innerHTML = '';
  all.forEach(slot => {
    const sz = byName[slot];
    const row = document.createElement('div');
    row.className = 'slot-row';
    row.innerHTML = `
      <div class="slot-name">${slot} <span class="pill ${sz ? 'installed' : ''}">${sz ? (sz/1024).toFixed(1)+' KB' : 'vector'}</span></div>
      <div class="row" style="gap:5px; flex-shrink:0;">
        <button class="xs ghost" ${connected?'':'disabled'} onclick="pickUpload('${slot}')">Upload</button>
        ${sz ? `<button class="xs danger" ${connected?'':'disabled'} onclick="delGif('${slot}')">Del</button>` : ''}
      </div>`;
    root.appendChild(row);
  });
}

async function loadFullState(force = false) {
  try {
    renderFullState(await api(force ? '/api/state?force=1' : '/api/state'));
  } catch (e) { toast(e.message); }
}

async function pollTelemetry() {
  try {
    const wasConn = connected;
    const t = await api('/api/telemetry');
    renderTelemetryOnly(t);
    if (t.connected !== wasConn) await loadFullState(true);
  } catch (_) {}
}

async function toggleConnect() {
  try {
    if (connected) {
      await api('/api/disconnect', {});
      setDirty(false);
      toast('Disconnected cleanly');
    } else {
      const port = document.getElementById('portSelect').value;
      await api('/api/connect', { port });
      setDirty(false);
      toast('Connected to ' + port);
    }
    await loadFullState(true);
  } catch (e) { toast('Error: ' + e.message); }
}

async function saveConfig() {
  if (!connected) return toast('Display is not connected');
  if (!document.getElementById('rotationDeg').reportValidity()) return;
  const config = getDraft();
  if (config.rotation_deg === savedRotation) {
    // An unrelated edit should not undo a calibration made on the display.
    delete config.rotation;
    delete config.rotation_deg;
  } else if (!supportsFineRotation) {
    if (config.rotation_deg % 45 !== 0) return toast('Update the firmware to use 1° rotation');
    delete config.rotation_deg;
  }
  try {
    const result = await api('/api/config', config);
    if (!result.ok) throw new Error('Display could not save settings');
    setDirty(false);
    toast('Saved & applied to display');
    await loadFullState(true);
  } catch (e) { toast('Error: ' + e.message); }
}

async function resetConfig() {
  if (!connected) return toast('Display is not connected');
  try {
    await api('/api/config/reset', {});
    setDirty(false);
    toast('Restored default theme & settings');
    await loadFullState(true);
  } catch (e) { toast('Error: ' + e.message); }
}

async function rebootDevice() {
  if (!connected) return toast('Display is not connected');
  try {
    const res = await api('/api/device/reboot', {});
    toast(`Rebooting display (${res.method})...`);
    setTimeout(() => loadFullState(true), 2200);
  } catch (e) { toast('Reboot error: ' + e.message); }
}

async function hardResetDevice() {
  if (!connected) return toast('Display is not connected');
  try {
    await api('/api/device/hard-reset', {});
    toast('Hardware RTS reset pulsed — display rebooting...');
    setTimeout(() => loadFullState(true), 2200);
  } catch (e) { toast('Hard reset error: ' + e.message); }
}

async function factoryResetDevice() {
  if (!connected) return toast('Display is not connected');
  if (!confirm('Factory reset will wipe ALL uploaded GIFs and saved display settings, then reboot. Continue?')) return;
  try {
    await api('/api/device/factory-reset', {});
    setDirty(false);
    toast('Factory reset complete — display rebooting...');
    setTimeout(() => loadFullState(true), 2800);
  } catch (e) { toast('Factory reset error: ' + e.message); }
}

async function pushSelectedPreview() {
  if (!connected) return toast('Display is not connected');
  const st = document.getElementById('simStateSel').value;
  if (st === 'stale' || st === 'idle') return toast('That state is triggered automatically on the display');
  try {
    await api('/api/preview', { preset: st });
    toast('Previewing ' + st + ' on physical screen (8s)');
  } catch (e) { toast('Error: ' + e.message); }
}

async function clearPreview() {
  try { await api('/api/preview/clear', {}); toast('Returned to live Klipper telemetry'); } catch (e) { toast(e.message); }
}

function pickUpload(slot) {
  pendingSlot = slot;
  const fp = document.getElementById('filePicker');
  fp.value = '';
  fp.click();
}

document.getElementById('filePicker').addEventListener('change', async (ev) => {
  const file = ev.target.files[0];
  if (!file || !pendingSlot) return;
  const buf = await file.arrayBuffer();
  const bytes = new Uint8Array(buf);

  if (bytes.length >= 10 && bytes[0] === 0x47 && bytes[1] === 0x49 && bytes[2] === 0x46) {
    if (localGifUrl && localGifUrl.startsWith('blob:')) URL.revokeObjectURL(localGifUrl);
    localGifUrl = URL.createObjectURL(new Blob([bytes], { type: 'image/gif' }));
    document.getElementById('gifPreviewImg').src = localGifUrl;
    document.getElementById('simStateSel').value = 'standby';
    setSimPage(0);
  }
  if (bytes.length > 8 * 1024 * 1024) {
    toast(`Source file too large (${(bytes.length/1024/1024).toFixed(1)} MB; max 8 MB)`);
    return;
  }

  showJobBanner(`Optimizing & sending ${file.name} (${(bytes.length/1024).toFixed(1)} KB)...`, 'running', 0);
  try {
    const url = `/api/gifs/upload?slot=${encodeURIComponent(pendingSlot)}&filename=${encodeURIComponent(file.name)}`;
    const r = await fetch(url, {
      method: 'POST',
      headers: { 'Content-Type': 'application/octet-stream' },
      body: bytes,
    });
    const res = await r.json();
    if (!r.ok) throw new Error(res.error || r.statusText);
    if (res.note) toast(res.note);
    if (activeJobTimer) clearInterval(activeJobTimer);
    activeJobTimer = setInterval(pollTelemetry, 400);
    pollTelemetry();
  } catch (e) {
    showJobBanner('Upload failed: ' + e.message, 'error', null);
    toast('Upload failed: ' + e.message);
  }
});

async function restoreDefaultPack() {
  if (!connected) return toast('Display is not connected');
  if (!confirm('Reset display theme/settings to defaults and install the default Stealth Visor GIF pack?')) return;
  showJobBanner('Starting default GIFs & setup restore...', 'running', 0);
  try {
    await api('/api/device/restore-defaults', {});
    if (activeJobTimer) clearInterval(activeJobTimer);
    activeJobTimer = setInterval(pollTelemetry, 400);
    pollTelemetry();
  } catch (e) {
    showJobBanner('Restore failed: ' + e.message, 'error', null);
    toast('Restore failed: ' + e.message);
  }
}

async function delGif(slot) {
  try {
    await api('/api/gifs/delete', { slot });
    toast(`Removed ${slot}.gif`);
    await loadFullState(true);
  } catch (e) { toast('Error: ' + e.message); }
}

function pickFirmwareUpload() {
  const fp = document.getElementById('fwPicker');
  fp.value = '';
  fp.click();
}

document.getElementById('fwPicker').addEventListener('change', async (ev) => {
  const file = ev.target.files[0];
  if (!file) return;
  if (file.size > 5 * 1024 * 1024) {
    toast('Firmware file too large (max 5 MB)');
    return;
  }
  if (!confirm(`Flash ${file.name} (${(file.size/1024).toFixed(0)} KB) to the KNOMI V2?\n\nInstalled GIFs and settings are preserved. Klipper prints are unaffected.`)) return;
  const buf = await file.arrayBuffer();
  showJobBanner(`Uploading ${file.name} to host flasher...`, 'running', 0);
  try {
    const r = await fetch(`/api/firmware/upload?filename=${encodeURIComponent(file.name)}`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/octet-stream' },
      body: new Uint8Array(buf),
    });
    const res = await r.json();
    if (!r.ok) throw new Error(res.error || r.statusText);
    toast(`Flashing ${file.name}...`);
    if (activeJobTimer) clearInterval(activeJobTimer);
    activeJobTimer = setInterval(pollTelemetry, 400);
    pollTelemetry();
  } catch (e) {
    showJobBanner('Flash failed: ' + e.message, 'error', null);
    toast('Flash failed: ' + e.message);
  }
});

function copyKnomiMacro() {
  const el = document.getElementById('knomiMacroSnippet');
  const macro = el ? el.textContent : `[gcode_macro _KNOMI_STATUS]
variable_homing: False
variable_probing: False
variable_qgling: False
variable_heating_nozzle: False
variable_heating_bed: False
gcode:`;
  copyText(macro, 'Copied _KNOMI_STATUS macro snippet!');
}

(async function init() {
  syncThemeTokens(getDraft());
  await loadFullState(false);
  const params = new URLSearchParams(window.location.search);
  const shared = params.get('preset');
  if (shared) {
    try { await importPresetPayload(shared, false); } catch (e) { toast('Invalid shared preset: ' + e.message); }
  }
})();
setInterval(() => { if (!document.hidden) pollTelemetry(); }, 4000);
setInterval(() => {
  if (!document.hidden && document.getElementById('paneHbb').classList.contains('active')) pollHbb();
}, 1000);
setInterval(() => {
  if (document.hidden || simPage !== 0 || localGifUrl) return;
  const st = document.getElementById('simStateSel').value;
  if (st === 'standby' || st === 'paused' || st === 'complete' || st === 'error' || st === 'stale') {
    drawSimulator();
  }
}, 66);
</script>
</body>
</html>
"""

HTML_PAGE_BYTES = HTML_PAGE.encode("utf-8")
HTML_PAGE_ETAG = f'"{hashlib.sha1(HTML_PAGE_BYTES).hexdigest()[:16]}"'


def make_handler_class(backend: Any) -> type[BaseHTTPRequestHandler]:
    class StudioHandler(BaseHTTPRequestHandler):
        def log_message(self, format: str, *args: Any) -> None:
            return

        def _send_json(self, code: int, obj: dict[str, Any]) -> None:
            raw = json.dumps(obj).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            self.wfile.write(raw)

        def _read_json(self) -> dict[str, Any]:
            length = int(self.headers.get("Content-Length", "0"))
            if length <= 0:
                return {}
            return json.loads(self.rfile.read(length).decode("utf-8"))

        def do_GET(self) -> None:
            parsed = urllib.parse.urlparse(self.path)
            route = parsed.path

            if route in ("/", "/index.html"):
                if self.headers.get("If-None-Match") == HTML_PAGE_ETAG:
                    self.send_response(HTTPStatus.NOT_MODIFIED)
                    self.send_header("ETag", HTML_PAGE_ETAG)
                    self.send_header("Cache-Control", "no-cache")
                    self.end_headers()
                    return
                self.send_response(HTTPStatus.OK)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(HTML_PAGE_BYTES)))
                self.send_header("ETag", HTML_PAGE_ETAG)
                self.send_header("Cache-Control", "no-cache")
                self.end_headers()
                self.wfile.write(HTML_PAGE_BYTES)
                return

            if route == "/api/telemetry":
                try:
                    self._send_json(HTTPStatus.OK, backend.telemetry())
                except Exception as exc:
                    self._send_json(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": str(exc)})
                return

            if route == "/api/hbb" and getattr(getattr(backend, "ctrl", None), "hbb", None) is not None:
                self._send_json(HTTPStatus.OK, backend.hbb_state())
                return

            if route == "/api/state":
                try:
                    force = "force=1" in parsed.query
                    self._send_json(HTTPStatus.OK, backend.snapshot(force=force))
                except Exception as exc:
                    self._send_json(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": str(exc)})
                return

            if route == "/api/presets":
                try:
                    self._send_json(HTTPStatus.OK, {"presets": backend.presets.list_all()})
                except Exception as exc:
                    self._send_json(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": str(exc)})
                return

            if route == "/api/packs":
                try:
                    self._send_json(HTTPStatus.OK, {"packs": discover_gif_packs()})
                except Exception as exc:
                    self._send_json(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": str(exc)})
                return

            if route.startswith("/api/packs/preview/"):
                try:
                    parts = [urllib.parse.unquote(x) for x in route[len("/api/packs/preview/"):].split("/") if x]
                    if len(parts) != 2:
                        self._send_json(HTTPStatus.BAD_REQUEST, {"error": "Invalid preview path"})
                        return
                    pack_dir, _ = resolve_gif_pack(parts[0])
                    slot = normalize_slot_name(parts[1])
                    gif_path = (pack_dir / f"{slot}.gif").resolve()
                    if gif_path.parent != pack_dir.resolve() or not gif_path.is_file():
                        self._send_json(HTTPStatus.NOT_FOUND, {"error": "Preview GIF not found"})
                        return
                    data = gif_path.read_bytes()
                    self.send_response(HTTPStatus.OK)
                    self.send_header("Content-Type", "image/gif")
                    self.send_header("Content-Length", str(len(data)))
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    self.wfile.write(data)
                except Exception as exc:
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": str(exc)})
                return

            self._send_json(HTTPStatus.NOT_FOUND, {"error": "not found"})

        def do_POST(self) -> None:
            try:
                parsed_url = urllib.parse.urlparse(self.path)
                route = parsed_url.path

                if route == "/api/hbb" and getattr(getattr(backend, "ctrl", None), "hbb", None) is not None:
                    if self.headers.get_content_type() != "application/json":
                        self._send_json(HTTPStatus.UNSUPPORTED_MEDIA_TYPE, {"error": "Expected JSON bindings"})
                        return
                    if not 0 < int(self.headers.get("Content-Length", "0")) <= 4096:
                        raise ValueError("Invalid HBB settings size")
                    self._send_json(HTTPStatus.OK, backend.set_hbb(self._read_json()))
                    return

                if route == "/api/moonraker":
                    if not backend.embedded:
                        self._send_json(HTTPStatus.NOT_FOUND, {"error": "Moonraker settings require embedded bridge mode"})
                    elif self.headers.get_content_type() != "application/json":
                        self._send_json(HTTPStatus.UNSUPPORTED_MEDIA_TYPE, {"error": "Expected application/json"})
                    else:
                        self._send_json(HTTPStatus.OK, backend.set_moonraker(self._read_json()))
                    return

                if route == "/api/firmware/upload":
                    if not hasattr(backend, "start_flash_firmware"):
                        raise ValueError("Web UI firmware flashing requires embedded Klipper bridge mode")
                    qs = urllib.parse.parse_qs(parsed_url.query)
                    filename = (qs.get("filename") or ["firmware.bin"])[0]
                    length = int(self.headers.get("Content-Length", "0"))
                    if length <= 0 or length > 5 * 1024 * 1024:
                        raise ValueError("Invalid firmware payload size (expected 100 KB .. 5 MB)")
                    fw_bytes = self.rfile.read(length)
                    self._send_json(HTTPStatus.ACCEPTED, backend.start_flash_firmware(fw_bytes, filename=filename))
                    return

                if route == "/api/gifs/upload":
                    ctype = (self.headers.get("Content-Type") or "").lower()
                    if "application/octet-stream" in ctype:
                        qs = urllib.parse.parse_qs(parsed_url.query)
                        slot = normalize_slot_name((qs.get("slot") or [""])[0])
                        filename = (qs.get("filename") or [f"{slot}.gif"])[0]
                        length = int(self.headers.get("Content-Length", "0"))
                        raw = self.rfile.read(length) if length > 0 else b""
                    else:
                        body = self._read_json()
                        slot = normalize_slot_name(str(body.get("slot") or ""))
                        filename = str(body.get("filename") or f"{slot}.gif")
                        raw = base64.b64decode(str(body.get("data_b64") or ""))
                    gif_bytes = extract_gif_bytes(raw, filename)
                    bg_hex = "#000000"
                    try:
                        cur_cfg = backend.snapshot(force=False).get("config") or {}
                        bg_hex = str(cur_cfg.get("bg") or "#000000")
                    except Exception:
                        pass
                    gif_bytes, conv_note = normalize_gif_for_lvgl_isolated(gif_bytes, max_dim=240, bg_hex=bg_hex)
                    if len(gif_bytes) > 2 * 1024 * 1024:
                        raise ValueError(f"GIF is still too large after optimization ({len(gif_bytes)//1024} KB; max 2048 KB)")
                    res = backend.start_upload_gif(slot, gif_bytes)
                    if conv_note:
                        res["note"] = conv_note
                    self._send_json(HTTPStatus.ACCEPTED, res)
                    return

                body = self._read_json()
                if route == "/api/connect":
                    port = str(body.get("port") or "").strip()
                    self._send_json(HTTPStatus.OK, backend.connect(port))
                    return
                if route == "/api/disconnect":
                    backend.disconnect()
                    self._send_json(HTTPStatus.OK, {"connected": False})
                    return
                if route == "/api/config":
                    self._send_json(HTTPStatus.OK, backend.set_config(body))
                    return
                if route == "/api/config/reset":
                    self._send_json(HTTPStatus.OK, backend.reset_config())
                    return
                if route == "/api/device/reboot":
                    self._send_json(HTTPStatus.OK, backend.reboot_device())
                    return
                if route == "/api/device/hard-reset":
                    self._send_json(HTTPStatus.OK, backend.hard_reset_device())
                    return
                if route == "/api/device/factory-reset":
                    self._send_json(HTTPStatus.OK, backend.factory_reset_device())
                    return
                if route == "/api/control/mode":
                    if not hasattr(backend, "set_control_enabled"):
                        raise ValueError("Printer control is only available in embedded Klipper bridge mode")
                    self._send_json(HTTPStatus.OK, backend.set_control_enabled(bool(body.get("enabled"))))
                    return
                if route == "/api/control/action":
                    if not hasattr(backend, "execute_action"):
                        raise ValueError("Printer actions are only available in embedded Klipper bridge mode")
                    self._send_json(HTTPStatus.OK, backend.execute_action(body))
                    return
                if route == "/api/device/restore-defaults":
                    self._send_json(HTTPStatus.ACCEPTED, backend.start_restore_defaults())
                    return
                if route == "/api/packs/install":
                    pid = str(body.get("id") or "").strip()
                    self._send_json(HTTPStatus.ACCEPTED, backend.start_install_pack(pid))
                    return
                if route == "/api/preview":
                    preset = str(body.get("preset") or "standby")
                    self._send_json(HTTPStatus.OK, backend.preview(preset))
                    return
                if route == "/api/preview/clear":
                    self._send_json(HTTPStatus.OK, backend.clear_preview())
                    return
                if route == "/api/gifs/delete":
                    slot = normalize_slot_name(str(body.get("slot") or ""))
                    self._send_json(HTTPStatus.OK, backend.delete_gif(slot))
                    return
                if route == "/api/presets/save":
                    name = str(body.get("name") or "")
                    cfg = body.get("config") or {}
                    self._send_json(HTTPStatus.OK, backend.presets.save(name, cfg))
                    return
                if route == "/api/presets/delete":
                    pid = str(body.get("id") or "")
                    ok = backend.presets.delete(pid)
                    self._send_json(HTTPStatus.OK, {"ok": 1 if ok else 0, "id": pid})
                    return
                if route == "/api/presets/encode":
                    name = str(body.get("name") or "Custom Theme")
                    cfg = body.get("config") or {}
                    self._send_json(HTTPStatus.OK, {"share_code": encode_share_code(name, cfg)})
                    return
                if route == "/api/presets/import":
                    decoded = decode_share_payload(body.get("payload"))
                    if body.get("save"):
                        saved = backend.presets.save(decoded["name"], decoded["config"])
                        self._send_json(HTTPStatus.OK, saved)
                    else:
                        self._send_json(HTTPStatus.OK, decoded)
                    return

                self._send_json(HTTPStatus.NOT_FOUND, {"error": "not found"})
            except Exception as exc:
                LOG.warning("Studio POST %s failed: %s", self.path, exc)
                self._send_json(HTTPStatus.BAD_REQUEST, {"error": str(exc)})

    return StudioHandler


def start_embedded_web_server(ctrl: Any, host: str = "0.0.0.0", port: int = 6969) -> ThreadingHTTPServer:
    backend = EmbeddedBridgeBackend(ctrl)
    server = ThreadingHTTPServer((host, port), make_handler_class(backend))
    server.daemon_threads = True
    t = threading.Thread(target=lambda: server.serve_forever(poll_interval=5.0), name="knomi-studio-http", daemon=True)
    t.start()
    return server


def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Knomi-USB Config Studio Web UI (over USB-C)")
    parser.add_argument("--host", default="127.0.0.1", help="Bind address (default: 127.0.0.1)")
    parser.add_argument("--port", type=int, default=6969, help="HTTP port (default: 6969)")
    parser.add_argument("--serial-port", default=None, help="Auto-connect to this serial port on startup")
    parser.add_argument("--no-browser", action="store_true", help="Do not auto-open browser")
    args = parser.parse_args(argv)

    backend = StandaloneBackend()
    if args.serial_port:
        try:
            backend.connect(args.serial_port)
            print(f"Auto-connected to display on {args.serial_port}")
        except Exception as exc:
            print(f"Note: could not auto-connect to {args.serial_port}: {exc}")

    url = f"http://{args.host}:{args.port}"
    server = ThreadingHTTPServer((args.host, args.port), make_handler_class(backend))
    print(f"Knomi-USB Config Studio running at {url} (Ctrl+C to stop)")

    if not args.no_browser:
        import webbrowser

        threading.Timer(0.5, lambda: webbrowser.open(url)).start()

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nShutting down Knomi-USB Config Studio...")
    finally:
        backend.disconnect()
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
