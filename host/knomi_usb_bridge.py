#!/usr/bin/env python3
"""Standalone Klipper Unix-socket -> KNOMI V2 USB serial telemetry bridge.

Design goals:
- Strictly read-only Klipper UDS client (info, objects/list, objects/subscribe).
- Zero Moonraker and zero Wi-Fi dependency.
- Pure Python 3 standard library on Linux (no pip/pyserial required on Buildroot/K1 Max).
- Non-resetting CH340K serial open (DTR=False, RTS=False, -hupcl).
- Independent reconnect loops for Klipper UDS and USB serial so unplugging or
  rebooting the display never interrupts an active Klipper print.
- Adaptive idle TX rate throttling (1.25 Hz idle / 4 Hz active) for low host CPU.
- Optional embedded Config Studio Web UI (`--web-port 6969`) sharing the single
  open USB-C serial connection cleanly via a lock (zero port contention).
"""

from __future__ import annotations

import argparse
import base64
import binascii
import errno
import functools
import glob
import importlib.util
import json
import logging
import os
import pathlib
import re
import select
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
from typing import Any, Callable, Optional

try:
    import fcntl
    import termios

    HAS_TERMIOS = True
except ImportError:
    HAS_TERMIOS = False

if HAS_TERMIOS and os.name == "posix":
    pyserial = None
    HAS_PYSERIAL = False
else:
    try:
        import serial as pyserial  # type: ignore

        HAS_PYSERIAL = True
    except ImportError:
        pyserial = None
        HAS_PYSERIAL = False


LOG = logging.getLogger("knomi_usb_bridge")

SUBSCRIPTION_SPEC: dict[str, Optional[list[str]]] = {
    "extruder": ["temperature", "target", "can_extrude"],
    "heater_bed": ["temperature", "target"],
    "print_stats": ["state", "filename", "filament_used", "print_duration", "info"],
    "display_status": ["progress"],
    "virtual_sdcard": ["progress", "is_active"],
    "motion_report": ["live_velocity", "live_extruder_velocity"],
    "toolhead": ["max_accel"],
    "fan": ["speed"],
    "webhooks": ["state"],
    "idle_timeout": ["state"],
    "gcode_macro _KNOMI_STATUS": None,
}

# Capability bitmask shared with firmware `protocol.h`
CAP_CONTROL_ENABLED = 1 << 0
CAP_QGL             = 1 << 1
CAP_ZTILT           = 1 << 2
CAP_BED_MESH        = 1 << 3
CAP_CAN_EXTRUDE     = 1 << 4
CAP_LOAD_MACRO      = 1 << 5
CAP_UNLOAD_MACRO    = 1 << 6
CAP_CHAMBER_HEATER  = 1 << 7

DEFAULT_SOCKET_CANDIDATES = (
    "/tmp/klippy_uds",
    "/usr/data/printer_data/comms/klippy.sock",
    "/run/klipper/api",
)

TIOCMBIS = 0x5416
TIOCMBIC = 0x5417
TIOCM_DTR = 0x002
TIOCM_RTS = 0x004

IDLE_TX_HZ = 0.5  # 2.0 s period while idle (safely under 3.0 s STALE threshold)


def crc16_ccitt(data: bytes) -> int:
    """CRC-16/CCITT-FALSE (poly=0x1021, init=0xFFFF, xorout=0x0000)."""
    if hasattr(binascii, "crc_hqx"):
        return binascii.crc_hqx(data, 0xFFFF)
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def encode_frame(payload: dict[str, Any]) -> bytes:
    """Encode a compact `@K1,<json>*<CRC16>\n` frame."""
    body = "@K1," + json.dumps(payload, separators=(",", ":"), ensure_ascii=True)
    raw = body.encode("ascii")
    crc = crc16_ccitt(raw)
    return f"{body}*{crc:04X}\n".encode("ascii")


def encode_prefixed_frame(prefix: str, payload: dict[str, Any]) -> bytes:
    body = f"{prefix}," + json.dumps(payload, separators=(",", ":"), ensure_ascii=True)
    raw = body.encode("ascii")
    crc = crc16_ccitt(raw)
    return f"{body}*{crc:04X}\n".encode("ascii")


def parse_prefixed_reply(line: str, expected_prefix: str) -> Optional[dict[str, Any]]:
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


def discover_klipper_socket() -> Optional[str]:
    candidates: list[str] = list(DEFAULT_SOCKET_CANDIDATES)
    candidates.extend(sorted(glob.glob("/home/*/printer_data/comms/klippy.sock")))
    for path in candidates:
        if os.path.exists(path):
            return path
    return None


def discover_linux_serial_by_vid_pid(vid_pid: str) -> Optional[str]:
    parts = vid_pid.lower().split(":")
    if len(parts) != 2:
        return None
    want_vid, want_pid = parts[0].zfill(4), parts[1].zfill(4)

    for tty_sys in sorted(glob.glob("/sys/class/tty/ttyUSB*") + glob.glob("/sys/class/tty/ttyACM*")):
        tty_name = os.path.basename(tty_sys)
        dev_path = pathlib.Path(tty_sys, "device").resolve()
        for parent in [dev_path] + list(dev_path.parents):
            vid_file = parent / "idVendor"
            pid_file = parent / "idProduct"
            if vid_file.is_file() and pid_file.is_file():
                try:
                    vid = vid_file.read_text(encoding="ascii").strip().lower().zfill(4)
                    pid = pid_file.read_text(encoding="ascii").strip().lower().zfill(4)
                except OSError:
                    break
                if vid == want_vid and pid == want_pid:
                    dev_node = f"/dev/{tty_name}"
                    if os.path.exists(dev_node):
                        return dev_node
                break
    return None


def _clamp_zero(val: Any, eps: float = 0.05) -> float:
    try:
        f = float(val)
    except (TypeError, ValueError):
        return 0.0
    if abs(f) < eps:
        return 0.0
    return f


def _safe_float(val: Any, default: float = 0.0) -> float:
    try:
        return float(val)
    except (TypeError, ValueError):
        return default


def is_printer_active(payload: dict[str, Any]) -> bool:
    """Returns True when printer is printing, heating, moving, or running a macro activity."""
    if payload.get("st") in ("printing", "paused"):
        return True
    if payload.get("act"):
        return True
    if _safe_float(payload.get("ntg"), 0.0) > 0.5 or _safe_float(payload.get("btg"), 0.0) > 0.5:
        return True
    if abs(_safe_float(payload.get("v"), 0.0)) >= 0.5 or abs(_safe_float(payload.get("ev"), 0.0)) >= 0.2:
        return True
    return False


def detect_chamber_object(available: set[str]) -> tuple[Optional[str], bool]:
    """Find best chamber heater/fan/sensor object from Klipper `objects/list`. Returns (obj_name, is_heater)."""
    if "heater_generic chamber" in available:
        return "heater_generic chamber", True
    for name in sorted(available):
        if name.startswith("heater_generic ") and "chamber" in name.lower():
            return name, True
    if "temperature_fan chamber_fan" in available:
        return "temperature_fan chamber_fan", False
    for name in sorted(available):
        if name.startswith("temperature_fan ") and "chamber" in name.lower():
            return name, False
    for name in sorted(available):
        if name.startswith("temperature_sensor ") and "chamber" in name.lower():
            return name, False
    return None, False


def compute_capabilities(
    available: set[str],
    status: dict[str, dict[str, Any]],
    control_enabled: bool,
    chamber_obj: Optional[str] = None,
    chamber_is_heater: bool = False,
) -> dict[str, Any]:
    has_qgl = "quad_gantry_level" in available
    has_ztilt = ("z_tilt" in available) or ("z_tilt_ng" in available)
    has_bed_mesh = ("bed_mesh" in available) or ("gcode_macro BED_MESH_CALIBRATE" in available)
    has_load = "gcode_macro LOAD_FILAMENT" in available
    has_unload = "gcode_macro UNLOAD_FILAMENT" in available
    has_fan = "fan" in available
    extruder = status.get("extruder", {})
    can_extrude = bool(extruder.get("can_extrude", False))

    mask = 0
    if control_enabled:
        mask |= CAP_CONTROL_ENABLED
    if has_qgl:
        mask |= CAP_QGL
    if has_ztilt:
        mask |= CAP_ZTILT
    if has_bed_mesh:
        mask |= CAP_BED_MESH
    if can_extrude:
        mask |= CAP_CAN_EXTRUDE
    if has_load:
        mask |= CAP_LOAD_MACRO
    if has_unload:
        mask |= CAP_UNLOAD_MACRO
    if chamber_is_heater:
        mask |= CAP_CHAMBER_HEATER

    return {
        "control_enabled": control_enabled,
        "has_qgl": has_qgl,
        "has_ztilt": has_ztilt,
        "has_bed_mesh": has_bed_mesh,
        "has_fan": has_fan,
        "has_load_macro": has_load,
        "has_unload_macro": has_unload,
        "has_chamber": bool(chamber_obj),
        "chamber_object": chamber_obj,
        "has_chamber_heater": chamber_is_heater,
        "can_extrude": can_extrude,
        "mask": mask,
    }


