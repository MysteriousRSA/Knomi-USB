"""Exercise HBB gestures and printer interlocks without moving hardware."""

import tempfile
import time
import unittest
from dataclasses import replace
from pathlib import Path
from queue import Queue
from threading import Event

from knomi_hbb import HbbController
from knomi_moonraker import MoonrakerSettings, PrinterSnapshot
from knomi_usb_bridge import BridgeController, NonResettingSerial


class Printer:
    def __init__(self):
        self.state = PrinterSnapshot(
            MoonrakerSettings("http://printer.local"),
            status={
                "print_stats": {"state": "standby"},
                "heater_bed": {"target": 65, "temperature": 80},
                "extruder": {"target": 300, "temperature": 25, "can_extrude": False},
                "toolhead": {"homed_axes": "xy"},
            },
            available={"z_tilt"},
        )
        self.scripts = Queue()
        self.resume_script = Event()
        self.resume_script.set()
        self.stopped = Event()
        self.restarts = []

    def snapshot(self):
        return self.state

    def send_gcode(self, script, snapshot):
        self.scripts.put(script)
        self.resume_script.wait(2)
        return True, ""

    def emergency_stop(self, snapshot):
        self.stopped.set()
        return True, ""

    def recover_klipper(self, snapshot, *, restart_service):
        self.restarts.append(restart_service)
        return True, ""


class HbbTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.printer = Printer()
        self.bridge = BridgeController(self.printer, None)
        self.hbb = HbbController(
            self.bridge, NonResettingSerial(None, None, 115200), Path(directory.name) / "hbb.json",
        )
        self.now = time.monotonic()
        self.hbb.receive("HBB1 READY", self.now)

    def key(self, index, *events):
        for event in events:
            self.hbb.receive(f"HBB1 {index} {event}", self.now)

    def wait_for_message(self, detail):
        deadline = time.monotonic() + 2
        while time.monotonic() < deadline:
            if detail in self.hbb.snapshot()["message"]:
                return
            time.sleep(0.01)
        self.fail(f"Expected {detail!r}, received {self.hbb.snapshot()['message']!r}")

    def test_tap_waits_for_release_and_hold_suppresses_tap(self):
        self.key(1, "press")
        self.assertTrue(self.printer.scripts.empty())
        self.key(1, "release")
        self.assertEqual(self.printer.scripts.get(timeout=2), "G28 X Y")
        self.wait_for_message("Home X/Y")
        self.key(1, "press", "hold", "release")
        self.assertEqual(self.printer.scripts.get(timeout=2), "G28")
        self.wait_for_message("Home all axes")
        self.assertTrue(self.printer.scripts.empty())

    def test_tilt_extrusion_and_temperature_defaults_match_kevin(self):
        self.key(2, "press", "release")
        self.assertEqual(self.printer.scripts.get(timeout=2), "G28\nZ_TILT_ADJUST")
        self.wait_for_message("Z tilt")
        self.key(3, "press", "release")
        self.wait_for_message("HEAT NOZZLE FIRST")
        self.assertTrue(self.printer.scripts.empty())
        self.key(6, "press", "release")
        self.assertEqual(self.printer.scripts.get(timeout=2), "M140 S80")
        self.wait_for_message("Cycle bed temperature")
        self.key(7, "press", "release")
        self.assertEqual(self.printer.scripts.get(timeout=2), "M104 S0")

    def test_temperature_button_holds_turn_off_only_the_selected_heater(self):
        status = self.printer.state.status
        self.printer.state = replace(self.printer.state, status={
            **status, "extruder": {**status["extruder"], "target": 240},
        })
        for key, heater, cooldown, cycle in (
            (6, "bed", "M140 S0", "M140 S80"),
            (7, "nozzle", "M104 S0", "M104 S260"),
        ):
            with self.subTest(heater=heater):
                self.key(key, "press", "hold")
                self.assertEqual(self.printer.scripts.get(timeout=2), cooldown)
                self.wait_for_message(f"Cool down {heater}")
                self.key(key, "release")
                self.assertTrue(self.printer.scripts.empty())
                self.key(key, "press", "release")
                self.assertEqual(self.printer.scripts.get(timeout=2), cycle)
                self.wait_for_message(f"Cycle {heater} temperature")

    def test_pause_cancel_hold_resumes_when_already_paused(self):
        status = {**self.printer.state.status, "print_stats": {"state": "paused"}}
        self.printer.state = replace(self.printer.state, status=status)
        self.key(5, "press", "hold", "release")
        self.assertEqual(self.printer.scripts.get(timeout=2), "RESUME")
        self.wait_for_message("Pause / resume")
        self.printer.state = replace(self.printer.state, status={**status, "print_stats": {"state": "printing"}})
        self.key(5, "press", "hold", "release")
        self.assertEqual(self.printer.scripts.get(timeout=2), "CANCEL_PRINT")

    def test_emergency_stop_bypasses_busy_action_and_read_only_disables_input(self):
        self.printer.resume_script.clear()
        self.addCleanup(self.printer.resume_script.set)
        self.key(1, "press", "release")
        self.assertEqual(self.printer.scripts.get(timeout=2), "G28 X Y")
        self.key(4, "press")
        self.assertTrue(self.printer.stopped.wait(1))
        self.wait_for_message("Emergency stop")
        self.bridge.set_control_enabled(False)
        self.printer.stopped.clear()
        self.key(4, "release", "press")
        self.assertEqual(self.hbb.snapshot()["message"], "Printer control is read-only")
        self.assertFalse(self.printer.stopped.is_set())

    def test_holding_the_press_that_caused_shutdown_never_restarts_klipper(self):
        self.key(4, "press")
        self.assertTrue(self.printer.stopped.wait(1))
        self.wait_for_message("Emergency stop")
        self.printer.state = replace(self.printer.state, status={}, info={"state": "shutdown"})
        self.key(4, "hold", "release")
        self.assertEqual(self.printer.restarts, [])

        self.bridge.set_control_enabled(False)
        self.key(4, "press", "hold", "release")
        self.assertEqual(self.hbb.snapshot()["message"], "Printer control is read-only")
        self.assertEqual(self.printer.restarts, [])

    def test_release_after_link_timeout_or_binding_change_is_ignored(self):
        self.key(1, "press")
        self.now += 2
        self.hbb.receive("HBB1 READY", self.now)
        self.key(1, "release")
        self.key(1, "press")
        bindings = self.hbb.snapshot()["bindings"]
        bindings[0]["tap"] = "cooldown"
        self.hbb.save(bindings)
        self.key(1, "release")
        self.assertEqual(self.hbb.snapshot()["message"], "")
        self.key(1, "press", "release")
        self.assertEqual(self.printer.scripts.get(timeout=2), "TURN_OFF_HEATERS")
