"""BTT HBB USB input, persistent bindings, and printer-driven key LEDs."""

from __future__ import annotations

import json
import logging
import os
import tempfile
import threading
import time
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import TYPE_CHECKING, Optional

if TYPE_CHECKING:
    from knomi_moonraker import PrinterSnapshot
    from knomi_usb_bridge import BridgeController, NonResettingSerial


LOG = logging.getLogger("knomi_usb_bridge")
CONFIG_PATH = Path(__file__).resolve().with_name("hbb.json")
HEARTBEAT_TIMEOUT = 1.2
POLL_INTERVAL = 0.25
BED_STEPS = (50, 65, 80, 100)
NOZZLE_STEPS = (220, 240, 260, 280, 300)
ACTIONS = {
    "none": "Unassigned",
    "home_xy": "Home X/Y",
    "home": "Home all axes",
    "z_tilt": "Z tilt (home if needed)",
    "motors_off": "Disable motors",
    "extrude": "Extrude 50 mm",
    "retract": "Retract 50 mm",
    "emergency_stop": "Emergency stop",
    "pause_resume": "Pause / resume print",
    "cancel": "Cancel while printing",
    "cycle_bed": "Cycle bed temperature",
    "cycle_nozzle": "Cycle nozzle temperature",
    "cooldown_bed": "Cool down bed",
    "cooldown_nozzle": "Cool down nozzle",
    "cooldown": "Turn off heaters",
    "bed_mesh": "Calibrate bed mesh",
}
RECOVERY_ACTIONS = {
    "firmware_restart": "Firmware restart requested",
    "klipper_service_restart": "Klipper service restart requested",
}


@dataclass(frozen=True)
class Binding:
    tap: str = "none"
    hold: str = "none"


@dataclass(frozen=True)
class ButtonPress:
    held: bool = False
    recovery: Optional[PrinterSnapshot] = None


DEFAULT_BINDINGS = (
    Binding("home_xy", "home"),
    Binding("z_tilt", "motors_off"),
    Binding("extrude", "retract"),
    Binding("emergency_stop"),
    Binding("pause_resume", "cancel"),
    Binding("cycle_bed", "cooldown_bed"),
    Binding("cycle_nozzle", "cooldown_nozzle"),
)


def parse_bindings(raw: object) -> tuple[Binding, ...]:
    if not isinstance(raw, list) or len(raw) != len(DEFAULT_BINDINGS):
        raise ValueError("Set bindings for all seven HBB buttons")
    bindings = []
    for item in raw:
        if not isinstance(item, dict) or item.keys() != {"tap", "hold"}:
            raise ValueError("Each button needs a press and hold binding")
        tap, hold = item["tap"], item["hold"]
        if any(not isinstance(action, str) or action not in ACTIONS for action in (tap, hold)):
            raise ValueError("Unknown HBB action")
        if hold == "emergency_stop" or (tap == "emergency_stop" and hold != "none"):
            raise ValueError("Emergency stop must be the button's only action")
        bindings.append(Binding(tap, hold))
    return tuple(bindings)


def print_state(snapshot: PrinterSnapshot) -> str:
    if snapshot.status.get("pause_resume", {}).get("is_paused"):
        return "paused"
    return snapshot.status.get("print_stats", {}).get("state", "")


def homed_axes(snapshot: PrinterSnapshot) -> set[str]:
    return set(snapshot.status.get("toolhead", {}).get("homed_axes") or "")


def next_temperature(target: float, steps: tuple[int, ...]) -> int:
    return next((step for step in steps if target < step - 0.5), 0)


def heater_color(heater: dict, low: int, high: int) -> str:
    heat = max(heater.get("temperature") or 0, heater.get("target") or 0)
    if heat < low:
        return "002680"
    ratio = min(1, (heat - low) / (high - low))
    return f"ff{round(255 * (1 - ratio)):02x}00"


