"""Moonraker HTTP transport and reconnecting printer telemetry poller."""

from __future__ import annotations

import http.client
import json
import logging
import os
import pathlib
import tempfile
import threading
from contextlib import closing
from dataclasses import dataclass, field
from typing import Any, Optional
from urllib.parse import urlsplit


LOG = logging.getLogger("knomi_usb_bridge")
DEFAULT_MOONRAKER_URL = "http://127.0.0.1:7125"
DEFAULT_CONFIG_PATH = pathlib.Path(__file__).resolve().with_name("moonraker.json")
KLIPPY_RECOVERY_STATES = {"shutdown", "error", "disconnected"}

OBJECT_FIELDS: dict[str, Optional[list[str]]] = {
    "extruder": ["temperature", "target", "can_extrude"],
    "heater_bed": ["temperature", "target"],
    "print_stats": ["state", "filename", "filament_used", "print_duration", "info"],
    "display_status": ["progress"],
    "virtual_sdcard": ["progress", "is_active"],
    "motion_report": ["live_velocity", "live_extruder_velocity"],
    "toolhead": ["max_accel", "homed_axes"],
    "pause_resume": ["is_paused"],
    "fan": ["speed"],
    "webhooks": ["state"],
    "idle_timeout": ["state"],
    "gcode_macro _KNOMI_STATUS": None,
}


def detect_chamber_object(available: set[str]) -> tuple[Optional[str], bool]:
    """Find the chamber heater, fan, or sensor in order of preference."""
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


def normalize_url(value: str) -> str:
    if not isinstance(value, str):
        raise ValueError("Enter a Moonraker HTTP or HTTPS URL, including its port if needed")
    value = value.strip().rstrip("/")
    try:
        parts = urlsplit(value)
        if (
            parts.scheme in ("http", "https") and parts.hostname and parts.port != 0
            and not parts.netloc.endswith(":") and parts.username is None
            and not any(char in value for char in '?#\\"<>')
            and all(32 < ord(char) < 127 for char in value)
        ):
            return parts.geturl()
    except ValueError:
        pass
    raise ValueError("Enter a Moonraker HTTP or HTTPS URL with a valid port and no credentials, query or fragment")


def normalize_api_key(value: str) -> str:
    if not isinstance(value, str) or any(not 32 <= ord(char) < 127 for char in value):
        raise ValueError("Invalid Moonraker API key")
    return value.strip()


@dataclass(frozen=True)
class MoonrakerSettings:
    url: str
    api_key: str = field(default="", repr=False)


@dataclass(frozen=True)
class PrinterSnapshot:
    settings: MoonrakerSettings
    status: dict[str, dict[str, Any]] = field(default_factory=dict)
    info: dict[str, Any] = field(default_factory=dict)
    available: set[str] = field(default_factory=set)
    chamber_object: Optional[str] = None
    chamber_is_heater: bool = False
    error: str = ""

    @property
    def connected(self) -> bool:
        return bool(self.status)

    @property
    def klippy_state(self) -> str:
        state = self.info.get("state")
        return state if isinstance(state, str) else "unknown"

    @property
    def can_recover(self) -> bool:
        return self.klippy_state in KLIPPY_RECOVERY_STATES


class MoonrakerError(Exception):
    def __init__(self, message: str, status: Optional[int] = None) -> None:
        super().__init__(message)
        self.status = status


class KlippyNotReady(MoonrakerError):
    def __init__(self, info: dict[str, Any]) -> None:
        super().__init__(f"Klipper is {info['state']}")
        self.info = info


