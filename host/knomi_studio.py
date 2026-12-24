#!/usr/bin/env python3
"""Knomi-USB Config Studio — Browser-based USB-C UI for themes, display config, and GIF packs.

Works in TWO modes:
1. Embedded inside `knomi_usb_bridge.py --web-port 6969` on the Linux Klipper host
   (shares the live serial port seamlessly with zero contention & live Klipper telemetry!).
2. Standalone (`python knomi_studio.py --port 6969`) on Windows/Linux for direct bench setup.
"""

from __future__ import annotations

import argparse
import base64
import json
import threading
import webbrowser
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any, Optional

from knomi_gifs import (
    CANONICAL_SLOTS,
    STOCK_GIF_FILES,
    KnomiUsbClient,
    extract_gif_bytes,
    fetch_stock_gif,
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

    def snapshot(self) -> dict[str, Any]:
        with self.lock:
            ports = list_serial_ports()
            if self.client is None or not self.client.is_open:
                return {
                    "embedded": False,
                    "connected": False,
                    "port": None,
                    "ports": ports,
                    "slots": list(CANONICAL_SLOTS),
                    "stock_slots": list(STOCK_GIF_FILES.keys()),
                }
            return {
                "embedded": False,
                "connected": True,
                "port": self.port,
                "ports": ports,
                "slots": list(CANONICAL_SLOTS),
                "stock_slots": list(STOCK_GIF_FILES.keys()),
                "config": self.client.get_config(),
                "gifs": self.client.list_gifs(),
                "heartbeat": self.client.last_heartbeat,
            }

    def _require(self) -> KnomiUsbClient:
        if self.client is None or not self.client.is_open:
            raise ValueError("KNOMI is not connected")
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
        with self.lock:
            return self._require().upload_gif(slot, gif_bytes)

    def delete_gif(self, slot: str) -> dict[str, Any]:
        with self.lock:
            return self._require().delete_gif(slot)


class EmbeddedBridgeBackend:
    """Adapter used when the Web UI runs inside `knomi_usb_bridge.py` on the Linux Klipper host."""

    def __init__(self, ctrl: Any) -> None:
        self.embedded = True
        self.ctrl = ctrl

    def connect(self, port: str) -> dict[str, Any]:
        return self.snapshot()

    def disconnect(self) -> None:
        return None

    def snapshot(self) -> dict[str, Any]:
        ser = self.ctrl.ser
        uds = self.ctrl.uds
        knomi_connected = bool(ser is not None and ser.is_open)
        out: dict[str, Any] = {
            "embedded": True,
            "connected": knomi_connected,
            "port": ser.active_port if (ser and ser.is_open) else (ser.configured_port or (ser.vid_pid if ser else None)),
            "ports": [],
            "slots": list(CANONICAL_SLOTS),
            "stock_slots": list(STOCK_GIF_FILES.keys()),
            "heartbeat": self.ctrl.last_heartbeat,
            "klipper": {
                "connected": uds.connected,
                "socket": uds.active_path or uds.configured_path,
                "app": uds.info.get("app", "Klipper"),
                "hostname": uds.info.get("hostname", ""),
                "version": uds.info.get("software_version", ""),
                "telemetry": self.ctrl.last_payload,
            },
        }
        if knomi_connected:
            try:
                out["config"] = self.ctrl.get_config()
                out["gifs"] = self.ctrl.list_gifs()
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
    background: var(--bg); color: var(--text); padding: 20px;
  }
  .wrap { max-width: 1120px; margin: 0 auto; }
  header {
    display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between;
    gap: 12px; padding: 14px 18px; background: var(--panel);
    border: 1px solid var(--border); border-radius: 14px; margin-bottom: 18px;
  }
  h1 { margin: 0; font-size: 20px; display: flex; align-items: center; gap: 10px; }
  .dot { width: 10px; height: 10px; border-radius: 50%; background: #ef4444; display: inline-block; }
  .dot.on { background: var(--ok); box-shadow: 0 0 8px var(--ok); }
  .row { display: flex; flex-wrap: wrap; gap: 10px; align-items: center; }
  select, input[type="text"], button {
    background: #1c2130; color: var(--text); border: 1px solid var(--border);
    border-radius: 8px; padding: 8px 12px; font-size: 13px;
  }
  button { cursor: pointer; font-weight: 600; transition: .15s; }
  button:hover { border-color: #475569; background: #252b3d; }
  button.primary { background: var(--accent); border-color: var(--accent); color: #fff; }
  button.primary:hover { filter: brightness(1.12); }
  button.danger { background: #3b1418; border-color: #7f1d1d; color: #fca5a5; }
  button:disabled { opacity: .45; cursor: not-allowed; }
  .grid { display: grid; grid-template-columns: 1fr 1.15fr; gap: 18px; }
  @media (max-width: 860px) { .grid { grid-template-columns: 1fr; } }
  .card {
    background: var(--panel); border: 1px solid var(--border);
    border-radius: 14px; padding: 18px;
  }
  .card h2 { margin: 0 0 14px; font-size: 15px; color: var(--gold); letter-spacing: .3px; }
  .field { display: flex; align-items: center; justify-content: space-between; margin: 10px 0; gap: 12px; }
  .field label { font-size: 13px; color: var(--muted); }
  .colors { display: grid; grid-template-columns: repeat(2, 1fr); gap: 10px; }
  .color-box {
    display: flex; align-items: center; justify-content: space-between;
    background: #10131b; border: 1px solid var(--border); border-radius: 10px; padding: 8px 10px;
  }
  input[type="color"] { width: 34px; height: 28px; border: none; background: transparent; cursor: pointer; }
  .presets { display: flex; flex-wrap: wrap; gap: 8px; margin-bottom: 12px; }
  .swatch {
    display: inline-flex; align-items: center; gap: 6px; padding: 6px 10px;
    border-radius: 999px; font-size: 12px; background: #10131b; border: 1px solid var(--border);
  }
  .swatch span { width: 12px; height: 12px; border-radius: 50%; display: inline-block; }
  .preview-grid { display: flex; flex-wrap: wrap; gap: 8px; }
  .slot-list { display: flex; flex-direction: column; gap: 8px; margin-top: 10px; }
  .slot-row {
    display: flex; align-items: center; justify-content: space-between; gap: 10px;
    padding: 9px 12px; background: #10131b; border: 1px solid var(--border); border-radius: 10px;
  }
  .slot-name { font-weight: 600; font-size: 13px; }
  .slot-meta { font-size: 12px; color: var(--muted); }
  .pill { font-size: 11px; padding: 2px 8px; border-radius: 999px; background: #1e293b; color: var(--muted); }
  .pill.installed { background: #14532d; color: #86efac; }
  .bar { width: 100%; height: 8px; background: #1e293b; border-radius: 4px; overflow: hidden; margin: 8px 0; }
  .bar > div { height: 100%; background: var(--accent); transition: width .2s; }
  .klipper-banner {
    display: none; align-items: center; justify-content: space-between; flex-wrap: wrap; gap: 10px;
    padding: 10px 16px; background: #101522; border: 1px solid var(--border); border-radius: 12px; margin-bottom: 16px;
    font-size: 13px;
  }
  .toast {
    position: fixed; bottom: 18px; right: 18px; background: #1e293b; border: 1px solid var(--border);
    padding: 10px 14px; border-radius: 10px; font-size: 13px; display: none; max-width: 380px;
  }
  input[type="range"] { width: 170px; accent-color: var(--accent); }
</style>
</head>
<body>
<div class="wrap">
  <header>
    <h1><span id="connDot" class="dot"></span> Knomi-USB Config Studio</h1>
    <div id="portControls" class="row">
      <select id="portSelect"></select>
      <button onclick="refreshState()">Refresh</button>
      <button id="btnConnect" class="primary" onclick="toggleConnect()">Connect USB-C</button>
    </div>
    <div id="hwInfo" class="slot-meta">Checking...</div>
  </header>

  <div id="klipperBanner" class="klipper-banner">
    <div id="klipperInfo">Klipper UDS: --</div>
    <div id="klipperTelem" class="slot-meta">--</div>
  </div>

  <div class="grid">
    <div style="display:flex; flex-direction:column; gap:18px;">
      <div class="card">
        <h2>Theme &amp; Display Settings</h2>
        <div class="presets">
          <button class="swatch" onclick="applyPreset('#C02F30','#FFD164','#38BDF8','#000000')"><span style="background:#C02F30"></span>Stock KNOMI</button>
          <button class="swatch" onclick="applyPreset('#E11D48','#F8FAFC','#38BDF8','#000000')"><span style="background:#E11D48"></span>Voron Red</button>
          <button class="swatch" onclick="applyPreset('#06B6D4','#FDE047','#818CF8','#000000')"><span style="background:#06B6D4"></span>Cyber Cyan</button>
          <button class="swatch" onclick="applyPreset('#22C55E','#BBF7D0','#38BDF8','#000000')"><span style="background:#22C55E"></span>Matrix</button>
          <button class="swatch" onclick="applyPreset('#F59E0B','#FEF08A','#FB7185','#000000')"><span style="background:#F59E0B"></span>Amber</button>
          <button class="swatch" onclick="applyPreset('#A855F7','#F0ABFC','#38BDF8','#000000')"><span style="background:#A855F7"></span>Ultraviolet</button>
        </div>

        <div class="colors">
          <div class="color-box"><span>Accent</span><input type="color" id="cAccent" value="#C02F30" /></div>
          <div class="color-box"><span>Values</span><input type="color" id="cValue" value="#FFD164" /></div>
          <div class="color-box"><span>Bed</span><input type="color" id="cBed" value="#38BDF8" /></div>
          <div class="color-box"><span>Background</span><input type="color" id="cBg" value="#000000" /></div>
        </div>

        <div class="field">
          <label>Live Backlight (<span id="lblBl">16</span>/16)</label>
          <input type="range" id="rBl" min="1" max="16" value="16" oninput="document.getElementById('lblBl').textContent=this.value" />
        </div>
        <div class="field">
          <label>Stale Backlight (<span id="lblStaleBl">10</span>/16)</label>
          <input type="range" id="rStaleBl" min="1" max="16" value="10" oninput="document.getElementById('lblStaleBl').textContent=this.value" />
        </div>
        <div class="field">
          <label>Screen Rotation</label>
          <select id="selRot">
            <option value="0">0° (Default)</option>
            <option value="1">90°</option>
            <option value="2">180°</option>
            <option value="3">270°</option>
          </select>
        </div>
        <div class="field">
          <label>Default Page</label>
          <select id="selPage">
            <option value="0">Page 0 — KNOMI Auto (GIFs / Eyes / Print)</option>
            <option value="1">Page 1 — Temp Cards</option>
            <option value="2">Page 2 — Pro Telemetry</option>
          </select>
        </div>
        <div class="field">
          <label><input type="checkbox" id="chkUseGifs" checked /> Play installed GIFs on Auto page</label>
        </div>
        <div class="field">
          <label><input type="checkbox" id="chkPrintGif" /> Use printing.gif instead of 360° % gauge</label>
        </div>
        <div class="row" style="margin-top:14px;">
          <button class="primary" onclick="saveConfig()">Apply &amp; Save to KNOMI</button>
          <button class="danger" onclick="resetConfig()">Reset Defaults</button>
        </div>
      </div>

      <div class="card">
        <h2>Live Preview on Physical Screen</h2>
        <div class="slot-meta" style="margin-bottom:10px;">Temporarily previews a printer state on the KNOMI over USB-C (auto-returns to live Klipper after 8 s).</div>
        <div class="preview-grid" id="previewBtns"></div>
      </div>
    </div>

    <div class="card">
      <div class="row" style="justify-content:space-between;">
        <h2 style="margin:0;">KNOMI-Compatible GIF Pack Manager</h2>
        <button class="primary" id="btnInstallStock" onclick="installStockPack()">Install Official Stock GIFs</button>
      </div>
      <div class="slot-meta" style="margin-top:6px;">
        Accepts standard <code>240×240 .gif</code> files AND stock <code>bigtreetech/KNOMI</code> <code>gif_*.c</code> files. Stored in 6.8 MB LittleFS flash and decoded in 8 MB PSRAM.
      </div>
      <div class="bar"><div id="fsBar" style="width:0%"></div></div>
      <div id="fsText" class="slot-meta">Flash storage: --</div>
      <div id="uploadMsg" class="slot-meta" style="color:var(--gold); margin-top:6px; min-height:18px;"></div>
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
const previewStates = [
  ['standby','Standby'], ['homing','Homing'], ['probing','Probing'], ['qgling','QGL'],
  ['heating_nozzle','Heat Nozzle'], ['heating_bed','Heat Bed'], ['printing','Printing 62%'],
  ['paused','Paused'], ['complete','Complete'], ['error','Error']
];

function toast(msg) {
  const el = document.getElementById('toast');
  el.textContent = msg;
  el.style.display = 'block';
  clearTimeout(window._tt);
  window._tt = setTimeout(() => el.style.display = 'none', 3200);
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

function applyPreset(acc, val, bed, bg) {
  document.getElementById('cAccent').value = acc;
  document.getElementById('cValue').value = val;
  document.getElementById('cBed').value = bed;
  document.getElementById('cBg').value = bg;
  if (connected) saveConfig();
}

function renderState(s) {
  connected = !!s.connected;
  embedded = !!s.embedded;
  document.getElementById('connDot').className = 'dot' + (connected ? ' on' : '');

  if (embedded) {
    document.getElementById('portControls').innerHTML = `<button onclick="refreshState()">Refresh</button>`;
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
    document.getElementById('hwInfo').textContent = embedded
      ? `Waiting for KNOMI USB-C (${s.port || '1a86:7522'})...`
      : 'Disconnected';
    document.getElementById('fsText').textContent = 'Flash storage: plug KNOMI V2 into host USB-C port';
    document.getElementById('fsBar').style.width = '0%';
    renderSlots(s.slots || [], []);
    return;
  }

  const c = s.config || {};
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
  document.getElementById('chkUseGifs').checked = !!c.use_gifs;
  document.getElementById('chkPrintGif').checked = !!c.print_gif;

  const g = s.gifs || {};
  const used = g.used || 0;
  const total = g.total || 1;
  const pct = Math.min(100, Math.round((used / total) * 100));
  document.getElementById('fsBar').style.width = pct + '%';
  document.getElementById('fsText').textContent =
    `LittleFS: ${(used/1024).toFixed(0)} KB / ${(total/1024).toFixed(0)} KB used (${pct}%) • PSRAM: ${((g.psram||0)/(1024*1024)).toFixed(0)} MB`;
  const fw = (s.heartbeat && s.heartbeat.fw) ? `FW v${s.heartbeat.fw}` : 'Connected';
  document.getElementById('hwInfo').textContent = `${s.port} • ${fw}`;
  renderSlots(s.slots || [], g.files || []);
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
        <div class="slot-name">${slot}.gif <span class="pill ${sz ? 'installed' : ''}">${sz ? (sz/1024).toFixed(1)+' KB' : 'vector fallback'}</span></div>
      </div>
      <div class="row">
        <button ${connected?'':'disabled'} onclick="pickUpload('${slot}')">Upload .gif / .c</button>
        ${sz ? `<button class="danger" ${connected?'':'disabled'} onclick="delGif('${slot}')">Delete</button>` : ''}
      </div>`;
    root.appendChild(row);
  });
}

async function refreshState() {
  try { renderState(await api('/api/state')); } catch (e) { toast(e.message); }
}

async function toggleConnect() {
  try {
    if (connected) {
      await api('/api/disconnect', {});
      toast('Disconnected cleanly (no reset)');
    } else {
      const port = document.getElementById('portSelect').value;
      await api('/api/connect', { port });
      toast('Connected to ' + port);
    }
    await refreshState();
  } catch (e) { toast('Error: ' + e.message); }
}

async function saveConfig() {
  if (!connected) return toast('KNOMI V2 not connected');
  try {
    await api('/api/config', {
      accent: document.getElementById('cAccent').value,
      value: document.getElementById('cValue').value,
      bed: document.getElementById('cBed').value,
      bg: document.getElementById('cBg').value,
      brightness: Number(document.getElementById('rBl').value),
      stale_brightness: Number(document.getElementById('rStaleBl').value),
      rotation: Number(document.getElementById('selRot').value),
      default_page: Number(document.getElementById('selPage').value),
      use_gifs: document.getElementById('chkUseGifs').checked,
      print_gif: document.getElementById('chkPrintGif').checked,
    });
    toast('Saved & applied to KNOMI');
    await refreshState();
  } catch (e) { toast('Error: ' + e.message); }
}

async function resetConfig() {
  if (!connected) return toast('KNOMI V2 not connected');
  try {
    await api('/api/config/reset', {});
    toast('Restored stock KNOMI defaults');
    await refreshState();
  } catch (e) { toast('Error: ' + e.message); }
}

async function sendPreview(name) {
  if (!connected) return toast('KNOMI V2 not connected');
  try {
    await api('/api/preview', { preset: name });
    toast('Previewing: ' + name + ' (8s)');
  } catch (e) { toast('Error: ' + e.message); }
}

async function clearPreview() {
  try { await api('/api/preview/clear', {}); toast('Returned to live Klipper'); } catch (e) { toast(e.message); }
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
  const msg = document.getElementById('uploadMsg');
  msg.textContent = `Uploading ${file.name} -> ${pendingSlot}.gif over USB-C...`;
  try {
    const buf = await file.arrayBuffer();
    let bin = '';
    const bytes = new Uint8Array(buf);
    for (let i = 0; i < bytes.length; i++) bin += String.fromCharCode(bytes[i]);
    const b64 = btoa(bin);
    const res = await api('/api/gifs/upload', { slot: pendingSlot, filename: file.name, data_b64: b64 });
    msg.textContent = `Installed ${res.n}.gif (${(res.s/1024).toFixed(1)} KB, CRC ${res.crc})`;
    toast(`Installed ${res.n}.gif`);
    await refreshState();
  } catch (e) {
    msg.textContent = 'Upload failed: ' + e.message;
    toast('Upload failed: ' + e.message);
  }
});

async function delGif(slot) {
  try {
    await api('/api/gifs/delete', { slot });
    toast(`Removed ${slot}.gif`);
    await refreshState();
  } catch (e) { toast('Error: ' + e.message); }
}

async function installStockPack() {
  if (!connected) return toast('KNOMI V2 not connected');
  const btn = document.getElementById('btnInstallStock');
  const msg = document.getElementById('uploadMsg');
  btn.disabled = true;
  msg.textContent = 'Fetching & installing official stock KNOMI GIFs over USB-C (~60-90s)...';
  try {
    const res = await api('/api/gifs/install-stock', { slots: ['standby', 'voron', 'homing', 'probing', 'qgling', 'printed'] });
    msg.textContent = `Installed ${res.installed.length} official stock KNOMI GIFs!`;
    toast('Stock KNOMI GIF pack installed!');
    await refreshState();
  } catch (e) {
    msg.textContent = 'Stock install failed: ' + e.message;
    toast('Error: ' + e.message);
  } finally {
    btn.disabled = false;
  }
}

const pb = document.getElementById('previewBtns');
previewStates.forEach(([key, label]) => {
  const b = document.createElement('button');
  b.textContent = label;
  b.onclick = () => sendPreview(key);
  pb.appendChild(b);
});
const liveBtn = document.createElement('button');
liveBtn.textContent = 'Live Klipper';
liveBtn.className = 'primary';
liveBtn.onclick = clearPreview;
pb.appendChild(liveBtn);

refreshState();
setInterval(() => { if (!document.hidden) refreshState(); }, 4000);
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

            if self.path == "/api/state":
                try:
                    self._send_json(HTTPStatus.OK, backend.snapshot())
                except Exception as exc:
                    self._send_json(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": str(exc)})
                return

            self._send_json(HTTPStatus.NOT_FOUND, {"error": "not found"})

        def do_POST(self) -> None:
            try:
                body = self._read_json()
                if self.path == "/api/connect":
                    port = str(body.get("port") or "").strip()
                    self._send_json(HTTPStatus.OK, backend.connect(port))
                    return
                if self.path == "/api/disconnect":
                    backend.disconnect()
                    self._send_json(HTTPStatus.OK, {"connected": False})
                    return
                if self.path == "/api/config":
                    self._send_json(HTTPStatus.OK, backend.set_config(body))
                    return
                if self.path == "/api/config/reset":
                    self._send_json(HTTPStatus.OK, backend.reset_config())
                    return
                if self.path == "/api/preview":
                    preset = str(body.get("preset") or "standby")
                    self._send_json(HTTPStatus.OK, backend.preview(preset))
                    return
                if self.path == "/api/preview/clear":
                    self._send_json(HTTPStatus.OK, backend.clear_preview())
                    return
                if self.path == "/api/gifs/upload":
                    slot = normalize_slot_name(str(body.get("slot") or ""))
                    filename = str(body.get("filename") or f"{slot}.gif")
                    raw = base64.b64decode(str(body.get("data_b64") or ""))
                    gif_bytes = extract_gif_bytes(raw, filename)
                    self._send_json(HTTPStatus.OK, backend.upload_gif(slot, gif_bytes))
                    return
                if self.path == "/api/gifs/delete":
                    slot = normalize_slot_name(str(body.get("slot") or ""))
                    self._send_json(HTTPStatus.OK, backend.delete_gif(slot))
                    return
                if self.path == "/api/gifs/install-stock":
                    slots = body.get("slots") or ["standby", "voron", "homing", "probing", "qgling", "printed"]
                    installed = []
                    for slot in slots:
                        gif_bytes = fetch_stock_gif(str(slot))
                        installed.append(backend.upload_gif(str(slot), gif_bytes))
                    self._send_json(HTTPStatus.OK, {"ok": 1, "installed": installed})
                    return
                self._send_json(HTTPStatus.NOT_FOUND, {"error": "not found"})
            except Exception as exc:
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
            print(f"Auto-connected to KNOMI on {args.serial_port}")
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
