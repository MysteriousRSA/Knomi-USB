#!/usr/bin/env python3
"""Knomi-USB Config Studio — Browser-based USB-C UI with interactive 240x240 display simulator.

Works in TWO modes:
1. Embedded inside `knomi_usb_bridge.py --web-port 6969` on the Linux Klipper host
   (shares the live serial port seamlessly with zero contention & live Klipper telemetry).
2. Standalone (`python knomi_studio.py --port 6969`) on Windows/Linux for bench setup.
"""

from __future__ import annotations

import argparse
import base64
import json
import logging
import threading
import urllib.parse
import webbrowser
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any, Optional

LOG = logging.getLogger("knomi_studio")

from knomi_gifs import (
    CANONICAL_SLOTS,
    KnomiUsbClient,
    extract_gif_bytes,
    list_serial_ports,
    normalize_slot_name,
)


PREVIEW_PRESETS: dict[str, dict[str, Any]] = {
    "standby": {"st": "standby", "ks": "ready", "nt": 32.0, "ntg": 0.0, "bt": 29.0, "btg": 0.0, "pr": 0.0, "v": 0.0, "ev": 0.0, "a": 12000, "fu": 0.0},
    "homing": {"st": "standby", "ks": "ready", "act": "homing", "nt": 45.0, "ntg": 0.0, "bt": 40.0, "btg": 0.0, "pr": 0.0, "v": 100.0, "ev": 0.0, "a": 8000, "fu": 0.0},
    "probing": {"st": "standby", "ks": "ready", "act": "probing", "nt": 150.0, "ntg": 150.0, "bt": 60.0, "btg": 60.0, "pr": 0.0, "v": 50.0, "ev": 0.0, "a": 8000, "fu": 0.0},
    "qgling": {"st": "standby", "ks": "ready", "act": "qgling", "nt": 150.0, "ntg": 150.0, "bt": 60.0, "btg": 60.0, "pr": 0.0, "v": 80.0, "ev": 0.0, "a": 8000, "fu": 0.0},
    "heating_nozzle": {"st": "standby", "ks": "ready", "act": "heating_nozzle", "nt": 168.0, "ntg": 220.0, "bt": 60.0, "btg": 60.0, "pr": 0.0, "v": 0.0, "ev": 0.0, "a": 12000, "fu": 0.0},
    "heating_bed": {"st": "standby", "ks": "ready", "act": "heating_bed", "nt": 42.0, "ntg": 0.0, "bt": 48.0, "btg": 80.0, "pr": 0.0, "v": 0.0, "ev": 0.0, "a": 12000, "fu": 0.0},
    "printing": {"st": "printing", "ks": "ready", "nt": 220.2, "ntg": 220.0, "bt": 60.0, "btg": 60.0, "pr": 0.62, "v": 235.0, "ev": 14.2, "a": 15000, "fu": 4820.0},
    "paused": {"st": "paused", "ks": "ready", "nt": 215.0, "ntg": 220.0, "bt": 60.0, "btg": 60.0, "pr": 0.62, "v": 0.0, "ev": 0.0, "a": 15000, "fu": 4820.0},
    "complete": {"st": "complete", "ks": "ready", "nt": 180.0, "ntg": 0.0, "bt": 52.0, "btg": 0.0, "pr": 1.0, "v": 0.0, "ev": 0.0, "a": 12000, "fu": 7850.0},
    "error": {"st": "error", "ks": "shutdown", "nt": 35.0, "ntg": 0.0, "bt": 30.0, "btg": 0.0, "pr": 0.0, "v": 0.0, "ev": 0.0, "a": 0, "fu": 0.0},
}


class StandaloneBackend:
    """Direct USB-C backend when running `knomi_studio.py` standalone."""

    def __init__(self) -> None:
        self.embedded = False
        self.lock = threading.RLock()
        self.client: Optional[KnomiUsbClient] = None
        self.port: Optional[str] = None
        self.preview_seq = 0
        self.upload_progress: dict[str, Any] = {"busy": False, "slot": "", "done": 0, "total": 0, "kbps": 0.0}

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
            if self.client is None or not self.client.is_open:
                return {
                    "embedded": False,
                    "connected": False,
                    "port": None,
                    "ports": ports,
                    "slots": list(CANONICAL_SLOTS),
                    "upload": dict(self.upload_progress),
                }
            return {
                "embedded": False,
                "connected": True,
                "port": self.port,
                "ports": ports,
                "slots": list(CANONICAL_SLOTS),
                "config": self.client.get_config(),
                "gifs": self.client.list_gifs(),
                "heartbeat": self.client.last_heartbeat,
                "upload": dict(self.upload_progress),
            }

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

    def upload_gif(self, slot: str, gif_bytes: bytes) -> dict[str, Any]:
        import time

        t0 = time.monotonic()
        total = len(gif_bytes)

        def _cb(done: int, tot: int) -> None:
            dt = max(0.05, time.monotonic() - t0)
            self.upload_progress = {
                "busy": True,
                "slot": slot,
                "done": done,
                "total": tot,
                "kbps": round((done / 1024.0) / dt, 1),
            }

        self.upload_progress = {"busy": True, "slot": slot, "done": 0, "total": total, "kbps": 0.0}
        try:
            with self.lock:
                return self._require().upload_gif(slot, gif_bytes, progress_cb=_cb)
        finally:
            self.upload_progress = {"busy": False, "slot": "", "done": 0, "total": 0, "kbps": 0.0}

    def delete_gif(self, slot: str) -> dict[str, Any]:
        with self.lock:
            return self._require().delete_gif(slot)