def resolve_printer_action(
    action_obj: dict[str, Any],
    caps: dict[str, Any],
    control_enabled: bool,
) -> tuple[Optional[str], str, str]:
    """Validate an allowlisted `@K1A` action and translate it into safe Klipper G-code.

    Returns `(gcode_script_or_None, ok_toast_message, error_message)`.
    """
    if not control_enabled:
        return None, "", "READ-ONLY MODE"

    act = str(action_obj.get("act") or "").strip().lower()
    if act == "home":
        return "G28", "HOMING...", ""
    if act == "level":
        if caps.get("has_qgl"):
            return "QUAD_GANTRY_LEVEL", "QGL LEVELING", ""
        if caps.get("has_ztilt"):
            return "Z_TILT_ADJUST", "Z-TILT LEVELING", ""
        return None, "", "NO LEVELING CFG"
    if act == "bed_mesh":
        if not caps.get("has_bed_mesh"):
            return None, "", "NO BED MESH CFG"
        return "BED_MESH_CALIBRATE", "BED MESHING...", ""
    if act == "motors_off":
        return "M84", "MOTORS OFF", ""
    if act == "cooldown":
        return "TURN_OFF_HEATERS", "HEATERS OFF", ""
    if act == "pause":
        return "PAUSE", "PAUSING PRINT", ""
    if act == "resume":
        return "RESUME", "RESUMING PRINT", ""
    if act == "cancel":
        return "CANCEL_PRINT", "CANCELLING PRINT", ""
    if act == "load_filament":
        if not caps.get("has_load_macro"):
            return None, "", "NO LOAD MACRO"
        return "LOAD_FILAMENT", "LOADING FILAMENT", ""
    if act == "unload_filament":
        if not caps.get("has_unload_macro"):
            return None, "", "NO UNLOAD MACRO"
        return "UNLOAD_FILAMENT", "UNLOADING...", ""
    if act == "set_temp":
        heater = str(action_obj.get("heater") or "").strip().lower()
        limits = {"extruder": (0, 320, "extruder", "NOZ"), "heater_bed": (0, 130, "heater_bed", "BED")}
        if caps.get("has_chamber_heater") and caps.get("chamber_object"):
            chm_name = str(caps["chamber_object"]).split(" ", 1)[-1]
            limits["chamber"] = (0, 80, chm_name, "CHM")
        if heater not in limits:
            return None, "", "INVALID HEATER"
        lo, hi, klipper_heater, label = limits[heater]
        target = int(round(max(lo, min(hi, _safe_float(action_obj.get("target"), 0.0)))))
        script = f"SET_HEATER_TEMPERATURE HEATER={klipper_heater} TARGET={target}"
        msg = f"{label} -> {target}C" if target > 0 else f"{label} OFF"
        return script, msg, ""
    if act == "preheat":
        noz = int(round(max(0.0, min(320.0, _safe_float(action_obj.get("nozzle"), 0.0)))))
        bed = int(round(max(0.0, min(130.0, _safe_float(action_obj.get("bed"), 0.0)))))
        script = (
            f"SET_HEATER_TEMPERATURE HEATER=extruder TARGET={noz}\n"
            f"SET_HEATER_TEMPERATURE HEATER=heater_bed TARGET={bed}"
        )
        return script, f"PREHEAT {noz}/{bed}C", ""
    if act == "extrude":
        if not caps.get("can_extrude"):
            return None, "", "HEAT NOZZLE FIRST"
        dist = round(max(-100.0, min(100.0, _safe_float(action_obj.get("dist"), 0.0))), 1)
        if abs(dist) < 0.5:
            return None, "", "INVALID DIST"
        speed = int(round(max(60.0, min(600.0, _safe_float(action_obj.get("speed"), 300.0)))))
        script = (
            "SAVE_GCODE_STATE NAME=KNOMI_EXT\n"
            "M83\n"
            f"G1 E{dist:.1f} F{speed}\n"
            "RESTORE_GCODE_STATE NAME=KNOMI_EXT"
        )
        verb = "EXTRUDE" if dist > 0 else "RETRACT"
        return script, f"{verb} {abs(dist):.0f}mm", ""

    return None, "", f"UNKNOWN: {act[:12]}"


def shorten_print_filename(raw_name: str, max_len: int = 20) -> str:
    """Return a compact display-safe filename (basename without .gcode/.gco extension)."""
    if not raw_name:
        return ""
    name = pathlib.PurePosixPath(str(raw_name).replace("\\", "/")).name.strip()
    lower = name.lower()
    for ext in (".gcode", ".gco", ".g"):
        if lower.endswith(ext) and len(name) > len(ext):
            name = name[: -len(ext)]
            break
    if len(name) > max_len:
        return name[: max_len - 1] + "~"
    return name


def validate_esp32s3_firmware_bin(data: bytes) -> None:
    """Verify uploaded bytes look like a valid ESP32-S3 application image for app0 (4.5 MB max)."""
    if len(data) < 100_000:
        raise ValueError(f"Firmware file too small ({len(data)} bytes); expected ESP32-S3 app .bin")
    if len(data) > 4_718_592:
        raise ValueError(f"Firmware file too large ({len(data)//1024} KB; max 4608 KB app0 partition)")
    if data[0] != 0xE9:
        raise ValueError(f"Invalid ESP32 image header (0x{data[0]:02X}; expected 0xE9)")


@functools.lru_cache(maxsize=1)
def _find_esptool_cmd_cached() -> tuple[str, ...]:
    local_venv = pathlib.Path(__file__).resolve().parent / ".esptool-venv" / "bin" / "esptool"
    if local_venv.is_file() and os.access(local_venv, os.X_OK):
        return (str(local_venv),)
    for cand in ("esptool", "esptool.py"):
        found = shutil.which(cand)
        if found:
            return (found,)
    if importlib.util.find_spec("esptool") is not None:
        return (sys.executable, "-m", "esptool")
    return ()


def find_esptool_cmd() -> list[str]:
    """Locate esptool executable on the Linux host for browser-triggered USB-C flashing."""
    return list(_find_esptool_cmd_cached())


