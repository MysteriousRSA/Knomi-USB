"""Exercise the bridge and Studio against a local Moonraker HTTP fixture."""

import json
import os
import pathlib
import stat
import tempfile
import threading
import time
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.error import HTTPError
from urllib.request import Request, urlopen

from knomi_hbb import HbbController
from knomi_moonraker import MoonrakerClient
from knomi_studio import EmbeddedBridgeBackend, make_handler_class
from knomi_usb_bridge import BridgeController, NonResettingSerial, build_telemetry_payload


class MoonrakerTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.config = pathlib.Path(directory.name) / "moonraker.json"
        self.api_key = "test-key-private"
        self.queries = []
        self.scripts = []
        self.emergency_stops = []
        self.klippy_state = "ready"
        self.restarts = []
        fixture = self
        status = {
            "extruder": {"temperature": 219.7, "target": 220, "can_extrude": True},
            "heater_generic chamber": {"temperature": 31, "target": 40},
            "gcode_macro _KNOMI_STATUS": {"probing": True},
            "print_stats": {"state": "printing"},
            "motion_report": {"live_velocity": 175.0},
            "toolhead": {"max_accel": 4000},
            "webhooks": {"state": "ready"},
        }

        class MoonrakerHandler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *args):
                pass

            def reply(self, code, payload):
                raw = json.dumps(payload).encode()
                self.send_response(code)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(raw)))
                if code != 200:
                    self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(raw)

            def do_GET(self):
                if self.headers.get("X-Api-Key") != fixture.api_key:
                    self.reply(401, {})
                elif self.path == "/moonraker/printer/info":
                    if fixture.klippy_state == "disconnected":
                        self.reply(503, {})
                    else:
                        self.reply(200, {"result": {
                            "state": fixture.klippy_state, "app": "Kalico", "hostname": "test-printer",
                        }})
                elif self.path == "/moonraker/printer/objects/list":
                    self.reply(200, {"result": {"objects": [*status, "z_tilt"]}})
                elif self.path == "/moonraker/server/info":
                    self.reply(200, {"result": {
                        "klippy_connected": fixture.klippy_state != "disconnected",
                        "klippy_state": fixture.klippy_state,
                    }})
                elif self.path == "/moonraker/machine/system_info":
                    self.reply(200, {"result": {"system_info": {
                        "instance_ids": {"klipper": "klipper-secondary"},
                        "available_services": ["klipper", "klipper-secondary"],
                    }}})
                else:
                    self.reply(404, {})

            def do_POST(self):
                data = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
                if self.headers.get("X-Api-Key") != fixture.api_key:
                    self.reply(401, {})
                elif self.path == "/moonraker/printer/objects/query":
                    fixture.queries.append(data["objects"])
                    if fixture.klippy_state == "disconnected":
                        self.reply(503, {})
                    else:
                        response = {name: status[name] for name in data["objects"]}
                        response["webhooks"] = {"state": fixture.klippy_state}
                        self.reply(200, {"result": {"status": response}})
                elif self.path == "/moonraker/printer/gcode/script":
                    fixture.scripts.append(data["script"])
                    self.reply(200, {"result": "ok"})
                elif self.path == "/moonraker/printer/emergency_stop":
                    fixture.emergency_stops.append(data)
                    self.reply(200, {"result": "ok"})
                elif self.path in ("/moonraker/printer/firmware_restart", "/moonraker/machine/services/restart"):
                    fixture.restarts.append((self.path, data))
                    self.reply(200, {"result": "ok"})
                else:
                    self.reply(404, {})

        self.url = self.serve(MoonrakerHandler) + "/moonraker"

    def serve(self, handler):
        server = ThreadingHTTPServer(("127.0.0.1", 0), handler)
        worker = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.02}, daemon=True)
        worker.start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        return f"http://127.0.0.1:{server.server_port}"

    def wait_for_snapshot(self, client, predicate):
        deadline = time.monotonic() + 4
        while time.monotonic() < deadline:
            snapshot = client.snapshot()
            if predicate(snapshot):
                return snapshot
            time.sleep(0.02)
        self.fail(f"Expected Moonraker state was not reached. Last state was {client.snapshot()!r}")

    def test_authenticated_telemetry_actions_and_reconnect(self):
        client = MoonrakerClient(self.url, self.config, api_key=self.api_key, poll_period=0.05, lite=True)
        client.start()
        self.addCleanup(client.close)
        controller = BridgeController(client, None)
        first = self.wait_for_snapshot(client, lambda snap: snap.connected)
        self.assertNotIn("motion_report", self.queries[0])
        self.assertEqual(self.queries[0]["toolhead"], ["homed_axes"])
        self.assertIsNone(self.queries[0]["gcode_macro _KNOMI_STATUS"])
        self.assertEqual(self.queries[0]["heater_generic chamber"], ["temperature", "target"])
        payload = build_telemetry_payload(first.status, 1, first.connected, chamber_obj=first.chamber_object)
        self.assertEqual((payload["st"], payload["nt"], payload["ct"], payload["act"]), ("printing", 219.7, 31, "probing"))

        self.assertEqual(controller.execute_action({"act": "level"})["ok"], 1)
        self.assertEqual(controller.execute_action({"act": "G28"})["ok"], 0)
        controller.set_control_enabled(False)
        self.assertEqual(controller.execute_action({"act": "level"})["error"], "READ-ONLY MODE")
        self.assertEqual(self.scripts, ["Z_TILT_ADJUST"])

        # Simulate an expired key so polling fails on the existing connection.
        self.api_key = "replacement-key"
        offline = self.wait_for_snapshot(client, lambda snap: "401" in snap.error)
        self.assertFalse(offline.connected)
        self.assertEqual(offline.status, {})
        self.assertEqual(offline.available, set())
        client.configure(self.url, self.api_key)
        self.wait_for_snapshot(client, lambda snap: snap.connected)
        self.assertEqual(client.send_gcode("G28", first), (False, "KLIPPER OFFLINE"))
        self.assertEqual(self.scripts, ["Z_TILT_ADJUST"])

    def test_hbb_bindings_save_and_emergency_stop_uses_the_dedicated_endpoint(self):
        client = MoonrakerClient(self.url, self.config, api_key=self.api_key)
        controller = BridgeController(client, None)
        path = self.config.with_name("hbb.json")
        hbb = HbbController(controller, NonResettingSerial(None, None, 115200), path)
        controller.hbb = hbb
        studio = self.serve(make_handler_class(EmbeddedBridgeBackend(controller)))

        def api(body=None, content_type="application/json"):
            data = None if body is None else json.dumps(body).encode()
            request = Request(studio + "/api/hbb", data, {"Content-Type": content_type})
            with urlopen(request, timeout=3) as response:
                return json.load(response)

        bindings = api()["bindings"]
        self.assertEqual(bindings[3], {"tap": "emergency_stop", "hold": "none"})
        bindings[0] = {"tap": "emergency_stop", "hold": "home"}
        with self.assertRaises(HTTPError) as invalid:
            api({"bindings": bindings})
        self.assertEqual(invalid.exception.code, 400)
        self.assertFalse(path.exists())
        bindings[0]["hold"] = "none"
        with self.assertRaises(HTTPError) as wrong_type:
            api({"bindings": bindings}, "text/plain")
        self.assertEqual(wrong_type.exception.code, 415)
        self.assertEqual(api({"bindings": bindings})["bindings"], bindings)
        reloaded = HbbController(controller, NonResettingSerial(None, None, 115200), path)
        self.assertEqual(reloaded.snapshot()["bindings"], bindings)

        now = time.monotonic()
        hbb.receive("HBB1 READY", now)
        hbb.receive("HBB1 1 press", now)
        deadline = now + 3
        while not self.emergency_stops and time.monotonic() < deadline:
            time.sleep(0.01)
        self.assertEqual(self.emergency_stops, [{}])
        self.assertEqual(self.scripts, [])

    def test_hbb_tap_in_shutdown_restarts_firmware_and_hold_in_error_restarts_the_service(self):
        client = MoonrakerClient(self.url, self.config, api_key=self.api_key, poll_period=0.05)
        client.start()
        self.addCleanup(client.close)
        hbb = HbbController(BridgeController(client, None), NonResettingSerial(None, None, 115200),
                            self.config.with_name("hbb.json"))

        def gesture(*events):
            now = time.monotonic()
            hbb.receive("HBB1 READY", now)
            hbb.receive("HBB1 4 press", now)
            for event in events:
                hbb.receive(f"HBB1 4 {event}", now)

        def wait_for_message(message):
            deadline = time.monotonic() + 3
            while time.monotonic() < deadline:
                if hbb.snapshot()["message"] == f"Button 4: {message}":
                    return
                time.sleep(0.01)
            self.fail(f"Unexpected HBB message: {hbb.snapshot()['message']}")

        self.wait_for_snapshot(client, lambda snap: snap.connected)
        self.klippy_state = "shutdown"
        self.wait_for_snapshot(client, lambda snap: snap.klippy_state == "shutdown")
        gesture("release")
        wait_for_message("Firmware restart requested")

        self.klippy_state = "error"
        self.wait_for_snapshot(client, lambda snap: snap.klippy_state == "error")
        gesture("hold", "release")
        wait_for_message("Klipper service restart requested")
        self.assertEqual(self.restarts, [
            ("/moonraker/printer/firmware_restart", {}),
            ("/moonraker/machine/services/restart", {"service": "klipper-secondary"}),
        ])
        self.assertEqual(self.emergency_stops, [])

    def test_recovery_checks_current_state_and_can_restart_a_disconnected_klipper_service(self):
        self.klippy_state = "shutdown"
        client = MoonrakerClient(self.url, self.config, api_key=self.api_key, poll_period=0.05)
        client.start()
        self.addCleanup(client.close)
        prior = self.wait_for_snapshot(client, lambda snap: snap.can_recover)

        self.klippy_state = "ready"
        self.assertEqual(client.recover_klipper(prior, restart_service=True),
                         (False, "Klipper is ready. Recovery skipped."))
        self.assertEqual(self.restarts, [])

        self.klippy_state = "disconnected"
        disconnected = self.wait_for_snapshot(client, lambda snap: snap.klippy_state == "disconnected")
        self.assertEqual(client.recover_klipper(disconnected, restart_service=False),
                         (False, "Klipper is disconnected. Hold to restart the service."))
        self.assertEqual(client.recover_klipper(disconnected, restart_service=True), (True, ""))
        self.assertEqual(self.restarts, [("/moonraker/machine/services/restart", {"service": "klipper-secondary"})])

    def test_studio_saves_and_masks_key_and_drops_it_on_url_change(self):
        client = MoonrakerClient(self.url, self.config, poll_period=0.05)
        client.start()
        self.addCleanup(client.close)
        backend = EmbeddedBridgeBackend(BridgeController(client, None))
        studio = self.serve(make_handler_class(backend))

        def api(path, body=None, content_type="application/json"):
            data = None if body is None else json.dumps(body).encode()
            with urlopen(Request(studio + path, data, {"Content-Type": content_type}), timeout=3) as response:
                return json.load(response)

        with self.assertRaises(HTTPError) as wrong_type:
            api("/api/moonraker", {"url": self.url, "api_key": self.api_key}, "text/plain")
        self.assertEqual(wrong_type.exception.code, 415)
        saved = api("/api/moonraker", {"url": self.url + "/", "api_key": self.api_key})
        self.assertEqual(saved, {"url": self.url, "has_api_key": True})
        self.wait_for_snapshot(client, lambda snap: snap.connected)
        studio_state = api("/api/state")
        self.assertTrue(studio_state["klipper"]["connected"])
        self.assertNotIn(self.api_key, json.dumps(studio_state))
        if os.name == "posix":
            self.assertEqual(stat.S_IMODE(self.config.stat().st_mode), 0o600)
        reloaded = MoonrakerClient(config_path=self.config)
        self.assertEqual(reloaded.snapshot().settings.api_key, self.api_key)
        self.assertTrue(api("/api/moonraker", {"url": self.url})["has_api_key"])

        with self.assertRaises(HTTPError) as invalid_url:
            api("/api/moonraker", {"url": "http://user:pass@localhost:7125"})
        self.assertEqual(invalid_url.exception.code, 400)
        self.assertTrue(api("/api/telemetry")["moonraker"]["has_api_key"])
        self.assertFalse(api("/api/moonraker", {"url": self.url, "api_key": ""})["has_api_key"])
        api("/api/moonraker", {"url": self.url, "api_key": self.api_key})
        new_url = self.url + "/other"
        self.assertEqual(api("/api/moonraker", {"url": new_url}), {"url": new_url, "has_api_key": False})
        self.assertEqual(MoonrakerClient(config_path=self.config).snapshot().settings.api_key, "")