class EmbeddedBridgeBackend:
    """Adapter used when the Web UI runs inside `knomi_usb_bridge.py` on the Linux Klipper host."""

    def __init__(self, ctrl: Any) -> None:
        self.embedded = True
        self.ctrl = ctrl

    def connect(self, port: str) -> dict[str, Any]:
        return self.snapshot(force=True)

    def disconnect(self) -> None:
        return None

    def telemetry(self) -> dict[str, Any]:
        ser = self.ctrl.ser
        uds = self.ctrl.uds
        return {
            "embedded": True,
            "connected": bool(ser is not None and ser.is_open),
            "port": ser.active_port if (ser and ser.is_open) else (ser.configured_port or (ser.vid_pid if ser else None)),
            "heartbeat": self.ctrl.last_heartbeat,
            "upload": dict(self.ctrl.upload_progress),
            "klipper": {
                "connected": uds.connected,
                "socket": uds.active_path or uds.configured_path,
                "app": uds.info.get("app", "Klipper"),
                "hostname": uds.info.get("hostname", ""),
                "version": uds.info.get("software_version", ""),
                "telemetry": self.ctrl.last_payload,
            },
        }

    def snapshot(self, force: bool = False) -> dict[str, Any]:
        out = self.telemetry()
        out["ports"] = []
        out["slots"] = list(CANONICAL_SLOTS)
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

    def preview(self, preset: str) -> dict[str, Any]:
        if preset not in PREVIEW_PRESETS:
            raise ValueError(f"Unknown preview preset: {preset}")
        self.ctrl.set_preview(PREVIEW_PRESETS[preset], duration=8.0)
        return {"ok": 1, "preset": preset, "duration": 8.0}

    def clear_preview(self) -> dict[str, Any]:
        self.ctrl.clear_preview()
        return {"ok": 1}

    def upload_gif(self, slot: str, gif_bytes: bytes) -> dict[str, Any]:
        return self.ctrl.upload_gif(slot, gif_bytes)

    def delete_gif(self, slot: str) -> dict[str, Any]:
        return self.ctrl.delete_gif(slot)