def build_telemetry_payload(
    status: dict[str, dict[str, Any]],
    seq: int,
    uds_connected: bool,
    backlight: Optional[int] = None,
    chamber_obj: Optional[str] = None,
    caps_mask: int = 0,
    host_url: Optional[str] = None,
) -> dict[str, Any]:
    extruder = status.get("extruder", {})
    bed = status.get("heater_bed", {})
    print_stats = status.get("print_stats", {})
    display_status = status.get("display_status", {})
    vsd = status.get("virtual_sdcard", {})
    motion = status.get("motion_report", {})
    toolhead = status.get("toolhead", {})
    webhooks = status.get("webhooks", {})
    idle_timeout = status.get("idle_timeout", {})

    if uds_connected:
        st = str(print_stats.get("state") or "standby").lower()
        ks = str(webhooks.get("state") or "ready").lower()
    else:
        st = "offline"
        ks = "disconnected"

    disp_prog = _safe_float(display_status.get("progress"), 0.0)
    vsd_prog = _safe_float(vsd.get("progress"), 0.0)
    progress = disp_prog if disp_prog > 0.0 else vsd_prog
    progress = max(0.0, min(1.0, progress))

    idle_state = str(idle_timeout.get("state") or "").lower()
    ev_eps = 0.25 if (st != "printing" and idle_state in ("idle", "ready")) else 0.05

    knomi_macro = status.get("gcode_macro _KNOMI_STATUS", {})
    activity = ""
    if uds_connected and isinstance(knomi_macro, dict):
        for key in ("homing", "probing", "qgling", "heating_nozzle", "heating_bed"):
            if knomi_macro.get(key):
                activity = key
                break

    payload: dict[str, Any] = {
        "seq": seq,
        "st": st[:15],
        "ks": ks[:15],
        "nt": round(_safe_float(extruder.get("temperature"), 0.0), 1),
        "ntg": round(_safe_float(extruder.get("target"), 0.0), 1),
        "bt": round(_safe_float(bed.get("temperature"), 0.0), 1),
        "btg": round(_safe_float(bed.get("target"), 0.0), 1),
        "pr": round(progress, 3),
        "v": round(max(0.0, _clamp_zero(motion.get("live_velocity"), 0.05)), 1),
        "ev": round(_clamp_zero(motion.get("live_extruder_velocity"), ev_eps), 1),
        "a": round(_safe_float(toolhead.get("max_accel"), 0.0), 0),
        "fu": round(_safe_float(print_stats.get("filament_used"), 0.0), 1),
    }
    if uds_connected and chamber_obj and chamber_obj in status:
        chm = status.get(chamber_obj, {})
        if isinstance(chm, dict) and "temperature" in chm:
            payload["ct"] = round(_safe_float(chm.get("temperature"), 0.0), 1)
            if "target" in chm:
                payload["ctg"] = round(_safe_float(chm.get("target"), 0.0), 1)
    if uds_connected and st in ("printing", "paused", "complete"):
        fn = shorten_print_filename(str(print_stats.get("filename") or ""), max_len=20)
        if fn:
            payload["fn"] = fn
        et = int(max(0.0, _safe_float(print_stats.get("print_duration"), 0.0)))
        if et > 0:
            payload["et"] = et
            if st in ("printing", "paused") and progress >= 0.02 and et >= 10:
                payload["rem"] = int(round(et * (1.0 - progress) / progress))
        info = print_stats.get("info")
        if isinstance(info, dict):
            lt = int(_safe_float(info.get("total_layer"), 0.0))
            ly = int(_safe_float(info.get("current_layer"), 0.0))
            if lt > 0:
                payload["ly"] = max(0, ly)
                payload["lt"] = lt
    if uds_connected and "fan" in status:
        fan_obj = status.get("fan", {})
        if isinstance(fan_obj, dict) and "speed" in fan_obj:
            spd = max(0.0, min(1.0, _safe_float(fan_obj.get("speed"), 0.0)))
            payload["fan"] = int(round(spd * 100.0))
    if uds_connected and caps_mask:
        payload["caps"] = int(caps_mask)
    if host_url:
        payload["host"] = str(host_url)[:31]
    if activity:
        payload["act"] = activity
    if backlight is not None:
        payload["bl"] = max(1, min(16, int(backlight)))
    return payload


def merge_klipper_status(cache: dict[str, dict[str, Any]], patch: dict[str, Any]) -> None:
    if not isinstance(patch, dict):
        return
    for obj_name, fields in patch.items():
        if isinstance(fields, dict):
            dst = cache.setdefault(obj_name, {})
            dst.update(fields)


class KlipperUDSClient:
    """Non-blocking client for Klipper's 0x03-framed Unix domain socket."""

    def __init__(self, socket_path: Optional[str], lite: bool = False) -> None:
        self.configured_path = socket_path
        self.lite = bool(lite)
        self.active_path: Optional[str] = None
        self.sock: Optional[socket.socket] = None
        self.rx_buf = bytearray()
        self.status: dict[str, dict[str, Any]] = {}
        self.info: dict[str, Any] = {}
        self.available_objects: set[str] = set()
        self.chamber_object: Optional[str] = None
        self.chamber_is_heater: bool = False
        self.connected = False
        self.subscribed = False
        self._req_id = 0
        self._pending: dict[int, str] = {}
        self._next_retry_at = 0.0
        self._backoff = 0.5

    def get_capabilities(self, control_enabled: bool) -> dict[str, Any]:
        return compute_capabilities(
            self.available_objects,
            self.status,
            control_enabled=control_enabled,
            chamber_obj=self.chamber_object,
            chamber_is_heater=self.chamber_is_heater,
        )

    def send_gcode(self, script: str, timeout: float = 12.0) -> tuple[bool, str]:
        """Execute an allowlisted G-code script over a dedicated UDS RPC connection without blocking telemetry."""
        path = self.active_path or self.configured_path or discover_klipper_socket()
        if not path:
            return False, "KLIPPER OFFLINE"
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            s.settimeout(timeout)
            s.connect(path)
            req = json.dumps(
                {"id": 1, "method": "gcode/script", "params": {"script": script}},
                separators=(",", ":"),
            ).encode("utf-8") + b"\x03"
            s.sendall(req)
            buf = bytearray()
            while b"\x03" not in buf:
                chunk = s.recv(4096)
                if not chunk:
                    break
                buf.extend(chunk)
            if b"\x03" not in buf:
                return False, "NO KLIPPER REPLY"
            raw = bytes(buf[: buf.index(b"\x03")])
            resp = json.loads(raw.decode("utf-8"))
            if "error" in resp:
                err = resp["error"]
                msg = err.get("message", str(err)) if isinstance(err, dict) else str(err)
                return False, msg.strip()[:36] or "KLIPPER ERROR"
            return True, ""
        except socket.timeout:
            # Long-running macros (G28/Z_TILT/BED_MESH) may take longer than RPC timeout while executing fine
            return True, ""
        except OSError as exc:
            return False, str(exc)[:36]
        finally:
            try:
                s.close()
            except OSError:
                pass

    def close(self) -> None:
        if self.sock is not None:
            try:
                self.sock.close()
            except OSError:
                pass
        self.sock = None
        self.rx_buf.clear()
        self._pending.clear()
        self.connected = False
        self.subscribed = False

    def _send_request(self, method: str, params: Optional[dict[str, Any]] = None) -> int:
        assert self.sock is not None
        self._req_id += 1
        rid = self._req_id
        msg: dict[str, Any] = {"id": rid, "method": method}
        if params is not None:
            msg["params"] = params
        raw = json.dumps(msg, separators=(",", ":")).encode("utf-8") + b"\x03"
        self.sock.sendall(raw)
        self._pending[rid] = method
        return rid

    def ensure_connected(self, now: float) -> None:
        if self.connected or now < self._next_retry_at:
            return

        path = self.configured_path or discover_klipper_socket()
        if not path:
            LOG.warning("No Klipper UDS socket found; retrying in %.1fs", self._backoff)
            self._next_retry_at = now + self._backoff
            self._backoff = min(5.0, self._backoff * 1.5)
            return

        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(3.0)
            s.connect(path)
            s.setblocking(False)
            self.sock = s
            self.active_path = path
            self.connected = True
            self.subscribed = False
            self.rx_buf.clear()
            self._pending.clear()
            self._backoff = 0.5
            LOG.info("Connected to Klipper UDS: %s", path)
            self._send_request("info")
            self._send_request("objects/list")
        except OSError as exc:
            LOG.warning("Failed to connect to Klipper UDS %s (%s); retrying in %.1fs", path, exc, self._backoff)
            self.close()
            self._next_retry_at = now + self._backoff
            self._backoff = min(5.0, self._backoff * 1.5)

    def fileno(self) -> Optional[int]:
        if not self.connected or self.sock is None:
            return None
        try:
            return self.sock.fileno()
        except OSError:
            return None

    def drain_readable(self) -> bool:
        """Read all currently available bytes from the non-blocking UDS socket."""
        if not self.connected or self.sock is None:
            return False
        changed = False
        try:
            while True:
                try:
                    chunk = self.sock.recv(8192)
                except BlockingIOError:
                    break
                if not chunk:
                    self._handle_disconnect("EOF from Klipper UDS")
                    return changed
                self.rx_buf.extend(chunk)
        except OSError as exc:
            self._handle_disconnect(f"recv error: {exc}")
            return changed

        while b"\x03" in self.rx_buf:
            idx = self.rx_buf.index(b"\x03")
            raw = bytes(self.rx_buf[:idx])
            del self.rx_buf[: idx + 1]
            if not raw:
                continue
            try:
                msg = json.loads(raw.decode("utf-8"))
            except (UnicodeDecodeError, json.JSONDecodeError):
                continue
            if self._handle_message(msg):
                changed = True
        return changed

    def poll(self, timeout: float = 0.0) -> bool:
        if not self.connected or self.sock is None:
            return False

        try:
            rlist, _, _ = select.select([self.sock], [], [], timeout)
        except (OSError, ValueError):
            self._handle_disconnect("select error")
            return False

        if not rlist:
            return False
        return self.drain_readable()

    def _handle_disconnect(self, reason: str) -> None:
        LOG.warning("Klipper UDS disconnected (%s); will reconnect", reason)
        self.close()
        self._next_retry_at = time.monotonic() + self._backoff
        self._backoff = min(5.0, self._backoff * 1.5)

    def _handle_message(self, msg: dict[str, Any]) -> bool:
        if "error" in msg:
            LOG.warning("Klipper UDS error response: %s", msg["error"])
            return False

        if msg.get("method") == "notify_status_update":
            params = msg.get("params", {})
            if isinstance(params, dict) and "status" in params:
                merge_klipper_status(self.status, params["status"])
                return True
            return False

        rid = msg.get("id")
        if rid in self._pending:
            method = self._pending.pop(rid)
            result = msg.get("result", {})
            if method == "info" and isinstance(result, dict):
                self.info = result
                if "state" in result:
                    merge_klipper_status(self.status, {"webhooks": {"state": result["state"]}})
                LOG.info(
                    "Klipper info: app=%s state=%s version=%s",
                    result.get("app", "Klipper"),
                    result.get("state", "unknown"),
                    result.get("software_version", "?"),
                )
                return True

            if method == "objects/list" and isinstance(result, dict):
                available = set(result.get("objects", []))
                self.available_objects = available
                self.chamber_object, self.chamber_is_heater = detect_chamber_object(available)
                sub_objects = {
                    k: v
                    for k, v in SUBSCRIPTION_SPEC.items()
                    if k in available and not (self.lite and k in ("motion_report", "toolhead"))
                }
                if self.chamber_object:
                    sub_objects[self.chamber_object] = (
                        ["temperature", "target"]
                        if (self.chamber_is_heater or self.chamber_object.startswith("temperature_fan "))
                        else ["temperature"]
                    )
                LOG.info(
                    "Subscribing to %d Klipper objects (chamber=%s): %s",
                    len(sub_objects),
                    self.chamber_object or "none",
                    sorted(sub_objects),
                )
                try:
                    self._send_request(
                        "objects/subscribe",
                        {
                            "objects": sub_objects,
                            "response_template": {"method": "notify_status_update"},
                        },
                    )
                except OSError as exc:
                    self._handle_disconnect(f"subscribe send error: {exc}")
                return False

            if method == "objects/subscribe" and isinstance(result, dict):
                if "status" in result:
                    merge_klipper_status(self.status, result["status"])
                    self.subscribed = True
                    return True
        return False