class HbbController:
    """Own the separate USB connection and dispatch actions outside the serial loop."""

    def __init__(
        self, controller: BridgeController, serial: NonResettingSerial, path: Path = CONFIG_PATH,
    ) -> None:
        self.controller = controller
        self.serial = serial
        self.path = path
        self._auto_discover = serial.configured_port is None and os.name == "posix"
        self._lock = threading.Lock()
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, name="knomi-hbb", daemon=True)
        self._ready_until = 0.0
        self._pressed: dict[int, ButtonPress] = {}
        self._active: Optional[tuple[int, str]] = None
        self._stopping = False
        self._recovering = False
        self._feedback: dict[int, tuple[str, float]] = {}
        self._last_event: Optional[dict] = None
        self._message = ""
        self._config_error = ""
        self._bindings = DEFAULT_BINDINGS
        try:
            self._bindings = parse_bindings(json.loads(path.read_text(encoding="utf-8")))
        except FileNotFoundError:
            pass
        except (OSError, ValueError) as exc:
            LOG.warning("Could not load HBB bindings: %s", exc)
            self._config_error = "Could not read the saved HBB bindings. Save new bindings to enable the buttons."
            self._bindings = (Binding(),) * len(DEFAULT_BINDINGS)

    def start(self) -> None:
        self._thread.start()

    def close(self) -> None:
        self._stop.set()
        self._thread.join()

    def snapshot(self) -> dict:
        now = time.monotonic()
        with self._lock:
            connected = now < self._ready_until
            printer = self.controller.moonraker.snapshot()
            return {
                "connected": connected,
                "port": self.serial.active_port if connected else None,
                "printer_ready": printer.connected,
                "klippy_state": printer.klippy_state,
                "control_enabled": self.controller.control_enabled,
                "actions": ACTIONS,
                "bindings": [asdict(binding) for binding in self._bindings],
                "defaults": [asdict(binding) for binding in DEFAULT_BINDINGS],
                "last_event": self._last_event,
                "message": self._message,
                "config_error": self._config_error,
            }

    def save(self, raw: object) -> dict:
        bindings = parse_bindings(raw)
        with self._lock:
            fd, temp_name = tempfile.mkstemp(prefix=".hbb-", dir=self.path.parent)
            try:
                with os.fdopen(fd, "w", encoding="utf-8") as stream:
                    json.dump([asdict(binding) for binding in bindings], stream, indent=2)
                    stream.write("\n")
                os.replace(temp_name, self.path)
            finally:
                if os.path.exists(temp_name):
                    os.unlink(temp_name)
            self._bindings = bindings
            self._config_error = ""
            self._pressed.clear()
        return self.snapshot()

    def _run(self) -> None:
        next_poll = 0.0
        try:
            while not self._stop.is_set():
                now = time.monotonic()
                if os.name == "posix" and self.serial.is_open and not Path(self.serial.active_port).exists():
                    self.serial.close()
                if not self.serial.is_open:
                    with self._lock:
                        self._ready_until = 0.0
                        self._pressed.clear()
                    if self._auto_discover and now >= next_poll:
                        candidates = list(Path("/dev/serial/by-id").glob("usb-Stealth_Studio_HBB_*-if00"))
                        self.serial.configured_port = str(candidates[0]) if len(candidates) == 1 else None
                if self.serial.ensure_open(now):
                    for line in self.serial.read_lines():
                        self.receive(line, now)
                    if now >= next_poll:
                        self.serial.write_frame(f"HBB1 LED {self._led_colors(now)}\n".encode("ascii"))
                if now >= next_poll:
                    next_poll = now + POLL_INTERVAL
                self._stop.wait(0.02)
        finally:
            self.serial.close()

    def receive(self, line: str, now: float) -> None:
        """Process a firmware event only after this connection answers a heartbeat."""
        with self._lock:
            if now >= self._ready_until:
                self._pressed.clear()
            if line == "HBB1 READY":
                self._ready_until = now + HEARTBEAT_TIMEOUT
                return
            parts = line.split(" ")
            if (now >= self._ready_until or len(parts) != 3 or parts[0] != "HBB1"
                or parts[1] not in ("1", "2", "3", "4", "5", "6", "7")
                or parts[2] not in ("press", "hold", "release")):
                return
            index, event = int(parts[1]) - 1, parts[2]
            binding = self._bindings[index]
            self._last_event = {"button": index + 1, "event": event}
            action = "none"
            snapshot = None
            press = self._pressed.get(index)
            if event == "press" and press is None:
                if binding.tap == "emergency_stop":
                    snapshot = self.controller.moonraker.snapshot()
                    # A gesture that started as an emergency stop cannot become a restart.
                    recovery = snapshot if snapshot.can_recover and self.controller.control_enabled else None
                    self._pressed[index] = ButtonPress(recovery=recovery)
                    if recovery is None:
                        action = "emergency_stop"
                else:
                    self._pressed[index] = ButtonPress()
                    if binding.hold == "none":
                        action = binding.tap
            elif event == "hold" and press is not None and not press.held:
                snapshot = press.recovery
                action = "klipper_service_restart" if snapshot is not None else binding.hold
                # Kevin's cancel binding falls back to the tap action if already paused.
                if action == "cancel" and print_state(self.controller.moonraker.snapshot()) != "printing":
                    action = "none"
                else:
                    self._pressed[index] = ButtonPress(held=True)
            elif event == "release" and press is not None:
                del self._pressed[index]
                if not press.held and press.recovery is not None:
                    snapshot = press.recovery
                    action = "firmware_restart"
                elif not press.held and binding.hold != "none":
                    action = binding.tap
            if action != "none":
                self._dispatch(index, action, snapshot)

    def _dispatch(self, index: int, action: str, snapshot: Optional[PrinterSnapshot]) -> None:
        if not self.controller.control_enabled:
            self._message = "Printer control is read-only"
            return
        if action == "emergency_stop":
            if self._stopping:
                return
            self._stopping = True
        elif action in RECOVERY_ACTIONS:
            if self._recovering or self._stopping:
                self._message = "An HBB stop or restart is already running"
                return
            self._recovering = True
        elif self._active or self._stopping or self._recovering:
            self._message = "An HBB action is already running"
            return
        else:
            self._active = (index, action)
        if snapshot is None:
            snapshot = self.controller.moonraker.snapshot()
        threading.Thread(target=self._execute, args=(index, action, snapshot), daemon=True).start()

    def _execute(self, index: int, action: str, snapshot: PrinterSnapshot) -> None:
        color = "ff0000"
        message = "HBB action failed"
        try:
            ok, detail = self._send(action, snapshot)
            label = RECOVERY_ACTIONS.get(action) or ACTIONS[action]
            message = f"Button {index + 1}: {detail or label}"
            if ok and action not in ("cancel", "retract", "emergency_stop"):
                color = "ffff00" if action == "pause_resume" and print_state(snapshot) == "printing" else "00ff00"
            if not ok:
                LOG.warning("HBB %s", message)
        finally:
            with self._lock:
                self._message = message
                if action in ("extrude", "retract", "pause_resume", "cancel", "emergency_stop") or action in RECOVERY_ACTIONS:
                    self._feedback[index] = (color, time.monotonic() + 1.0)
                if action == "emergency_stop":
                    self._stopping = False
                elif action in RECOVERY_ACTIONS:
                    self._recovering = False
                else:
                    self._active = None

    def _send(self, action: str, snapshot: PrinterSnapshot) -> tuple[bool, str]:
        ctrl = self.controller
        if not ctrl.control_enabled:
            return False, "Printer control is read-only"
        if action == "emergency_stop":
            return ctrl.moonraker.emergency_stop(snapshot)
        if action in RECOVERY_ACTIONS:
            return ctrl.moonraker.recover_klipper(snapshot, restart_service=action == "klipper_service_restart")
        if not snapshot.connected:
            return False, "Klipper is offline"

        state = print_state(snapshot)
        if state in ("printing", "paused") and action in ("home_xy", "home", "z_tilt", "motors_off", "bed_mesh"):
            return False, "Unavailable during a print"
        request = {"act": action}
        if action == "home_xy":
            script = "G28 X Y"
        elif action == "z_tilt":
            if not ctrl.get_capabilities(snapshot)["has_ztilt"]:
                return False, "Z tilt is unavailable"
            script = "Z_TILT_ADJUST" if {"x", "y", "z"} <= homed_axes(snapshot) else "G28\nZ_TILT_ADJUST"
        else:
            if action in ("extrude", "retract"):
                if state == "printing":
                    return False, "Pause the print before moving filament"
                request = {"act": "extrude", "dist": 50 if action == "extrude" else -50, "speed": 300}
            elif action == "pause_resume":
                if state not in ("printing", "paused"):
                    return False, "No active print to pause or resume"
                request = {"act": "resume" if state == "paused" else "pause"}
            elif action == "cancel" and state != "printing":
                return False, "No running print to cancel"
            elif action in ("cycle_bed", "cycle_nozzle", "cooldown_bed", "cooldown_nozzle"):
                if action in ("cycle_bed", "cooldown_bed"):
                    heater, steps, command = "heater_bed", BED_STEPS, "M140"
                else:
                    heater, steps, command = "extruder", NOZZLE_STEPS, "M104"
                if heater not in snapshot.status:
                    return False, "Heater is unavailable"
                target = 0
                if action in ("cycle_bed", "cycle_nozzle"):
                    target = next_temperature(snapshot.status[heater].get("target") or 0, steps)
                return ctrl.moonraker.send_gcode(f"{command} S{target}", snapshot)
            script, _, error = ctrl.resolve_action(request, snapshot)
            if script is None:
                return False, error
            if action in ("extrude", "retract"):
                script += "\nM400"
        return ctrl.moonraker.send_gcode(script, snapshot)

    def _led_colors(self, now: float) -> str:
        snapshot = self.controller.moonraker.snapshot()
        state = print_state(snapshot)
        axes = homed_axes(snapshot)
        idle = "002680"
        with self._lock:
            colors = []
            for index, binding in enumerate(self._bindings):
                action = binding.tap if binding.tap != "none" else binding.hold
                feedback, deadline = self._feedback.get(index, ("", 0.0))
                if now < deadline:
                    color = feedback
                elif action == "emergency_stop" and (self._stopping or self._recovering
                    or (snapshot.can_recover and self.controller.control_enabled)):
                    color = "ff0000"
                elif action == "none" or not snapshot.connected or not self.controller.control_enabled:
                    color = "000000"
                elif action in ("home_xy", "home", "z_tilt"):
                    homing = self._active and self._active[1] in ("home_xy", "home", "z_tilt")
                    color = "ffff00" if homing or (axes and not {"x", "y", "z"} <= axes) else idle if axes else "000000"
                elif action == "emergency_stop" and state == "printing":
                    color = "008000"
                elif action == "pause_resume" and state == "paused":
                    color = "ffff00"
                elif action in ("cycle_bed", "cooldown_bed"):
                    color = heater_color(snapshot.status.get("heater_bed", {}), 45, 100)
                elif action in ("cycle_nozzle", "cooldown_nozzle"):
                    color = heater_color(snapshot.status.get("extruder", {}), 140, 270)
                else:
                    color = idle
                colors.append(color)
            return "".join(colors)