HTML_PAGE = r"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width, initial-scale=1" />
<title>Knomi-USB Config Studio</title>
<style>
  :root {
    --bg: #0b0d12;
    --panel: #141720;
    --border: #252a38;
    --text: #f1f5f9;
    --muted: #94a3b8;
    --accent: #c02f30;
    --gold: #ffd164;
    --ok: #22c55e;
  }
  * { box-sizing: border-box; }
  body {
    margin: 0; font-family: system-ui, -apple-system, Segoe UI, Roboto, sans-serif;
    background: var(--bg); color: var(--text); padding: 18px;
  }
  .wrap { max-width: 1180px; margin: 0 auto; }
  header {
    display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between;
    gap: 12px; padding: 14px 18px; background: var(--panel);
    border: 1px solid var(--border); border-radius: 14px; margin-bottom: 14px;
  }
  h1 { margin: 0; font-size: 19px; display: flex; align-items: center; gap: 10px; }
  .dot { width: 10px; height: 10px; border-radius: 50%; background: #ef4444; display: inline-block; }
  .dot.on { background: var(--ok); box-shadow: 0 0 8px var(--ok); }
  .row { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; }
  select, input[type="text"], button {
    background: #1c2130; color: var(--text); border: 1px solid var(--border);
    border-radius: 8px; padding: 7px 11px; font-size: 13px;
  }
  button { cursor: pointer; font-weight: 600; transition: .15s; }
  button:hover { border-color: #475569; background: #252b3d; }
  button.primary { background: var(--accent); border-color: var(--accent); color: #fff; }
  button.primary:hover { filter: brightness(1.12); }
  button.danger { background: #3b1418; border-color: #7f1d1d; color: #fca5a5; }
  button.active-tab { border-color: var(--gold); color: var(--gold); background: #221d14; }
  button:disabled { opacity: .45; cursor: not-allowed; }
  .klipper-banner {
    display: none; align-items: center; justify-content: space-between; flex-wrap: wrap; gap: 10px;
    padding: 10px 16px; background: #101522; border: 1px solid var(--border); border-radius: 12px; margin-bottom: 16px;
    font-size: 13px;
  }
  .grid { display: grid; grid-template-columns: 330px 1fr 1fr; gap: 16px; align-items: start; }
  @media (max-width: 1080px) { .grid { grid-template-columns: 1fr 1fr; } }
  @media (max-width: 720px) { .grid { grid-template-columns: 1fr; } }
  .card {
    background: var(--panel); border: 1px solid var(--border);
    border-radius: 14px; padding: 16px;
  }
  .card h2 { margin: 0 0 12px; font-size: 15px; color: var(--gold); letter-spacing: .3px; }
  .field { display: flex; align-items: center; justify-content: space-between; margin: 9px 0; gap: 10px; }
  .field label { font-size: 13px; color: var(--muted); }
  .colors { display: grid; grid-template-columns: repeat(2, 1fr); gap: 8px; }
  .color-box {
    display: flex; align-items: center; justify-content: space-between;
    background: #10131b; border: 1px solid var(--border); border-radius: 10px; padding: 6px 10px; font-size: 13px;
  }
  input[type="color"] { width: 32px; height: 26px; border: none; background: transparent; cursor: pointer; }
  .presets { display: flex; flex-wrap: wrap; gap: 6px; margin-bottom: 10px; }
  .swatch {
    display: inline-flex; align-items: center; gap: 6px; padding: 5px 9px;
    border-radius: 999px; font-size: 12px; background: #10131b; border: 1px solid var(--border);
  }
  .swatch span { width: 11px; height: 11px; border-radius: 50%; display: inline-block; }
  .slot-list { display: flex; flex-direction: column; gap: 7px; margin-top: 10px; }
  .slot-row {
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
    padding: 8px 10px; background: #10131b; border: 1px solid var(--border); border-radius: 10px;
  }
  .slot-name { font-weight: 600; font-size: 13px; }
  .slot-meta { font-size: 12px; color: var(--muted); }
  .pill { font-size: 11px; padding: 2px 7px; border-radius: 999px; background: #1e293b; color: var(--muted); }
  .pill.installed { background: #14532d; color: #86efac; }
  .bar { width: 100%; height: 8px; background: #1e293b; border-radius: 4px; overflow: hidden; margin: 8px 0; }
  .bar > div { height: 100%; background: var(--accent); transition: width .15s; }
  .bezel-wrap { display: flex; flex-direction: column; align-items: center; gap: 12px; }
  .bezel {
    width: 264px; height: 264px; border-radius: 50%;
    background: radial-gradient(circle at 30% 25%, #2a2f3a, #0e1015 70%);
    padding: 12px; box-shadow: 0 12px 32px rgba(0,0,0,.65), inset 0 0 0 2px #333947;
    display: flex; align-items: center; justify-content: center; cursor: pointer; position: relative;
  }
  .screen-clip {
    width: 240px; height: 240px; border-radius: 50%; overflow: hidden; position: relative;
    background: #000; box-shadow: inset 0 0 14px rgba(0,0,0,.8);
  }
  #simCanvas { width: 240px; height: 240px; display: block; transition: transform .2s ease; }
  #gifPreviewImg {
    position: absolute; inset: 0; width: 240px; height: 240px; object-fit: contain;
    display: none; pointer-events: none;
  }
  .unsaved-badge {
    font-size: 11px; padding: 2px 8px; border-radius: 999px;
    background: #78350f; color: #fde68a; display: none;
  }
  .toast {
    position: fixed; bottom: 18px; right: 18px; background: #1e293b; border: 1px solid var(--border);
    padding: 10px 14px; border-radius: 10px; font-size: 13px; display: none; max-width: 380px; z-index: 50;
  }
  input[type="range"] { width: 145px; accent-color: var(--accent); }
</style>
</head>
<body>
<div class="wrap">
  <header>
    <h1><span id="connDot" class="dot"></span> Knomi-USB Config Studio <span id="unsavedBadge" class="unsaved-badge">Unsaved edits</span></h1>
    <div id="portControls" class="row">
      <select id="portSelect"></select>
      <button onclick="loadFullState(true)">Refresh</button>
      <button id="btnConnect" class="primary" onclick="toggleConnect()">Connect USB-C</button>
    </div>
    <div id="hwInfo" class="slot-meta">Checking...</div>
  </header>

  <div id="klipperBanner" class="klipper-banner">
    <div id="klipperInfo">Klipper UDS: --</div>
    <div id="klipperTelem" class="slot-meta">--</div>
  </div>

  <div class="grid">
    <!-- Column 1: Interactive Live Display Simulator -->
    <div class="card">
      <h2>Interactive Display Preview</h2>
      <div class="bezel-wrap">
        <div class="bezel" title="Click screen to cycle pages (simulates touch tap)" onclick="cycleSimPage()">
          <div class="screen-clip" id="screenClip">
            <canvas id="simCanvas" width="240" height="240"></canvas>
            <img id="gifPreviewImg" alt="Local GIF preview" />
          </div>
        </div>
        <div class="slot-meta" style="text-align:center;">Live browser preview of your edits before applying. Click round display to cycle pages.</div>
        <div class="row" style="justify-content:center;">
          <button id="tabP0" class="active-tab" onclick="setSimPage(0)">Auto</button>
          <button id="tabP1" onclick="setSimPage(1)">Temps</button>
          <button id="tabP2" onclick="setSimPage(2)">Pro</button>
        </div>
        <div class="field" style="width:100%; margin:4px 0;">
          <label>Simulate State</label>
          <select id="simStateSel" onchange="onSimStateChange()">
            <option value="standby">Standby (Eyes / GIF)</option>
            <option value="heating_nozzle">Heating Nozzle</option>
            <option value="heating_bed">Heating Bed</option>
            <option value="printing" selected>Printing (62%)</option>
            <option value="paused">Paused</option>
            <option value="complete">Complete</option>
            <option value="error">Shutdown / Error</option>
            <option value="stale">Stale (&gt;1.5 s)</option>
          </select>
        </div>
        <div class="row" style="width:100%; justify-content:center;">
          <button id="btnPushPreview" onclick="pushSelectedPreview()">Preview on Physical Screen (8s)</button>
          <button id="btnLiveKlipper" onclick="clearPreview()" style="display:none;">Back to Live Klipper</button>
        </div>
      </div>
    </div>

    <!-- Column 2: Theme & Display Settings -->
    <div class="card">
      <h2>Theme &amp; Display Settings</h2>
      <div class="presets">
        <button class="swatch" onclick="applyPreset('#C02F30','#FFD164','#38BDF8','#000000')"><span style="background:#C02F30"></span>Classic Crimson</button>
        <button class="swatch" onclick="applyPreset('#E11D48','#F8FAFC','#38BDF8','#000000')"><span style="background:#E11D48"></span>Ruby</button>
        <button class="swatch" onclick="applyPreset('#06B6D4','#FDE047','#818CF8','#000000')"><span style="background:#06B6D4"></span>Cyber Cyan</button>
        <button class="swatch" onclick="applyPreset('#22C55E','#BBF7D0','#38BDF8','#000000')"><span style="background:#22C55E"></span>Matrix</button>
        <button class="swatch" onclick="applyPreset('#F59E0B','#FEF08A','#FB7185','#000000')"><span style="background:#F59E0B"></span>Amber</button>
        <button class="swatch" onclick="applyPreset('#A855F7','#F0ABFC','#38BDF8','#000000')"><span style="background:#A855F7"></span>Ultraviolet</button>
      </div>

      <div class="colors">
        <div class="color-box"><span>Accent</span><input type="color" id="cAccent" value="#C02F30" oninput="onDraftEdit()" /></div>
        <div class="color-box"><span>Values</span><input type="color" id="cValue" value="#FFD164" oninput="onDraftEdit()" /></div>
        <div class="color-box"><span>Bed</span><input type="color" id="cBed" value="#38BDF8" oninput="onDraftEdit()" /></div>
        <div class="color-box"><span>Background</span><input type="color" id="cBg" value="#000000" oninput="onDraftEdit()" /></div>
      </div>

      <div class="field">
        <label>Live Backlight (<span id="lblBl">16</span>/16)</label>
        <input type="range" id="rBl" min="1" max="16" value="16" oninput="document.getElementById('lblBl').textContent=this.value; onDraftEdit()" />
      </div>
      <div class="field">
        <label>Stale Backlight (<span id="lblStaleBl">10</span>/16)</label>
        <input type="range" id="rStaleBl" min="1" max="16" value="10" oninput="document.getElementById('lblStaleBl').textContent=this.value; onDraftEdit()" />
      </div>
      <div class="field">
        <label>Screen Rotation</label>
        <select id="selRot" onchange="onDraftEdit()">
          <option value="0">0° (Default)</option>
          <option value="1">90°</option>
          <option value="2">180°</option>
          <option value="3">270°</option>
        </select>
      </div>
      <div class="field">
        <label>Default Boot Page</label>
        <select id="selPage" onchange="setSimPage(Number(this.value)); onDraftEdit()">
          <option value="0">Page 0 — Auto (GIFs / Eyes / Print)</option>
          <option value="1">Page 1 — Temp Cards</option>
          <option value="2">Page 2 — Pro Telemetry</option>
        </select>
      </div>
      <div class="field">
        <label><input type="checkbox" id="chkUseGifs" checked onchange="onDraftEdit()" /> Play installed GIFs on Auto page</label>
      </div>
      <div class="field">
        <label><input type="checkbox" id="chkGifTemps" checked onchange="onDraftEdit()" /> Show N/B temps below standby GIF</label>
      </div>
      <div class="field">
        <label><input type="checkbox" id="chkPrintGif" onchange="onDraftEdit()" /> Use printing.gif instead of 360° % gauge</label>
      </div>

      <div class="row" style="margin-top:14px;">
        <button class="primary" onclick="saveConfig()">Apply &amp; Save to Display</button>
        <button class="danger" onclick="resetConfig()">Reset Defaults</button>
      </div>
    </div>

    <!-- Column 3: GIF Pack Manager -->
    <div class="card">
      <h2>Animated GIF Pack Manager</h2>
      <div class="slot-meta">
        Upload any standard <code>240×240 .gif</code> (or LVGL <code>.c</code> GIF array) to a state slot over USB-C. Stored in 6.8 MB LittleFS flash and decoded in 8 MB PSRAM. Empty slots automatically use the vector UI.
      </div>
      <div class="bar"><div id="fsBar" style="width:0%"></div></div>
      <div id="fsText" class="slot-meta">Flash storage: --</div>
      <div id="upBarWrap" style="display:none; margin-top:8px;">
        <div class="bar"><div id="upBar" style="width:0%; background:#22c55e;"></div></div>
      </div>
      <div id="uploadMsg" class="slot-meta" style="color:var(--gold); margin-top:4px; min-height:18px;"></div>
      <div class="slot-list" id="slotList"></div>
    </div>
  </div>
</div>

<input type="file" id="filePicker" accept=".gif,.c" style="display:none" />
<div id="toast" class="toast"></div>

<script>
let connected = false;
let embedded = false;
let pendingSlot = null;
let dirty = false;
let simPage = 0;
let localGifUrl = null;
let installedGifs = {};

function toast(msg) {
  const el = document.getElementById('toast');
  el.textContent = msg;
  el.style.display = 'block';
  clearTimeout(window._tt);
  window._tt = setTimeout(() => el.style.display = 'none', 3400);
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

function getDraft() {
  return {
    accent: document.getElementById('cAccent').value,
    value: document.getElementById('cValue').value,
    bed: document.getElementById('cBed').value,
    bg: document.getElementById('cBg').value,
    brightness: Number(document.getElementById('rBl').value),
    stale_brightness: Number(document.getElementById('rStaleBl').value),
    rotation: Number(document.getElementById('selRot').value),
    default_page: Number(document.getElementById('selPage').value),
    use_gifs: document.getElementById('chkUseGifs').checked,
    gif_temps: document.getElementById('chkGifTemps').checked,
    print_gif: document.getElementById('chkPrintGif').checked,
  };
}

function setDirty(flag) {
  dirty = flag;
  document.getElementById('unsavedBadge').style.display = dirty ? 'inline-block' : 'none';
}

function onDraftEdit() {
  setDirty(true);
  drawSimulator();
}

function applyPreset(acc, val, bed, bg) {
  document.getElementById('cAccent').value = acc;
  document.getElementById('cValue').value = val;
  document.getElementById('cBed').value = bed;
  document.getElementById('cBg').value = bg;
  onDraftEdit();
}

function setSimPage(p) {
  simPage = ((p % 3) + 3) % 3;
  for (let i = 0; i < 3; i++) {
    document.getElementById('tabP' + i).className = (i === simPage) ? 'active-tab' : '';
  }
  drawSimulator();
}

function cycleSimPage() {
  setSimPage((simPage + 1) % 3);
}

function onSimStateChange() {
  if (localGifUrl) {
    URL.revokeObjectURL(localGifUrl);
    localGifUrl = null;
    document.getElementById('gifPreviewImg').style.display = 'none';
  }
  drawSimulator();
}

function hexDim(hex, scale) {
  const n = parseInt(hex.replace('#',''), 16);
  const r = Math.round(((n >> 16) & 255) * scale);
  const g = Math.round(((n >> 8) & 255) * scale);
  const b = Math.round((n & 255) * scale);
  return `rgb(${r},${g},${b})`;
}

// Interactive 240x240 Canvas Simulator matching firmware ui.cpp
function drawSimulator() {
  const cfg = getDraft();
  const st = document.getElementById('simStateSel').value;
  const isStale = (st === 'stale');
  const canvas = document.getElementById('simCanvas');
  const ctx = canvas.getContext('2d');
  const now = performance.now();

  // Rotation & brightness visual simulation
  const deg = cfg.rotation * 90;
  canvas.style.transform = `rotate(${deg}deg)`;
  const gifImg = document.getElementById('gifPreviewImg');
  gifImg.style.transform = `rotate(${deg}deg)`;
  const activeBl = isStale ? cfg.stale_brightness : cfg.brightness;
  document.getElementById('screenClip').style.filter = `brightness(${0.35 + (activeBl / 16) * 0.65})`;

  // Background
  ctx.fillStyle = cfg.bg;
  ctx.fillRect(0, 0, 240, 240);

  const accDk = hexDim(cfg.accent, 0.25);
  const bedDk = hexDim(cfg.bed, 0.25);
  const cardBg = (cfg.bg.toLowerCase() === '#000000') ? '#141215' : hexDim(cfg.bg, 0.75);
  const muted = '#8A8F99';

  const drawArc = (r, lw, startDeg, endDeg, pct, trackCol, indCol, opa = 1) => {
    const toRad = d => (d * Math.PI) / 180;
    ctx.save();
    ctx.lineCap = 'round';
    ctx.lineWidth = lw;
    ctx.strokeStyle = trackCol;
    ctx.beginPath();
    ctx.arc(120, 120, r, toRad(startDeg), toRad(endDeg));
    ctx.stroke();
    if (pct > 0) {
      ctx.globalAlpha = opa;
      ctx.strokeStyle = indCol;
      ctx.beginPath();
      ctx.arc(120, 120, r, toRad(startDeg), toRad(startDeg + (endDeg - startDeg) * pct));
      ctx.stroke();
    }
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

  const drawRoundRect = (x, y, w, h, r, fill, stroke = null, lw = 2) => {
    ctx.beginPath();
    ctx.roundRect(x, y, w, h, r);
    if (fill) { ctx.fillStyle = fill; ctx.fill(); }
    if (stroke) { ctx.strokeStyle = stroke; ctx.lineWidth = lw; ctx.stroke(); }
  };

  const showingLocalGif = !!(localGifUrl && simPage === 0);
  gifImg.style.display = showingLocalGif ? 'block' : 'none';

  if (simPage === 0) {
    if (showingLocalGif) {
      if (cfg.gif_temps) drawText('N 32°   B 29°', 120, 212, 13, muted, 600);
    } else if (st === 'printing') {
      drawArc(104, 16, -90, 270, 0.62, accDk, cfg.accent);
      drawText('62%', 120, 84, 46, cfg.value, 700);
      // 3 vertical motion bars
      const bars = [
        { x: 87, h: 32, col: cfg.accent },
        { x: 113, h: 24, col: '#4ADE80' },
        { x: 139, h: 30, col: cfg.value },
      ];
      bars.forEach(b => {
        drawRoundRect(b.x, 118, 14, 42, 7, '#241B1C');
        drawRoundRect(b.x, 160 - b.h, 14, b.h, 7, b.col);
      });
      drawText('SPD   EXT   ACC', 120, 172, 11, muted, 600);
      drawText('N 220°   B 60°', 120, 198, 13, '#F8FAFC', 600);
    } else if (st === 'heating_nozzle' || st === 'heating_bed') {
      const noz = (st === 'heating_nozzle');
      const col = noz ? cfg.accent : cfg.bed;
      const dk  = noz ? accDk : bedDk;
      const ratio = noz ? 168 / 220 : 48 / 80;
      drawArc(104, 16, -90, 270, ratio, dk, col);
      drawText(noz ? '168°' : '48°', 120, 62, 32, cfg.value, 700);
      drawText(noz ? 'HEATING NOZZLE' : 'HEATING BED', 120, 98, 11, muted, 600);
      drawRoundRect(53, 116, 134, 24, 12, dk);
      const grad = ctx.createLinearGradient(53, 0, 187, 0);
      grad.addColorStop(0, col); grad.addColorStop(1, cfg.value);
      drawRoundRect(53, 116, Math.round(134 * ratio), 24, 12, grad);
      drawText(noz ? '/ 220°' : '/ 80°', 120, 184, 22, '#F8FAFC', 600);
    } else {
      const pulse = 0.65 + 0.35 * Math.sin(now * 0.0024);
      const isErr = (st === 'error'), isDone = (st === 'complete'), isPaused = (st === 'paused');
      const ringCol = isStale ? '#F59E0B' : (isErr ? '#EF4444' : (isDone ? '#22C55E' : (isPaused ? '#F59E0B' : cfg.accent)));
      const ringDk  = isStale ? '#3B2306' : (isDone ? '#0B2E19' : (isPaused ? '#3B2306' : accDk));
      drawArc(104, 16, -90, 270, isPaused ? 0.62 : 1.0, ringDk, ringCol, isStale ? 0.5 : pulse);

      const blink = (!isStale && !isErr && !isPaused && !isDone && (now % 4200 > 4020 && now % 4200 < 4160));
      const glance = (!isStale && !isErr && !isPaused) ? ([0,-8,0,8,0][Math.floor(now/1800)%5]) : 0;
      const eyeH = blink ? 6 : (isStale ? 18 : (isErr ? 22 : (isPaused ? 24 : (isDone ? 40 : 50))));
      const eyeW = isStale ? 34 : (isErr ? 36 : 32);
      const eyeCol = isStale ? '#F59E0B' : (isErr ? '#EF4444' : (isPaused ? '#F59E0B' : (isDone ? '#22C55E' : '#FFFFFF')));
      drawRoundRect(88 - eyeW/2 + glance, 106 - eyeH/2, eyeW, eyeH, eyeH/2, eyeCol);
      drawRoundRect(152 - eyeW/2 + glance, 106 - eyeH/2, eyeW, eyeH, eyeH/2, eyeCol);
      const label = isStale ? 'STALE 3s' : (isErr ? 'SHUTDOWN' : (isDone ? 'COMPLETE' : (isPaused ? 'PAUSED' : 'STANDBY')));
      drawText(label, 120, 158, 15, isStale ? '#F59E0B' : (isErr ? '#EF4444' : (isDone ? '#22C55E' : cfg.value)), 700);
      drawText(cfg.use_gifs && installedGifs.standby ? 'GIF active on device' : 'N 32°   B 29°', 120, 180, 13, muted, 500, isStale ? 0.5 : 1);
    }
  } else if (simPage === 1) {
    drawArc(113, 6, -90, 270, st === 'printing' ? 0.62 : 0.0, accDk, isStale ? '#F59E0B' : cfg.accent);
    drawText(isStale ? 'STALE 3s' : st.toUpperCase().replace('_',' '), 120, 32, 13, isStale ? '#F59E0B' : cfg.value, 700);
    // Nozzle card
    drawRoundRect(29, 63, 86, 114, 16, cardBg, cfg.accent, 2);
    drawText('NOZZLE', 72, 79, 11, cfg.accent, 700);
    drawText('220°', 72, 106, 23, cfg.value, 700, isStale ? 0.5 : 1);
    drawRoundRect(41, 130, 62, 8, 4, '#282428');
    drawRoundRect(41, 130, 56, 8, 4, cfg.accent);
    drawText('/ 220°', 72, 158, 13, '#F8FAFC', 600);
    // Bed card
    drawRoundRect(125, 63, 86, 114, 16, cardBg, cfg.bed, 2);
    drawText('BED', 168, 79, 11, cfg.bed, 700);
    drawText('60°', 168, 106, 23, cfg.value, 700, isStale ? 0.5 : 1);
    drawRoundRect(137, 130, 62, 8, 4, '#282428');
    drawRoundRect(137, 130, 58, 8, 4, cfg.bed);
    drawText('/ 60°', 168, 158, 13, '#F8FAFC', 600);
    drawText('62%   235 mm/s', 120, 204, 13, muted, 600);
  } else {
    drawArc(112, 8, 135, 405, st === 'printing' ? 0.62 : 0.0, accDk, isStale ? '#F59E0B' : cfg.accent);
    drawRoundRect(63, 24, 114, 22, 11, isStale ? '#3B2306' : accDk);
    drawText(isStale ? 'STALE 3s' : 'PRINTING', 120, 35, 11, isStale ? '#F59E0B' : cfg.value, 700);
    drawText('NOZZLE', 74, 62, 11, cfg.accent, 700);
    drawText('220°', 74, 82, 23, cfg.value, 700, isStale ? 0.5 : 1);
    drawText('/ 220°', 74, 102, 11, muted, 500);
    drawText('BED', 166, 62, 11, cfg.bed, 700);
    drawText('60°', 166, 82, 23, cfg.value, 700, isStale ? 0.5 : 1);
    drawText('/ 60°', 166, 102, 11, muted, 500);
    ctx.fillStyle = '#2E2426'; ctx.fillRect(40, 115, 160, 1);
    drawText('SPEED', 72, 130, 11, muted, 600);
    drawText('235', 72, 150, 19, '#F8FAFC', 700, isStale ? 0.5 : 1);
    drawText('EXTRUDE', 168, 130, 11, muted, 600);
    drawText('+14.2', 168, 150, 19, '#4ADE80', 700, isStale ? 0.5 : 1);
    drawText('ACC 15000 mm/s2', 120, 178, 13, muted, 600, isStale ? 0.5 : 1);
    drawText(isStale ? 'NO SIGNAL' : '62.0%   4.8m', 120, 206, 13, isStale ? '#F59E0B' : cfg.value, 700);
  }

  // Page dots
  [-12, 0, 12].forEach((dx, i) => {
    const w = (i === simPage) ? 10 : 5;
    drawRoundRect(120 + dx - w/2, 224, w, 5, 3, (i === simPage) ? cfg.accent : '#3A3A44');
  });
}

function renderTelemetryOnly(s) {
  connected = !!s.connected;
  embedded = !!s.embedded;
  document.getElementById('connDot').className = 'dot' + (connected ? ' on' : '');
  document.getElementById('btnLiveKlipper').style.display = embedded ? 'inline-block' : 'none';

  if (embedded) {
    const kb = document.getElementById('klipperBanner');
    kb.style.display = 'flex';
    const k = s.klipper || {};
    document.getElementById('klipperInfo').textContent =
      k.connected
        ? `Klipper UDS Connected (${k.app || 'Klipper'} ${k.version || ''} on ${k.hostname || 'host'})`
        : `Klipper UDS Disconnected (${k.socket || 'searching...'})`;
    const t = k.telemetry || {};
    document.getElementById('klipperTelem').textContent = t.st
      ? `State: ${t.st} • Nozzle: ${t.nt}°/${t.ntg}°C • Bed: ${t.bt}°/${t.btg}°C • Speed: ${t.v} mm/s • Accel: ${t.a}`
      : 'Waiting for Klipper telemetry...';
  }

  const fw = (s.heartbeat && s.heartbeat.fw) ? `FW v${s.heartbeat.fw}` : (connected ? 'Connected' : 'Waiting');
  document.getElementById('hwInfo').textContent = connected
    ? `${s.port} • ${fw} • ok:${s.heartbeat?.ok ?? 0} bad:${s.heartbeat?.bad ?? 0}`
    : (embedded ? `Waiting for USB-C (${s.port || '1a86:7522'})...` : 'Disconnected');

  const up = s.upload || {};
  const upWrap = document.getElementById('upBarWrap');
  if (up.busy && up.total > 0) {
    const pct = Math.min(100, Math.round((up.done / up.total) * 100));
    upWrap.style.display = 'block';
    document.getElementById('upBar').style.width = pct + '%';
    document.getElementById('uploadMsg').textContent =
      `Uploading ${up.slot}.gif: ${(up.done/1024).toFixed(1)} / ${(up.total/1024).toFixed(1)} KB (${pct}% • ${up.kbps} KB/s)`;
  } else {
    upWrap.style.display = 'none';
  }
}

function renderFullState(s) {
  renderTelemetryOnly(s);
  if (embedded) {
    document.getElementById('portControls').innerHTML = `<button onclick="loadFullState(true)">Refresh</button>`;
  } else {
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

  // Only populate form inputs when user does not have unsaved edits
  if (!dirty && s.config) {
    const c = s.config;
    document.getElementById('cAccent').value = c.accent || '#C02F30';
    document.getElementById('cValue').value = c.value || '#FFD164';
    document.getElementById('cBed').value = c.bed || '#38BDF8';
    document.getElementById('cBg').value = c.bg || '#000000';
    document.getElementById('rBl').value = c.brightness || 16;
    document.getElementById('lblBl').textContent = c.brightness || 16;
    document.getElementById('rStaleBl').value = c.stale_brightness || 10;
    document.getElementById('lblStaleBl').textContent = c.stale_brightness || 10;
    document.getElementById('selRot').value = String(c.rotation ?? 0);
    document.getElementById('selPage').value = String(c.default_page ?? 0);
    document.getElementById('chkUseGifs').checked = c.use_gifs !== false;
    document.getElementById('chkGifTemps').checked = c.gif_temps !== false;
    document.getElementById('chkPrintGif').checked = !!c.print_gif;
  }

  const g = s.gifs || {};
  const used = g.used || 0;
  const total = g.total || 1;
  const pct = Math.min(100, Math.round((used / total) * 100));
  document.getElementById('fsBar').style.width = pct + '%';
  document.getElementById('fsText').textContent =
    `LittleFS: ${(used/1024).toFixed(0)} KB / ${(total/1024).toFixed(0)} KB used (${pct}%) • PSRAM: ${((g.psram||0)/(1024*1024)).toFixed(0)} MB`;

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
      <div>
        <div class="slot-name">${slot}.gif <span class="pill ${sz ? 'installed' : ''}">${sz ? (sz/1024).toFixed(1)+' KB' : 'vector UI'}</span></div>
      </div>
      <div class="row">
        <button ${connected?'':'disabled'} onclick="pickUpload('${slot}')">Upload .gif / .c</button>
        ${sz ? `<button class="danger" ${connected?'':'disabled'} onclick="delGif('${slot}')">Delete</button>` : ''}
      </div>`;
    root.appendChild(row);
  });
}

async function loadFullState(force = false) {
  try {
    const url = force ? '/api/state?force=1' : '/api/state';
    renderFullState(await api(url));
  } catch (e) { toast(e.message); }
}

async function pollTelemetry() {
  try {
    const wasConn = connected;
    const t = await api('/api/telemetry');
    renderTelemetryOnly(t);
    if (t.connected !== wasConn) {
      await loadFullState(true);
    }
  } catch (_) {}
}

async function toggleConnect() {
  try {
    if (connected) {
      await api('/api/disconnect', {});
      setDirty(false);
      toast('Disconnected cleanly (no reset)');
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
  try {
    await api('/api/config', getDraft());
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

async function pushSelectedPreview() {
  if (!connected) return toast('Display is not connected');
  const st = document.getElementById('simStateSel').value;
  if (st === 'stale') return toast('Stale state is triggered automatically when USB signal stops >1.5s');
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

  // If standard GIF, inspect dimensions & show instant preview in circular bezel!
  if (bytes.length >= 10 && bytes[0] === 0x47 && bytes[1] === 0x49 && bytes[2] === 0x46) {
    const w = bytes[6] | (bytes[7] << 8);
    const h = bytes[8] | (bytes[9] << 8);
    if (localGifUrl) URL.revokeObjectURL(localGifUrl);
    localGifUrl = URL.createObjectURL(new Blob([bytes], { type: 'image/gif' }));
    document.getElementById('gifPreviewImg').src = localGifUrl;
    setSimPage(0);
    if (w > 240 || h > 240) {
      if (!confirm(`This GIF is ${w}×${h}px (display is 240×240px). Large GIFs may clip or decode slowly. Upload anyway?`)) {
        return;
      }
    }
  }

  if (bytes.length > 2 * 1024 * 1024) {
    toast(`File too large (${(bytes.length/1024).toFixed(0)} KB; max 2048 KB)`);
    return;
  }

  const msg = document.getElementById('uploadMsg');
  msg.textContent = `Starting upload: ${file.name} -> ${pendingSlot}.gif...`;
  const fastPoll = setInterval(pollTelemetry, 350);
  try {
    const url = `/api/gifs/upload?slot=${encodeURIComponent(pendingSlot)}&filename=${encodeURIComponent(file.name)}`;
    const r = await fetch(url, {
      method: 'POST',
      headers: { 'Content-Type': 'application/octet-stream' },
      body: bytes,
    });
    const res = await r.json();
    if (!r.ok) throw new Error(res.error || r.statusText);
    msg.textContent = `Installed ${res.n}.gif (${(res.s/1024).toFixed(1)} KB, CRC ${res.crc})`;
    toast(`Installed ${res.n}.gif`);
    await loadFullState(true);
  } catch (e) {
    msg.textContent = 'Upload failed: ' + e.message;
    toast('Upload failed: ' + e.message);
  } finally {
    clearInterval(fastPoll);
    pollTelemetry();
  }
});

async function delGif(slot) {
  try {
    await api('/api/gifs/delete', { slot });
    toast(`Removed ${slot}.gif`);
    await loadFullState(true);
  } catch (e) { toast('Error: ' + e.message); }
}

loadFullState(false);
setInterval(() => { if (!document.hidden) pollTelemetry(); }, 2500);
// Smooth ~15 fps simulator animation loop (eyes blink & ambient ring pulse)
setInterval(() => { if (!document.hidden) drawSimulator(); }, 66);
</script>
</body>
</html>
"""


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
            if self.path in ("/", "/index.html"):
                body = HTML_PAGE.encode("utf-8")
                self.send_response(HTTPStatus.OK)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                return

            if self.path == "/api/telemetry":
                try:
                    self._send_json(HTTPStatus.OK, backend.telemetry())
                except Exception as exc:
                    self._send_json(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": str(exc)})
                return

            if self.path.startswith("/api/state"):
                try:
                    force = "force=1" in self.path
                    self._send_json(HTTPStatus.OK, backend.snapshot(force=force))
                except Exception as exc:
                    self._send_json(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": str(exc)})
                return

            self._send_json(HTTPStatus.NOT_FOUND, {"error": "not found"})

        def do_POST(self) -> None:
            try:
                parsed_url = urllib.parse.urlparse(self.path)
                route = parsed_url.path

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
                    self._send_json(HTTPStatus.OK, backend.upload_gif(slot, gif_bytes))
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
                self._send_json(HTTPStatus.NOT_FOUND, {"error": "not found"})
            except Exception as exc:
                LOG.warning("Studio POST %s failed: %s", self.path, exc)
                self._send_json(HTTPStatus.BAD_REQUEST, {"error": str(exc)})

    return StudioHandler


def start_embedded_web_server(ctrl: Any, host: str = "0.0.0.0", port: int = 6969) -> ThreadingHTTPServer:
    backend = EmbeddedBridgeBackend(ctrl)
    server = ThreadingHTTPServer((host, port), make_handler_class(backend))
    t = threading.Thread(target=server.serve_forever, name="knomi-studio-http", daemon=True)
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