class NonResettingSerial:
    """Non-resetting serial link (pure stdlib termios on Linux, pyserial fallback on Windows)."""

    def __init__(self, port: Optional[str], vid_pid: Optional[str], baud: int) -> None:
        self.configured_port = port
        self.vid_pid = vid_pid
        self.baud = baud
        self.active_port: Optional[str] = None
        self._fd: Optional[int] = None
        self._pyser: Any = None
        self._rx_buf = bytearray()
        self._next_retry_at = 0.0
        self._backoff = 0.5

    @property
    def is_open(self) -> bool:
        return self._fd is not None or self._pyser is not None

    def fileno(self) -> Optional[int]:
        return self._fd

    def wait_readable(self, timeout: float = 0.005) -> None:
        if self._fd is not None:
            try:
                select.select([self._fd], [], [], timeout)
            except (OSError, ValueError):
                pass
        else:
            time.sleep(min(0.002, timeout))

    def pulse_hardware_reset(self, pulse_s: float = 0.12) -> None:
        """Pulse CH340K RTS# (with DTR# low) to trigger CHIP_PU hardware reset into normal flash boot."""
        if not self.is_open:
            raise OSError("Serial port is not open")
        if self._fd is not None and HAS_TERMIOS:
            # Ensure DTR stays low (GPIO0=HIGH) while asserting RTS (EN=LOW)
            fcntl.ioctl(self._fd, TIOCMBIC, struct.pack("I", TIOCM_DTR))
            fcntl.ioctl(self._fd, TIOCMBIS, struct.pack("I", TIOCM_RTS))
            time.sleep(pulse_s)
            fcntl.ioctl(self._fd, TIOCMBIC, struct.pack("I", TIOCM_DTR | TIOCM_RTS))
            self._rx_buf.clear()
        elif self._pyser is not None:
            self._pyser.dtr = False
            self._pyser.rts = True
            time.sleep(pulse_s)
            self._pyser.rts = False
            self._rx_buf.clear()
        else:
            raise OSError("Hardware RTS reset not supported on this backend")

    def close(self) -> None:
        if self._fd is not None:
            try:
                if HAS_TERMIOS:
                    attrs = termios.tcgetattr(self._fd)
                    attrs[2] &= ~termios.HUPCL
                    termios.tcsetattr(self._fd, termios.TCSANOW, attrs)
            except Exception:
                pass
            try:
                os.close(self._fd)
            except OSError:
                pass
            self._fd = None

        if self._pyser is not None:
            try:
                self._pyser.dtr = False
                self._pyser.rts = False
                self._pyser.close()
            except Exception:
                pass
            self._pyser = None

        self._rx_buf.clear()

    def _resolve_port(self) -> Optional[str]:
        if self.configured_port:
            if os.name == "posix" and not os.path.exists(self.configured_port):
                return None
            return self.configured_port
        if self.vid_pid and os.name == "posix":
            return discover_linux_serial_by_vid_pid(self.vid_pid)
        return None

    def _open_posix(self, port: str) -> None:
        assert HAS_TERMIOS
        fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            attrs = termios.tcgetattr(fd)
            attrs[0] = 0
            attrs[1] = 0
            attrs[2] = (attrs[2] & ~(termios.CSIZE | termios.PARENB | termios.CSTOPB | termios.HUPCL)) | (
                termios.CS8 | termios.CREAD | termios.CLOCAL
            )
            if hasattr(termios, "CRTSCTS"):
                attrs[2] &= ~termios.CRTSCTS
            attrs[3] = 0
            attrs[6][termios.VMIN] = 0
            attrs[6][termios.VTIME] = 0

            baud_const = getattr(termios, f"B{self.baud}", None)
            if baud_const is None:
                raise ValueError(f"Unsupported POSIX baud rate: {self.baud}")
            attrs[4] = baud_const
            attrs[5] = baud_const

            termios.tcsetattr(fd, termios.TCSANOW, attrs)
            try:
                fcntl.ioctl(fd, TIOCMBIC, struct.pack("I", TIOCM_DTR | TIOCM_RTS))
            except OSError as exc:
                LOG.debug("TIOCMBIC not supported on %s: %s", port, exc)
            self._fd = fd
        except Exception:
            os.close(fd)
            raise

    def _open_pyserial(self, port: str) -> None:
        if not HAS_PYSERIAL:
            raise RuntimeError("pyserial is required on non-POSIX systems")
        ser = pyserial.Serial()
        ser.port = port
        ser.baudrate = self.baud
        ser.timeout = 0
        ser.write_timeout = 0.5
        ser.dtr = False
        ser.rts = False
        ser.open()
        ser.dtr = False
        ser.rts = False
        self._pyser = ser

    def ensure_open(self, now: float) -> bool:
        if self.is_open:
            return True
        if now < self._next_retry_at:
            return False

        port = self._resolve_port()
        if not port:
            self._next_retry_at = now + self._backoff
            self._backoff = min(5.0, self._backoff * 1.5)
            return False

        try:
            if HAS_TERMIOS and os.name == "posix":
                self._open_posix(port)
            else:
                self._open_pyserial(port)
            self.active_port = port
            self._backoff = 0.5
            LOG.info("Opened KNOMI serial port %s @ %d baud (non-resetting)", port, self.baud)
            return True
        except Exception as exc:
            LOG.warning("Failed to open serial port %s (%s); retrying in %.1fs", port, exc, self._backoff)
            self.close()
            self._next_retry_at = now + self._backoff
            self._backoff = min(5.0, self._backoff * 1.5)
            return False

    def write_frame(self, frame: bytes) -> bool:
        if not self.is_open:
            return False
        try:
            if self._fd is not None:
                view = memoryview(frame)
                written = 0
                deadline = time.monotonic() + 0.35
                while written < len(view):
                    try:
                        n = os.write(self._fd, view[written:])
                        if n <= 0:
                            raise OSError("short write on serial fd")
                        written += n
                    except BlockingIOError:
                        if time.monotonic() >= deadline:
                            raise OSError("serial write timed out")
                        time.sleep(0.002)
                return True
            if self._pyser is not None:
                self._pyser.write(frame)
                self._pyser.flush()
                return True
        except Exception as exc:
            LOG.warning("Serial write failed on %s (%s); closing for reconnect", self.active_port, exc)
            self.close()
            self._next_retry_at = time.monotonic() + self._backoff
            self._backoff = min(5.0, self._backoff * 1.5)
            return False
        return False

    def read_lines(self) -> list[str]:
        if not self.is_open:
            return []
        lines: list[str] = []
        try:
            if self._fd is not None:
                while True:
                    try:
                        chunk = os.read(self._fd, 1024)
                    except OSError as exc:
                        if exc.errno in (errno.EAGAIN, errno.EWOULDBLOCK):
                            break
                        raise
                    if not chunk:
                        break
                    self._rx_buf.extend(chunk)
            elif self._pyser is not None:
                waiting = self._pyser.in_waiting
                if waiting:
                    self._rx_buf.extend(self._pyser.read(waiting))
        except Exception as exc:
            LOG.warning("Serial read error on %s (%s); closing for reconnect", self.active_port, exc)
            self.close()
            return lines

        while b"\n" in self._rx_buf:
            idx = self._rx_buf.index(b"\n")
            raw = bytes(self._rx_buf[:idx]).rstrip(b"\r")
            del self._rx_buf[: idx + 1]
            if raw:
                lines.append(raw.decode("utf-8", errors="replace"))
        return lines