class MoonrakerHTTP:
    """A direct HTTP connection. Redirects are returned as errors."""

    def __init__(self, settings: MoonrakerSettings, timeout: float = 3.0) -> None:
        endpoint = urlsplit(settings.url)
        connect = http.client.HTTPSConnection if endpoint.scheme == "https" else http.client.HTTPConnection
        self._connection = connect(endpoint.hostname, endpoint.port or connect.default_port, timeout=timeout)
        self._prefix = endpoint.path
        self._headers = {"Accept": "application/json"}
        if settings.api_key:
            self._headers["X-Api-Key"] = settings.api_key

    def close(self) -> None:
        self._connection.close()

    def request(self, path: str, body: Optional[dict[str, Any]] = None) -> Any:
        headers = self._headers.copy()
        if body is not None:
            headers["Content-Type"] = "application/json"
        try:
            self._connection.request(
                "GET" if body is None else "POST", self._prefix + path,
                body=None if body is None else json.dumps(body), headers=headers,
            )
            with self._connection.getresponse() as response:
                if response.status in (401, 403):
                    raise MoonrakerError(f"Moonraker authentication failed (HTTP {response.status})")
                if not 200 <= response.status < 300:
                    raise MoonrakerError(f"Moonraker returned HTTP {response.status}", response.status)
                limit = 256 * 1024
                raw = response.read(limit + 1)
                if len(raw) > limit:
                    raise MoonrakerError("Moonraker response is too large")
                data = json.loads(raw)
        except TimeoutError as exc:
            raise MoonrakerError("Moonraker response timed out") from exc
        except (OSError, http.client.HTTPException) as exc:
            raise MoonrakerError("Could not reach Moonraker") from exc
        except ValueError as exc:
            raise MoonrakerError("Invalid Moonraker response") from exc
        if not isinstance(data, dict) or "result" not in data or "error" in data:
            raise MoonrakerError("Invalid Moonraker response")
        return data["result"]

    def klippy_info(self) -> dict[str, Any]:
        # Printer info is authoritative when Klippy is reachable. Moonraker's
        # server info can still identify a disconnected Klippy instance.
        try:
            info = self.request("/printer/info")
        except MoonrakerError as exc:
            if exc.status != 503:
                raise
            self.close()
            server = self.request("/server/info")
            if (isinstance(server, dict) and server.get("klippy_connected") is False
                and server.get("klippy_state") == "disconnected"):
                return {"state": "disconnected"}
            raise
        if not isinstance(info, dict) or info.get("state") not in ("ready", "startup", "error", "shutdown"):
            raise MoonrakerError("Invalid Klipper state")
        return info