class BridgeController:
    """Thread-safe shared handle allowing the embedded Web UI to manage the live KNOMI over USB-C."""

    def __init__(self, uds: KlipperUDSClient, ser: Optional[NonResettingSerial], allow_control: bool = True) -> None:
        self.uds = uds
        self.ser = ser
        self.control_enabled = bool(allow_control)
        self.serial_lock = threading.RLock()
        self.last_heartbeat: Optional[dict[str, Any]] = None
        self.last_payload: Optional[dict[str, Any]] = None
        self.is_flashing: bool = False
        self._seen_cfg_rev: Optional[int] = None
        self._cached_config: Optional[dict[str, Any]] = None
        self._cached_gifs: Optional[dict[str, Any]] = None
        self._preview_payload: Optional[dict[str, Any]] = None
        self._preview_until: float = 0.0
        self._job_lock = threading.Lock()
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

    def note_heartbeat(self, hb: dict[str, Any]) -> None:
        self.last_heartbeat = hb
        cr = hb.get("cr")
        if cr is not None:
            try:
                cr_int = int(cr)
            except (TypeError, ValueError):
                cr_int = None
            if cr_int is not None:
                if self._seen_cfg_rev is not None and cr_int != self._seen_cfg_rev:
                    self._cached_config = None
                self._seen_cfg_rev = cr_int

    def get_capabilities(self) -> dict[str, Any]:
        return self.uds.get_capabilities(self.control_enabled)

    def set_control_enabled(self, enabled: bool) -> dict[str, Any]:
        self.control_enabled = bool(enabled)
        LOG.info("Touch printer control %s", "ENABLED" if self.control_enabled else "DISABLED (read-only)")
        return {"ok": 1, "control_enabled": self.control_enabled, "capabilities": self.get_capabilities()}

    def _send_action_reply(self, req_id: int, ok: bool, msg: str = "", err: str = "") -> None:
        if self.ser is None:
            return
        payload: dict[str, Any] = {"id": req_id, "ok": 1 if ok else 0}
        if msg:
            payload["msg"] = msg[:32]
        if err:
            payload["err"] = err[:32]
        frame = encode_prefixed_frame("@K1AR", payload)
        with self.serial_lock:
            if self.ser.is_open:
                self.ser.write_frame(frame)

    def execute_action(self, action_obj: dict[str, Any], notify_display: bool = False) -> dict[str, Any]:
        req_id = int(action_obj.get("id") or 0)
        caps = self.get_capabilities()
        script, ok_msg, err_msg = resolve_printer_action(action_obj, caps, self.control_enabled)
        if script is None:
            LOG.warning("Rejected printer action %s: %s", action_obj, err_msg)
            if notify_display:
                self._send_action_reply(req_id, False, err=err_msg)
            return {"ok": 0, "id": req_id, "error": err_msg}

        LOG.info("Executing Klipper action %s -> %s", action_obj.get("act"), script.replace("\n", " ; "))
        if notify_display:
            self._send_action_reply(req_id, True, msg=ok_msg)
        ok, klipper_err = self.uds.send_gcode(script)
        if not ok:
            LOG.warning("Klipper G-code failed (%s): %s", script.replace("\n", " ; "), klipper_err)
            if notify_display:
                self._send_action_reply(req_id, False, err=klipper_err or "KLIPPER ERR")
            return {"ok": 0, "id": req_id, "error": klipper_err or "KLIPPER ERR"}
        return {"ok": 1, "id": req_id, "msg": ok_msg}

    def handle_device_action_async(self, action_obj: dict[str, Any]) -> None:
        threading.Thread(
            target=self.execute_action,
            args=(action_obj, True),
            name=f"knomi-act-{action_obj.get('id', 0)}",
            daemon=True,
        ).start()

    def invalidate_cache(self) -> None:
        self._cached_config = None
        self._cached_gifs = None

    def set_preview(self, payload: dict[str, Any], duration: float = 8.0) -> None:
        with self.serial_lock:
            self._preview_payload = dict(payload)
            self._preview_until = time.monotonic() + max(1.0, duration)

    def clear_preview(self) -> None:
        with self.serial_lock:
            self._preview_payload = None
            self._preview_until = 0.0

    def has_active_preview(self, now: float) -> bool:
        with self.serial_lock:
            if self._preview_payload is not None and now < self._preview_until:
                return True
            self._preview_payload = None
            return False

    def active_preview(self, now: float) -> Optional[dict[str, Any]]:
        with self.serial_lock:
            if self._preview_payload is not None and now < self._preview_until:
                return dict(self._preview_payload)
            self._preview_payload = None
            return None

    def _chunk_size(self) -> int:
        # 512 B chunks on v0.4.0+ (~4.9 KB/s with generous CH340K/UART0 buffer margin); 240 B on older FW
        fw = str((self.last_heartbeat or {}).get("fw") or "")
        try:
            parts = tuple(int(x) for x in fw.split(".")[:2])
            if parts >= (0, 4):
                return 512
        except ValueError:
            pass
        return 240

    def transact(
        self,
        cmd_prefix: str,
        reply_prefix: str,
        payload: dict[str, Any],
        timeout: float = 3.0,
        retries: int = 2,
    ) -> dict[str, Any]:
        if self.ser is None:
            raise OSError("Bridge is running in --dry-run mode (no serial device)")
        frame = encode_prefixed_frame(cmd_prefix, payload)
        with self.serial_lock:
            if not self.ser.is_open:
                self.invalidate_cache()
                raise OSError("KNOMI V2 is not plugged in / serial port not open")
            last_err = "timeout"
            for attempt in range(retries + 1):
                for line in self.ser.read_lines():
                    hb = parse_prefixed_reply(line, "@K1R")
                    if hb:
                        self.note_heartbeat(hb)
                        continue
                    act_req = parse_prefixed_reply(line, "@K1A")
                    if act_req:
                        self.handle_device_action_async(act_req)
                if not self.ser.write_frame(frame):
                    self.invalidate_cache()
                    raise OSError("Serial write failed")
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    for line in self.ser.read_lines():
                        hb = parse_prefixed_reply(line, "@K1R")
                        if hb:
                            self.note_heartbeat(hb)
                            continue
                        act_req = parse_prefixed_reply(line, "@K1A")
                        if act_req:
                            self.handle_device_action_async(act_req)
                            continue
                        rep = parse_prefixed_reply(line, reply_prefix)
                        if rep is not None:
                            return rep
                    self.ser.wait_readable(0.005)
                last_err = f"Timed out waiting for {reply_prefix} (attempt {attempt + 1})"
        raise TimeoutError(last_err)

    def get_config(self, force: bool = False) -> dict[str, Any]:
        if not force and self._cached_config is not None:
            return dict(self._cached_config)
        rep = self.transact("@K1C", "@K1CR", {"op": "get"})
        self._cached_config = rep
        return dict(rep)

    def set_config(self, **fields: Any) -> dict[str, Any]:
        rep = self.transact("@K1C", "@K1CR", {"op": "set", **fields})
        self._cached_config = rep
        return dict(rep)

    def reset_config(self) -> dict[str, Any]:
        rep = self.transact("@K1C", "@K1CR", {"op": "reset"})
        self._cached_config = rep
        return dict(rep)

    def reboot_device(self) -> dict[str, Any]:
        """Soft reboot via @K1C reboot, falling back to hardware RTS reset if unresponsive."""
        try:
            rep = self.transact("@K1C", "@K1CR", {"op": "reboot"}, timeout=2.0, retries=0)
            self.invalidate_cache()
            self.last_heartbeat = None
            return {"ok": 1, "method": "soft", "reply": rep}
        except Exception:
            return self.hard_reset_device()

    def hard_reset_device(self) -> dict[str, Any]:
        """Hardware CHIP_PU reset via CH340K RTS# pulse (DTR# low -> boots normal firmware)."""
        if self.ser is None:
            raise OSError("No serial device")
        with self.serial_lock:
            self.ser.pulse_hardware_reset(0.12)
            self.invalidate_cache()
            self.last_heartbeat = None
        return {"ok": 1, "method": "hard_rts"}

    def factory_reset_device(self) -> dict[str, Any]:
        """Wipe /gifs/* and /config.json on flash and reboot cleanly."""
        rep = self.transact("@K1C", "@K1CR", {"op": "factory_reset"}, timeout=5.0, retries=0)
        self.invalidate_cache()
        self.last_heartbeat = None
        return {"ok": 1, "method": "factory_reset", "reply": rep}

    def list_gifs(self, force: bool = False) -> dict[str, Any]:
        if not force and self._cached_gifs is not None:
            return dict(self._cached_gifs)
        rep = self.transact("@K1G", "@K1GR", {"op": "list"})
        self._cached_gifs = rep
        return dict(rep)

    def delete_gif(self, slot: str) -> dict[str, Any]:
        rep = self.transact("@K1G", "@K1GR", {"op": "del", "n": slot})
        self._cached_gifs = None
        return rep

    def upload_gif(
        self,
        slot: str,
        gif_bytes: bytes,
        progress_cb: Optional[Callable[[int, int], None]] = None,
        job_id: Optional[int] = None,
        label_prefix: str = "",
    ) -> dict[str, Any]:
        total = len(gif_bytes)
        file_crc = f"{crc16_ccitt(gif_bytes):04X}"
        chunk_sz = self._chunk_size()
        t0 = time.monotonic()
        jid = job_id if job_id is not None else self._job_seq
        LOG.info("Starting USB-C GIF upload: slot=%s size=%dB chunk=%dB crc=%s", slot, total, chunk_sz, file_crc)
        self.upload_progress = {
            "busy": True,
            "state": "running",
            "job_id": jid,
            "slot": slot,
            "done": 0,
            "total": total,
            "kbps": 0.0,
            "message": f"{label_prefix}Uploading {slot}.gif (0 / {total/1024:.1f} KB)...",
            "error": "",
        }
        try:
            with self.serial_lock:
                rep = self.transact("@K1G", "@K1GR", {"op": "put", "n": slot, "s": total}, timeout=3.0, retries=2)
                if not rep.get("ok"):
                    raise RuntimeError(f"Display rejected upload start: {rep}")
                sent = 0
                idx = 0
                while sent < total:
                    chunk = gif_bytes[sent : sent + chunk_sz]
                    b64 = base64.b64encode(chunk).decode("ascii")
                    rep = self.transact("@K1G", "@K1GR", {"op": "data", "i": idx, "d": b64}, timeout=1.8, retries=4)
                    if not rep.get("ok"):
                        raise RuntimeError(f"Chunk {idx} rejected: {rep}")
                    sent += len(chunk)
                    idx += 1
                    dt = max(0.05, time.monotonic() - t0)
                    kbps = round((sent / 1024.0) / dt, 1)
                    self.upload_progress = {
                        "busy": True,
                        "state": "running",
                        "job_id": jid,
                        "slot": slot,
                        "done": sent,
                        "total": total,
                        "kbps": kbps,
                        "message": f"{label_prefix}Uploading {slot}.gif ({sent/1024:.1f} / {total/1024:.1f} KB • {kbps} KB/s)",
                        "error": "",
                    }
                    if progress_cb:
                        progress_cb(sent, total)
                rep = self.transact("@K1G", "@K1GR", {"op": "end", "n": slot, "crc": file_crc}, timeout=4.0, retries=2)
                if not rep.get("ok"):
                    raise RuntimeError(f"GIF verify/commit failed: {rep}")
                self._cached_gifs = None
                dt = max(0.05, time.monotonic() - t0)
                LOG.info("Completed USB-C GIF upload: slot=%s size=%dB in %.2fs (%.1f KB/s)", slot, total, dt, (total / 1024.0) / dt)
                return rep
        except Exception as exc:
            LOG.warning("USB-C GIF upload failed for slot=%s: %s", slot, exc)
            raise

    def start_upload_gif(self, slot: str, gif_bytes: bytes) -> dict[str, Any]:
        """Start a single-flight asynchronous USB-C GIF upload so HTTP never times out on large files."""
        with self._job_lock:
            if self.upload_progress.get("busy"):
                raise RuntimeError("An upload or restore is already in progress; please wait for it to finish.")
            self._job_seq += 1
            jid = self._job_seq
            self.upload_progress = {
                "busy": True,
                "state": "running",
                "job_id": jid,
                "slot": slot,
                "done": 0,
                "total": len(gif_bytes),
                "kbps": 0.0,
                "message": f"Starting upload of {slot}.gif ({len(gif_bytes)/1024:.1f} KB)...",
                "error": "",
            }

        def _worker() -> None:
            try:
                rep = self.upload_gif(slot, gif_bytes, job_id=jid)
                self.upload_progress = {
                    "busy": False,
                    "state": "done",
                    "job_id": jid,
                    "slot": slot,
                    "done": len(gif_bytes),
                    "total": len(gif_bytes),
                    "kbps": self.upload_progress.get("kbps", 0.0),
                    "message": f"Installed {rep['n']}.gif ({rep['s']/1024:.1f} KB, CRC {rep['crc']})",
                    "error": "",
                }
            except Exception as exc:
                self.upload_progress = {
                    "busy": False,
                    "state": "error",
                    "job_id": jid,
                    "slot": slot,
                    "done": self.upload_progress.get("done", 0),
                    "total": len(gif_bytes),
                    "kbps": 0.0,
                    "message": f"Upload failed: {exc}",
                    "error": str(exc),
                }

        threading.Thread(target=_worker, name=f"knomi-upload-{jid}", daemon=True).start()
        return {"started": True, "job_id": jid, "slot": slot, "total": len(gif_bytes)}

    def start_restore_defaults(self, default_gifs_dir: pathlib.Path) -> dict[str, Any]:
        """Reset display settings to defaults and install the built-in default GIF pack asynchronously."""
        gif_files = sorted(default_gifs_dir.glob("*.gif")) if default_gifs_dir.is_dir() else []
        total_bytes = sum(f.stat().st_size for f in gif_files)
        with self._job_lock:
            if self.upload_progress.get("busy"):
                raise RuntimeError("An upload or restore is already in progress; please wait for it to finish.")
            self._job_seq += 1
            jid = self._job_seq
            self.upload_progress = {
                "busy": True,
                "state": "running",
                "job_id": jid,
                "slot": "defaults",
                "done": 0,
                "total": max(1, total_bytes),
                "kbps": 0.0,
                "message": "Resetting display config and installing default GIF pack...",
                "error": "",
            }

        def _worker() -> None:
            try:
                # 1. Reset config to defaults
                self.reset_config()
                # 2. Remove any non-default GIFs currently on flash
                cur = self.list_gifs(force=True)
                keep = {f.stem for f in gif_files}
                for entry in cur.get("files", []):
                    name = str(entry.get("n") or "")
                    if name and name not in keep:
                        try:
                            self.delete_gif(name)
                        except Exception:
                            pass
                # 3. Upload each built-in default GIF
                for idx, gf in enumerate(gif_files, start=1):
                    slot = gf.stem
                    prefix = f"[{idx}/{len(gif_files)}] "
                    self.upload_gif(slot, gf.read_bytes(), job_id=jid, label_prefix=prefix)
                self.invalidate_cache()
                self.upload_progress = {
                    "busy": False,
                    "state": "done",
                    "job_id": jid,
                    "slot": "defaults",
                    "done": max(1, total_bytes),
                    "total": max(1, total_bytes),
                    "kbps": 0.0,
                    "message": f"Restored default settings & installed {len(gif_files)} default GIFs!",
                    "error": "",
                }
            except Exception as exc:
                LOG.warning("Restore defaults failed: %s", exc)
                self.upload_progress = {
                    "busy": False,
                    "state": "error",
                    "job_id": jid,
                    "slot": "defaults",
                    "done": 0,
                    "total": max(1, total_bytes),
                    "kbps": 0.0,
                    "message": f"Restore failed: {exc}",
                    "error": str(exc),
                }

        threading.Thread(target=_worker, name=f"knomi-restore-{jid}", daemon=True).start()
        return {"started": True, "job_id": jid, "files": [f.stem for f in gif_files], "total": total_bytes}

    def start_install_pack(
        self,
        pack_dir: pathlib.Path,
        pack_name: str,
        clear_other: bool = True,
    ) -> dict[str, Any]:
        """Install an optional GIF pack asynchronously WITHOUT resetting user display settings."""
        gif_files = sorted(pack_dir.glob("*.gif")) if pack_dir.is_dir() else []
        if not gif_files:
            raise ValueError(f"GIF pack '{pack_name}' contains no .gif files")
        total_bytes = sum(f.stat().st_size for f in gif_files)
        with self._job_lock:
            if self.upload_progress.get("busy"):
                raise RuntimeError("An upload or restore is already in progress; please wait for it to finish.")
            self._job_seq += 1
            jid = self._job_seq
            self.upload_progress = {
                "busy": True,
                "state": "running",
                "job_id": jid,
                "slot": "pack",
                "done": 0,
                "total": max(1, total_bytes),
                "kbps": 0.0,
                "message": f"Installing GIF pack '{pack_name}'...",
                "error": "",
            }

        def _worker() -> None:
            try:
                if clear_other:
                    cur = self.list_gifs(force=True)
                    keep = {f.stem for f in gif_files}
                    for entry in cur.get("files", []):
                        name = str(entry.get("n") or "")
                        if name and name not in keep:
                            try:
                                self.delete_gif(name)
                            except Exception:
                                pass
                for idx, gf in enumerate(gif_files, start=1):
                    slot = gf.stem
                    prefix = f"[{idx}/{len(gif_files)}] "
                    self.upload_gif(slot, gf.read_bytes(), job_id=jid, label_prefix=prefix)
                self.invalidate_cache()
                self.upload_progress = {
                    "busy": False,
                    "state": "done",
                    "job_id": jid,
                    "slot": "pack",
                    "done": max(1, total_bytes),
                    "total": max(1, total_bytes),
                    "kbps": 0.0,
                    "message": f"Installed '{pack_name}' ({len(gif_files)} GIFs)!",
                    "error": "",
                }
            except Exception as exc:
                LOG.warning("Install pack '%s' failed: %s", pack_name, exc)
                self.upload_progress = {
                    "busy": False,
                    "state": "error",
                    "job_id": jid,
                    "slot": "pack",
                    "done": 0,
                    "total": max(1, total_bytes),
                    "kbps": 0.0,
                    "message": f"Pack install failed: {exc}",
                    "error": str(exc),
                }

        threading.Thread(target=_worker, name=f"knomi-pack-{jid}", daemon=True).start()
        return {"started": True, "job_id": jid, "pack": pack_name, "files": [f.stem for f in gif_files], "total": total_bytes}

    def start_flash_firmware(self, fw_bytes: bytes, filename: str = "firmware.bin") -> dict[str, Any]:
        """Flash an ESP32-S3 app0 .bin at 0x10000 via esptool (preserves LittleFS /gifs/ and /config.json)."""
        validate_esp32s3_firmware_bin(fw_bytes)
        esptool_cmd = find_esptool_cmd()
        if not esptool_cmd:
            raise RuntimeError("esptool is not installed on this host (expected .esptool-venv/bin/esptool or esptool in PATH)")
        if self.ser is None:
            raise RuntimeError("Bridge is running in --dry-run mode (no serial device)")

        total = len(fw_bytes)
        with self._job_lock:
            if self.upload_progress.get("busy"):
                raise RuntimeError("Another upload, restore, or flash job is already running.")
            self._job_seq += 1
            jid = self._job_seq
            self.upload_progress = {
                "busy": True,
                "state": "running",
                "job_id": jid,
                "slot": "firmware",
                "done": 0,
                "total": total,
                "kbps": 0.0,
                "message": f"Preparing to flash {filename} ({total/1024:.0f} KB)...",
                "error": "",
            }

        def _worker() -> None:
            tmp_path: Optional[str] = None
            t0 = time.monotonic()
            pct_re = re.compile(r"(\d+(?:\.\d+)?)\s*%")
            tail_lines: list[str] = []
            try:
                fd, tmp_path = tempfile.mkstemp(prefix="knomi_fw_", suffix=".bin")
                with os.fdopen(fd, "wb") as f:
                    f.write(fw_bytes)

                with self.serial_lock:
                    target_port = self.ser.active_port or self.ser._resolve_port()
                    if not target_port:
                        raise RuntimeError("KNOMI V2 USB serial port not found")
                    self.is_flashing = True
                    self.ser.close()

                time.sleep(0.25)
                cmd = [
                    *esptool_cmd,
                    "--chip", "esp32s3",
                    "--port", target_port,
                    "--baud", "460800",
                    "write-flash",
                    "--flash-mode", "dio",
                    "--flash-size", "16MB",
                    "0x10000", tmp_path,
                ]
                LOG.info("Starting Web UI firmware flash on %s: %s (%d B)", target_port, filename, total)
                self.upload_progress["message"] = f"Flashing {filename} on {target_port}..."

                proc = subprocess.Popen(
                    cmd,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    text=True,
                    bufsize=1,
                )
                assert proc.stdout is not None
                for raw_line in proc.stdout:
                    line = raw_line.strip()
                    if line:
                        tail_lines.append(line)
                        if len(tail_lines) > 10:
                            tail_lines.pop(0)
                    m = pct_re.search(line)
                    if m:
                        pct = max(0.0, min(100.0, float(m.group(1))))
                        done = int(round((pct / 100.0) * total))
                        dt = max(0.1, time.monotonic() - t0)
                        self.upload_progress = {
                            "busy": True,
                            "state": "running",
                            "job_id": jid,
                            "slot": "firmware",
                            "done": done,
                            "total": total,
                            "kbps": round((done / 1024.0) / dt, 1),
                            "message": f"Flashing {filename} ({pct:.0f}%)...",
                            "error": "",
                        }
                rc = proc.wait(timeout=120)
                if rc != 0:
                    detail = tail_lines[-1] if tail_lines else f"exit code {rc}"
                    raise RuntimeError(f"esptool failed ({rc}): {detail}")

                self.invalidate_cache()
                self.last_heartbeat = None
                self._seen_cfg_rev = None
                self.upload_progress = {
                    "busy": False,
                    "state": "done",
                    "job_id": jid,
                    "slot": "firmware",
                    "done": total,
                    "total": total,
                    "kbps": round((total / 1024.0) / max(0.1, time.monotonic() - t0), 1),
                    "message": f"Flashed {filename}! Display rebooting & reconnecting...",
                    "error": "",
                }
                LOG.info("Completed Web UI firmware flash of %s in %.1fs", filename, time.monotonic() - t0)
            except Exception as exc:
                LOG.warning("Web UI firmware flash failed: %s", exc)
                self.upload_progress = {
                    "busy": False,
                    "state": "error",
                    "job_id": jid,
                    "slot": "firmware",
                    "done": 0,
                    "total": total,
                    "kbps": 0.0,
                    "message": f"Flash failed: {exc}",
                    "error": str(exc),
                }
            finally:
                with self.serial_lock:
                    self.is_flashing = False
                if tmp_path and os.path.exists(tmp_path):
                    try:
                        os.unlink(tmp_path)
                    except OSError:
                        pass

        threading.Thread(target=_worker, name=f"knomi-flash-{jid}", daemon=True).start()
        return {"started": True, "job_id": jid, "slot": "firmware", "total": total}


def parse_args(argv: Optional[list[str]] = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Read-only Klipper UDS -> KNOMI V2 USB serial telemetry bridge"
    )
    parser.add_argument("--socket", default=None, help="Path to Klipper Unix socket (auto-detected if omitted)")
    parser.add_argument("--serial-port", default=None, help="Serial device path (e.g. /dev/serial/by-path/... or COM7)")
    parser.add_argument(
        "--serial-vid-pid",
        default="1a86:7522",
        help="Auto-discover Linux serial device matching VID:PID when --serial-port is omitted (default: 1a86:7522)",
    )
    parser.add_argument("--baud", type=int, default=115200, help="Serial baud rate (default: 115200)")
    parser.add_argument("--hz", type=float, default=2.0, help="Active telemetry frame rate in Hz (default: 2.0)")
    parser.add_argument(
        "--lite",
        action="store_true",
        help="Skip motion_report and toolhead subscriptions to minimize Klipper JSON overhead on low-power hosts",
    )
    parser.add_argument("--backlight", type=int, default=None, help="Optional AW9364 backlight override (1..16)")
    parser.add_argument("--web-host", default="0.0.0.0", help="Embedded Config Studio bind host (default: 0.0.0.0)")
    parser.add_argument("--web-port", type=int, default=0, help="Enable embedded Config Studio Web UI on this port (e.g. 6969; 0 disables)")
    parser.add_argument(
        "--read-only",
        action="store_true",
        help="Disable touchscreen Klipper G-code control (monitor-only mode; default allows allowlisted touch controls)",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Read Klipper UDS and print telemetry to stdout without opening any serial port",
    )
    parser.add_argument(
        "--emit-frames",
        action="store_true",
        help="With --dry-run, print exact @K1,...*XXXX wire frames to stdout (flush per line)",
    )
    parser.add_argument("--max-frames", type=int, default=0, help="Stop after N frames (0 = run forever)")
    parser.add_argument("--duration", type=float, default=0.0, help="Stop after S seconds (0 = run forever)")
    parser.add_argument("--verbose", action="store_true", help="Enable debug logging (including @K1R heartbeats)")
    return parser.parse_args(argv)