class MoonrakerClient:
    def __init__(
        self, url: str = DEFAULT_MOONRAKER_URL, config_path: pathlib.Path = DEFAULT_CONFIG_PATH,
        *, api_key: str = "", poll_period: float = 0.5, lite: bool = False,
    ) -> None:
        self.config_path = config_path
        self.poll_period = poll_period
        self.lite = lite
        self._condition = threading.Condition()
        self._stopped = False
        self._thread = threading.Thread(target=self._poll, name="knomi-moonraker", daemon=True)
        try:
            saved = json.loads(config_path.read_text(encoding="utf-8"))
        except FileNotFoundError:
            saved = {"url": url, "api_key": api_key}
        if not isinstance(saved, dict) or "url" not in saved:
            raise ValueError("Invalid Moonraker settings file")
        settings = MoonrakerSettings(normalize_url(saved["url"]), normalize_api_key(saved.get("api_key", "")))
        self._snapshot = PrinterSnapshot(settings)

    def start(self) -> None:
        self._thread.start()

    def close(self) -> None:
        with self._condition:
            self._stopped = True
            self._condition.notify_all()

    def snapshot(self) -> PrinterSnapshot:
        with self._condition:
            return self._snapshot

    def configure(self, url: str, api_key: Optional[str] = None) -> PrinterSnapshot:
        url = normalize_url(url)
        with self._condition:
            current = self._snapshot.settings
            if api_key is None:
                # A saved key belongs to its configured endpoint.
                api_key = current.api_key if url == current.url else ""
            settings = MoonrakerSettings(url, normalize_api_key(api_key))
            fd, temp_name = tempfile.mkstemp(prefix=".moonraker-", dir=self.config_path.parent)
            try:
                with os.fdopen(fd, "w", encoding="utf-8") as stream:
                    json.dump({"url": settings.url, "api_key": settings.api_key}, stream)
                    stream.write("\n")
                os.replace(temp_name, self.config_path)
            finally:
                if os.path.exists(temp_name):
                    os.unlink(temp_name)
            if settings != current:
                self._snapshot = PrinterSnapshot(settings)
                self._condition.notify_all()
            return self._snapshot

    def send_gcode(self, script: str, snapshot: PrinterSnapshot, timeout: float = 60.0) -> tuple[bool, str]:
        current = self.snapshot()
        if snapshot.settings is not current.settings or not current.connected:
            return False, "KLIPPER OFFLINE"
        return self._send_command(current.settings, "/printer/gcode/script", {"script": script}, timeout)

    def emergency_stop(self, snapshot: PrinterSnapshot) -> tuple[bool, str]:
        current = self.snapshot()
        if snapshot.settings is not current.settings:
            return False, "MOONRAKER CONNECTION CHANGED"
        return self._send_command(current.settings, "/printer/emergency_stop", {}, 3.0)

    def recover_klipper(self, snapshot: PrinterSnapshot, *, restart_service: bool) -> tuple[bool, str]:
        settings = snapshot.settings
        if settings is not self.snapshot().settings:
            return False, "Moonraker connection changed"
        try:
            with closing(MoonrakerHTTP(settings, 5.0)) as http:
                path, body = "/printer/firmware_restart", {}
                if restart_service:
                    result = http.request("/machine/system_info")
                    system = result.get("system_info") if isinstance(result, dict) else None
                    instances = system.get("instance_ids") if isinstance(system, dict) else None
                    services = system.get("available_services") if isinstance(system, dict) else None
                    service = instances.get("klipper") if isinstance(instances, dict) else None
                    if not isinstance(service, str) or not isinstance(services, list) or service not in services:
                        return False, "Moonraker could not identify a restartable Klipper service"
                    path, body = "/machine/services/restart", {"service": service}

                state = http.klippy_info()["state"]
                if state not in KLIPPY_RECOVERY_STATES:
                    return False, f"Klipper is {state}. Recovery skipped."
                if state == "disconnected" and not restart_service:
                    return False, "Klipper is disconnected. Hold to restart the service."
                if settings is not self.snapshot().settings:
                    return False, "Moonraker connection changed"
                if http.request(path, body) != "ok":
                    return False, "INVALID MOONRAKER REPLY"
        except MoonrakerError as exc:
            return False, str(exc)
        return True, ""

    @staticmethod
    def _send_command(
        settings: MoonrakerSettings, path: str, body: dict[str, Any], timeout: float,
    ) -> tuple[bool, str]:
        try:
            with closing(MoonrakerHTTP(settings, timeout)) as http:
                if http.request(path, body) != "ok":
                    return False, "INVALID MOONRAKER REPLY"
        except MoonrakerError as exc:
            return False, str(exc)
        return True, ""

    def _poll(self) -> None:
        while True:
            with self._condition:
                if self._stopped:
                    return
                settings = self._snapshot.settings
            with closing(MoonrakerHTTP(settings)) as http:
                self._poll_settings(settings, http)

    def _poll_settings(self, settings: MoonrakerSettings, http: MoonrakerHTTP) -> None:
        objects: dict[str, Optional[list[str]]] = {}
        retry_delay = 0.5
        while True:
            previous = self.snapshot()
            if previous.settings is not settings:
                return
            try:
                if previous.connected:
                    info, available = previous.info, previous.available
                    chamber, is_heater = previous.chamber_object, previous.chamber_is_heater
                else:
                    info = http.klippy_info()
                    if info["state"] != "ready":
                        raise KlippyNotReady(info)
                    result = http.request("/printer/objects/list")
                    names = result.get("objects") if isinstance(result, dict) else None
                    if not isinstance(names, list) or not all(isinstance(name, str) for name in names):
                        raise MoonrakerError("Invalid Moonraker printer object list")
                    available = set(names)
                    chamber, is_heater = detect_chamber_object(available)
                    objects = {name: fields for name, fields in OBJECT_FIELDS.items() if name in available}
                    if self.lite:
                        objects.pop("motion_report", None)
                        if "toolhead" in objects:
                            objects["toolhead"] = ["homed_axes"]
                    if chamber:
                        objects[chamber] = ["temperature", "target"] if (
                            is_heater or chamber.startswith("temperature_fan ")
                        ) else ["temperature"]
                result = http.request("/printer/objects/query", {"objects": objects})
                status = result.get("status") if isinstance(result, dict) else None
                if not isinstance(status, dict) or not status or not all(isinstance(v, dict) for v in status.values()):
                    raise MoonrakerError("Invalid Moonraker printer status")
                state = status.get("webhooks", {}).get("state", "ready")
                if state != "ready":
                    raise KlippyNotReady({**info, "state": state})
                snapshot = PrinterSnapshot(settings, status, info, available, chamber, is_heater)
                delay = self.poll_period
                retry_delay = 0.5
            except KlippyNotReady as exc:
                snapshot = PrinterSnapshot(settings, info=exc.info, error=str(exc))
                delay = self.poll_period
                retry_delay = 0.5
            except MoonrakerError as exc:
                http.close()
                snapshot = PrinterSnapshot(settings, error=str(exc))
                delay = retry_delay
                retry_delay = min(5.0, retry_delay * 2)

            with self._condition:
                if self._stopped:
                    return
                if self._snapshot.settings is not settings:
                    return
                self._snapshot = snapshot
                if snapshot.error and snapshot.error != previous.error:
                    LOG.warning("%s", snapshot.error)
                elif snapshot.connected and not previous.connected:
                    LOG.info("Receiving printer telemetry from Moonraker at %s", settings.url)
                self._condition.wait_for(lambda: self._stopped or self._snapshot.settings is not settings, delay)
                if self._stopped:
                    return