def _quick_state_sig(
    status: dict[str, dict[str, Any]],
    uds_connected: bool,
    chamber_obj: Optional[str],
    control_enabled: bool,
) -> tuple[Any, ...]:
    if not uds_connected:
        return ("offline", "disconnected", "", 0.0, 0.0, None, False, control_enabled)
    ps = status.get("print_stats", {})
    wh = status.get("webhooks", {})
    ext = status.get("extruder", {})
    bed = status.get("heater_bed", {})
    km = status.get("gcode_macro _KNOMI_STATUS", {})
    act = ""
    if isinstance(km, dict):
        for key in ("homing", "probing", "qgling", "heating_nozzle", "heating_bed"):
            if km.get(key):
                act = key
                break
    ctg = None
    if chamber_obj:
        chm = status.get(chamber_obj, {})
        if isinstance(chm, dict) and "target" in chm:
            ctg = round(_safe_float(chm.get("target"), 0.0), 1)
    return (
        str(ps.get("state") or "standby").lower()[:15],
        str(wh.get("state") or "ready").lower()[:15],
        act,
        round(_safe_float(ext.get("target"), 0.0), 1),
        round(_safe_float(bed.get("target"), 0.0), 1),
        ctg,
        bool(ext.get("can_extrude", False)),
        control_enabled,
    )


def main(argv: Optional[list[str]] = None) -> int:
    args = parse_args(argv)
    logging.basicConfig(
        level=logging.DEBUG if args.verbose else logging.INFO,
        format="%(asctime)s [%(levelname)s] %(message)s",
        stream=sys.stderr,
    )

    stop_requested = False

    def _on_signal(signum: int, _frame: Any) -> None:
        nonlocal stop_requested
        LOG.info("Received signal %d; shutting down cleanly...", signum)
        stop_requested = True

    signal.signal(signal.SIGINT, _on_signal)
    if hasattr(signal, "SIGTERM"):
        signal.signal(signal.SIGTERM, _on_signal)

    uds = KlipperUDSClient(args.socket, lite=args.lite)
    ser = None if args.dry_run else NonResettingSerial(args.serial_port, args.serial_vid_pid, args.baud)
    ctrl = BridgeController(uds, ser, allow_control=not args.read_only)

    web_server = None
    studio_host_url: Optional[str] = None
    if args.web_port > 0 and not args.dry_run:
        from knomi_studio import start_embedded_web_server

        web_server = start_embedded_web_server(ctrl, host=args.web_host, port=args.web_port)
        LOG.info("Embedded Knomi-USB Config Studio Web UI listening on http://%s:%d", args.web_host, args.web_port)
        short_host = socket.gethostname().split(".")[0] or "localhost"
        studio_host_url = f"{short_host}.local:{args.web_port}"

    active_period = 1.0 / max(args.hz, 0.5)
    idle_period = 1.0 / IDLE_TX_HZ
    start_t = time.monotonic()
    next_tx = start_t
    seq = 0
    was_serial_open = False
    last_sent_sig: Optional[tuple[Any, ...]] = None

    try:
        while not stop_requested:
            now = time.monotonic()
            if args.duration > 0 and (now - start_t) >= args.duration:
                break
            if args.max_frames > 0 and seq >= args.max_frames:
                break

            uds.ensure_connected(now)
            if ser is not None and not ctrl.is_flashing:
                with ctrl.serial_lock:
                    if not ctrl.is_flashing:
                        opened = ser.ensure_open(now)
                        if opened != was_serial_open:
                            ctrl.invalidate_cache()
                            was_serial_open = opened

            if ctrl.is_flashing:
                time.sleep(0.1)
                continue

            rfds: list[int] = []
            uds_fd = uds.fileno()
            if uds_fd is not None:
                rfds.append(uds_fd)
            ser_fd = ser.fileno() if ser is not None else None
            if ser_fd is not None:
                rfds.append(ser_fd)

            wait_s = max(0.0, next_tx - now)
            needs_pyser_poll = ser is not None and ser.is_open and ser_fd is None
            if needs_pyser_poll:
                wait_s = min(0.05, wait_s)
            else:
                wait_s = min(2.0 if rfds else 0.25, wait_s)

            rlist: list[int] = []
            if rfds:
                try:
                    rlist, _, _ = select.select(rfds, [], [], wait_s)
                except (OSError, ValueError):
                    rlist = []
            elif wait_s > 0:
                time.sleep(wait_s)

            uds_changed = False
            if uds_fd is not None and uds_fd in rlist:
                uds_changed = uds.drain_readable()

            if ser is not None and not ctrl.is_flashing:
                should_read_ser = (ser_fd is not None and ser_fd in rlist) or needs_pyser_poll
                if should_read_ser:
                    with ctrl.serial_lock:
                        if not ctrl.is_flashing and ser.is_open:
                            for rx_line in ser.read_lines():
                                hb = parse_prefixed_reply(rx_line, "@K1R")
                                if hb:
                                    ctrl.note_heartbeat(hb)
                                    LOG.debug("KNOMI heartbeat: %s", rx_line)
                                    continue
                                act_req = parse_prefixed_reply(rx_line, "@K1A")
                                if act_req:
                                    ctrl.handle_device_action_async(act_req)

            if ctrl.is_flashing:
                next_tx = time.monotonic() + 0.1
                continue

            now = time.monotonic()
            has_prev = ctrl.has_active_preview(now)
            quick_sig = (
                _quick_state_sig(uds.status, uds.connected, uds.chamber_object, ctrl.control_enabled)
                if (uds_changed or now >= next_tx)
                else last_sent_sig
            )
            urgent = (has_prev and (now >= next_tx - 0.5)) or (uds_changed and quick_sig != last_sent_sig)

            if now >= next_tx or urgent:
                if uds.connected and not uds.subscribed and (now - start_t) < 1.0:
                    next_tx = now + 0.05
                    continue

                preview = ctrl.active_preview(now) if has_prev else None
                if preview is not None:
                    candidate = preview
                else:
                    caps = ctrl.get_capabilities()
                    send_host = studio_host_url if (studio_host_url and ((seq + 1) <= 3 or (seq + 1) % 5 == 0)) else None
                    candidate = build_telemetry_payload(
                        uds.status,
                        seq=seq + 1,
                        uds_connected=uds.connected,
                        backlight=args.backlight,
                        chamber_obj=uds.chamber_object,
                        caps_mask=caps["mask"],
                        host_url=send_host,
                    )

                seq += 1
                candidate["seq"] = seq
                ctrl.last_payload = candidate
                last_sent_sig = quick_sig
                frame = encode_frame(candidate)

                if args.dry_run:
                    if args.emit_frames:
                        sys.stdout.write(frame.decode("ascii"))
                    else:
                        sys.stdout.write(
                            f"seq={candidate['seq']:04d} st={candidate['st']:<9s} ks={candidate['ks']:<12s} "
                            f"noz={candidate['nt']:5.1f}/{candidate['ntg']:5.1f}C "
                            f"bed={candidate['bt']:5.1f}/{candidate['btg']:5.1f}C "
                            f"pr={candidate['pr']*100:5.1f}% v={candidate['v']:5.1f} "
                            f"ev={candidate['ev']:+5.1f} a={candidate['a']:.0f}\n"
                        )
                    sys.stdout.flush()
                    next_tx = now + active_period
                elif ser is not None:
                    with ctrl.serial_lock:
                        if ser.is_open:
                            ser.write_frame(frame)
                    # Adaptive TX pacing: 4 Hz active / 1.25 Hz idle
                    use_fast = (preview is not None) or is_printer_active(candidate)
                    next_tx = now + (active_period if use_fast else idle_period)
                else:
                    next_tx = now + active_period
    finally:
        if web_server is not None:
            try:
                web_server.server_close()
            except Exception:
                pass
        uds.close()
        if ser is not None:
            with ctrl.serial_lock:
                ser.close()

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
