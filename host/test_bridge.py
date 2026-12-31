#!/usr/bin/env python3
"""Unit tests for host/knomi_usb_bridge.py (pure stdlib unittest)."""

from __future__ import annotations

import json
import pathlib
import tempfile
import unittest

from knomi_usb_bridge import (
    CAP_BED_MESH,
    CAP_CAN_EXTRUDE,
    CAP_CHAMBER_HEATER,
    CAP_CONTROL_ENABLED,
    CAP_ZTILT,
    KlipperUDSClient,
    build_telemetry_payload,
    compute_capabilities,
    crc16_ccitt,
    detect_chamber_object,
    encode_frame,
    is_printer_active,
    merge_klipper_status,
    resolve_printer_action,
    shorten_print_filename,
    validate_esp32s3_firmware_bin,
)
from knomi_gifs import (
    HAS_PIL,
    encode_cmd_frame,
    extract_gif_bytes,
    inspect_gif_header,
    normalize_gif_for_lvgl,
    normalize_gif_for_lvgl_isolated,
    normalize_slot_name,
    parse_framed_reply,
)
from knomi_studio import (
    EmbeddedBridgeBackend,
    HTML_PAGE,
    PresetStore,
    decode_share_payload,
    discover_gif_packs,
    encode_share_code,
    sanitize_preset_config,
)


class BridgeTests(unittest.TestCase):
    def test_crc16_matches_verified_firmware_vector(self) -> None:
        # Exact frame accepted by KNOMI V2 hardware during COM7 bench verification
        payload = {
            "seq": 1,
            "st": "printing",
            "ks": "ready",
            "nt": 218.5,
            "ntg": 220.0,
            "bt": 60.2,
            "btg": 60.0,
            "pr": 0.0,
            "v": 180.0,
            "ev": 10.5,
            "a": 12000,
            "fu": 1250.0,
        }
        frame = encode_frame(payload).decode("ascii").strip()
        self.assertTrue(frame.startswith("@K1,{"))
        self.assertTrue(frame.endswith("*0DDF"), f"Unexpected CRC in {frame}")

    def test_crc16_ccitt_standard_check_value(self) -> None:
        # Standard CRC-16/CCITT-FALSE check value for ASCII "123456789" is 0x29B1
        self.assertEqual(crc16_ccitt(b"123456789"), 0x29B1)

    def test_incremental_merge_and_float_dust_clamping(self) -> None:
        cache: dict = {}
        merge_klipper_status(
            cache,
            {
                "extruder": {"temperature": 30.51, "target": 0.0},
                "heater_bed": {"temperature": 32.25, "target": 0.0},
                "print_stats": {"state": "cancelled", "filament_used": 12154.45},
                "display_status": {"progress": 0.0},
                "virtual_sdcard": {"progress": 0.42},
                "motion_report": {"live_velocity": 2.84217e-14, "live_extruder_velocity": -0.01},
                "toolhead": {"max_accel": 2000.0},
                "webhooks": {"state": "ready"},
            },
        )
        # Incremental update modifies only nozzle temp and extruder velocity
        merge_klipper_status(
            cache,
            {
                "extruder": {"temperature": 215.14, "target": 220.0},
                "motion_report": {"live_extruder_velocity": -35.02},
            },
        )

        p = build_telemetry_payload(cache, seq=7, uds_connected=True)
        self.assertEqual(p["seq"], 7)
        self.assertEqual(p["st"], "cancelled")
        self.assertEqual(p["ks"], "ready")
        self.assertEqual(p["nt"], 215.1)
        self.assertEqual(p["ntg"], 220.0)
        self.assertEqual(p["bt"], 32.2)
        self.assertEqual(p["pr"], 0.42)  # Fell back to virtual_sdcard.progress
        self.assertEqual(p["v"], 0.0)    # 2.84e-14 clamped to 0.0
        self.assertEqual(p["ev"], -35.0)
        self.assertEqual(p["a"], 2000.0)

    def test_display_status_progress_takes_precedence(self) -> None:
        cache = {
            "display_status": {"progress": 0.67},
            "virtual_sdcard": {"progress": 0.42},
        }
        p = build_telemetry_payload(cache, seq=2, uds_connected=True)
        self.assertEqual(p["pr"], 0.67)

    def test_idle_extruder_residual_is_clamped(self) -> None:
        cache = {
            "print_stats": {"state": "cancelled"},
            "idle_timeout": {"state": "Ready"},
            "motion_report": {"live_velocity": 0.0, "live_extruder_velocity": 0.174},
            "webhooks": {"state": "ready"},
        }
        p = build_telemetry_payload(cache, seq=4, uds_connected=True)
        self.assertEqual(p["ev"], 0.0)

    def test_offline_state_when_uds_disconnected(self) -> None:
        cache = {
            "print_stats": {"state": "printing"},
            "webhooks": {"state": "ready"},
        }
        p = build_telemetry_payload(cache, seq=3, uds_connected=False)
        self.assertEqual(p["st"], "offline")
        self.assertEqual(p["ks"], "disconnected")
        # Round-trip JSON check
        encoded = encode_frame(p).decode("ascii").strip()
        body, crc_hex = encoded.rsplit("*", 1)
        self.assertEqual(int(crc_hex, 16), crc16_ccitt(body.encode("ascii")))
        decoded = json.loads(body[4:])
        self.assertEqual(decoded["st"], "offline")

    def test_knomi_status_macro_activity(self) -> None:
        cache = {
            "print_stats": {"state": "standby"},
            "webhooks": {"state": "ready"},
            "gcode_macro _KNOMI_STATUS": {"homing": True, "probing": False, "qgling": False},
        }
        p = build_telemetry_payload(cache, seq=9, uds_connected=True)
        self.assertEqual(p.get("act"), "homing")

    def test_gif_c_array_extraction_and_slot_aliases(self) -> None:
        sample_c = b"const uint8_t gif_standby_map[] = { 0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01, 0x00 };"
        raw = extract_gif_bytes(sample_c, "gif_standby.c")
        self.assertEqual(raw, b"GIF89a\x01\x00")
        self.assertEqual(normalize_slot_name("gif_standby.c"), "standby")
        self.assertEqual(normalize_slot_name("gif_print.c"), "printing")
        self.assertEqual(normalize_slot_name("gif_printed.c"), "printed")

    def test_cmd_frame_round_trip(self) -> None:
        line = encode_cmd_frame("@K1CR", {"op": "get", "ok": 1, "accent": "#C02F30"}).decode("ascii").strip()
        parsed = parse_framed_reply(line, "@K1CR")
        self.assertIsNotNone(parsed)
        assert parsed is not None
        self.assertEqual(parsed["accent"], "#C02F30")

    def test_adaptive_idle_detection(self) -> None:
        self.assertFalse(is_printer_active({"st": "standby", "ntg": 0.0, "btg": 0.0, "v": 0.0, "ev": 0.0}))
        self.assertTrue(is_printer_active({"st": "standby", "ntg": 210.0, "btg": 0.0, "v": 0.0, "ev": 0.0}))
        self.assertTrue(is_printer_active({"st": "printing", "ntg": 0.0, "btg": 0.0, "v": 0.0, "ev": 0.0}))
        self.assertTrue(is_printer_active({"st": "standby", "act": "homing", "ntg": 0.0, "btg": 0.0, "v": 0.0, "ev": 0.0}))

    def test_preset_store_and_share_code_round_trip(self) -> None:
        cfg = {
            "accent": "#06b6d4",
            "value": "#fde047",
            "bed": "#818cf8",
            "bg": "#000000",
            "brightness": 12,
            "stale_brightness": 6,
            "rotation": 6,
            "default_page": 1,
            "use_gifs": True,
            "gif_temps": False,
            "print_gif": False,
        }
        code = encode_share_code("Neon Bench", cfg)
        self.assertTrue(code.startswith("KNOMI1:"))
        decoded = decode_share_payload(f"http://kevin.local:6969/?preset={code}")
        self.assertEqual(decoded["name"], "Neon Bench")
        self.assertEqual(decoded["config"]["accent"], "#06B6D4")
        self.assertEqual(decoded["config"]["rotation"], 6)
        self.assertFalse(decoded["config"]["gif_temps"])

        with tempfile.TemporaryDirectory() as td:
            store = PresetStore(pathlib.Path(td) / "presets.json")
            saved = store.save("Neon Bench", cfg)
            self.assertFalse(saved["builtin"])
            self.assertEqual(saved["config"]["rotation"], 6)
            names = [p["name"] for p in store.list_all()]
            self.assertIn("Neon Bench", names)
            self.assertTrue(store.delete(saved["id"]))
            self.assertNotIn("Neon Bench", [p["name"] for p in store.list_all()])

    def test_gif_header_inspection_and_default_pack_compatibility(self) -> None:
        default_dir = pathlib.Path(__file__).resolve().parent / "default_gifs"
        for gif_path in sorted(default_dir.glob("*.gif")):
            raw = gif_path.read_bytes()
            info = inspect_gif_header(raw)
            self.assertEqual(info["version"], "GIF89a", gif_path.name)
            self.assertTrue(info["has_gct"], gif_path.name)
            self.assertLessEqual(info["width"], 240, gif_path.name)
            self.assertLessEqual(info["height"], 240, gif_path.name)
            out, note = normalize_gif_for_lvgl(raw)
            self.assertEqual(out, raw)
            self.assertEqual(note, "")

    def test_gif_no_gct_and_oversized_detection_or_conversion(self) -> None:
        # Minimal valid 1x1 GIF89a with NO Global Color Table (packed byte 0x00) and a Local Color Table
        no_gct_gif = (
            b"GIF89a"
            b"\x01\x00\x01\x00\x00\x00\x00"  # 1x1, packed=0x00 (no GCT!)
            b"\x2c\x00\x00\x00\x00\x01\x00\x01\x00\x80"  # image desc 1x1, LCT size=2
            b"\x00\x00\x00\xff\xff\xff"  # LCT (black, white)
            b"\x02\x02\x4c\x01\x00"      # LZW data for 1 pixel
            b"\x3b"                      # trailer
        )
        info = inspect_gif_header(no_gct_gif)
        self.assertEqual(info["version"], "GIF89a")
        self.assertFalse(info["has_gct"])

        if HAS_PIL:
            import io
            from PIL import Image

            converted, note = normalize_gif_for_lvgl(no_gct_gif, max_dim=240, bg_hex="#FFFFFF")
            cinfo = inspect_gif_header(converted)
            self.assertEqual(cinfo["version"], "GIF89a")
            self.assertTrue(cinfo["has_gct"])
            self.assertIn("no global color table", note)

            # Also verify oversized 320x320 animated GIF gets resized to 240x240 GIF89a+GCT
            f1 = Image.new("RGBA", (320, 320), (255, 0, 0, 255))
            f2 = Image.new("RGBA", (320, 320), (0, 255, 0, 255))
            buf = io.BytesIO()
            f1.save(buf, format="GIF", save_all=True, append_images=[f2], duration=100, loop=0)
            resized, rnote = normalize_gif_for_lvgl(buf.getvalue(), max_dim=240, bg_hex="#000000")
            rinfo = inspect_gif_header(resized)
            self.assertEqual(rinfo["version"], "GIF89a")
            self.assertTrue(rinfo["has_gct"])
            self.assertEqual(rinfo["width"], 240)
            self.assertEqual(rinfo["height"], 240)
            self.assertIn("320x320", rnote)
        else:
            with self.assertRaises(ValueError):
                normalize_gif_for_lvgl(no_gct_gif)

    def test_chamber_detection_capabilities_and_telemetry(self) -> None:
        avail = {
            "extruder",
            "heater_bed",
            "heater_generic chamber",
            "z_tilt_ng",
            "bed_mesh",
            "gcode_macro LOAD_FILAMENT",
            "gcode_macro UNLOAD_FILAMENT",
        }
        chm_obj, is_htr = detect_chamber_object(avail)
        self.assertEqual(chm_obj, "heater_generic chamber")
        self.assertTrue(is_htr)

        status = {
            "extruder": {"temperature": 210.0, "target": 210.0, "can_extrude": True},
            "heater_bed": {"temperature": 60.0, "target": 60.0},
            "heater_generic chamber": {"temperature": 44.3, "target": 50.0},
            "print_stats": {"state": "standby"},
            "webhooks": {"state": "ready"},
        }
        caps = compute_capabilities(avail, status, control_enabled=True, chamber_obj=chm_obj, chamber_is_heater=is_htr)
        self.assertTrue(caps["has_ztilt"])
        self.assertTrue(caps["has_bed_mesh"])
        self.assertTrue(caps["has_chamber_heater"])
        self.assertTrue(caps["can_extrude"])
        self.assertTrue(caps["mask"] & CAP_CONTROL_ENABLED)
        self.assertTrue(caps["mask"] & CAP_ZTILT)
        self.assertTrue(caps["mask"] & CAP_BED_MESH)
        self.assertTrue(caps["mask"] & CAP_CAN_EXTRUDE)
        self.assertTrue(caps["mask"] & CAP_CHAMBER_HEATER)

        p = build_telemetry_payload(status, seq=11, uds_connected=True, chamber_obj=chm_obj, caps_mask=caps["mask"])
        self.assertEqual(p["ct"], 44.3)
        self.assertEqual(p["ctg"], 50.0)
        self.assertEqual(p["caps"], caps["mask"])

    def test_printer_action_allowlist_and_safety_interlocks(self) -> None:
        caps = {
            "has_qgl": False,
            "has_ztilt": True,
            "has_bed_mesh": True,
            "has_chamber_heater": True,
            "chamber_object": "heater_generic chamber",
            "has_load_macro": True,
            "has_unload_macro": False,
            "can_extrude": False,
        }
        # Read-only mode blocks everything
        g, _, err = resolve_printer_action({"act": "home"}, caps, control_enabled=False)
        self.assertIsNone(g)
        self.assertIn("READ-ONLY", err)

        # Level maps dynamically to Z_TILT_ADJUST
        g, msg, err = resolve_printer_action({"act": "level"}, caps, control_enabled=True)
        self.assertEqual(g, "Z_TILT_ADJUST")
        self.assertEqual(err, "")

        # Cold extrusion is strictly blocked
        g, _, err = resolve_printer_action({"act": "extrude", "dist": 25}, caps, control_enabled=True)
        self.assertIsNone(g)
        self.assertIn("HEAT", err)

        # Hot extrusion clamps safely
        caps["can_extrude"] = True
        g, msg, err = resolve_printer_action({"act": "extrude", "dist": 500, "speed": 9999}, caps, control_enabled=True)
        self.assertIn("G1 E100.0 F600", g or "")
        self.assertEqual(err, "")

        # Temperature clamping + chamber heater support
        g, _, _ = resolve_printer_action({"act": "set_temp", "heater": "extruder", "target": 999}, caps, control_enabled=True)
        self.assertEqual(g, "SET_HEATER_TEMPERATURE HEATER=extruder TARGET=320")
        g, _, _ = resolve_printer_action({"act": "set_temp", "heater": "chamber", "target": 55}, caps, control_enabled=True)
        self.assertEqual(g, "SET_HEATER_TEMPERATURE HEATER=chamber TARGET=55")

        # Unknown / arbitrary injection rejected
        g, _, err = resolve_printer_action({"act": "FIRMWARE_RESTART"}, caps, control_enabled=True)
        self.assertIsNone(g)
        self.assertTrue(err.startswith("UNKNOWN"))

    def test_preheat_presets_preserved_in_share_code(self) -> None:
        cfg = {
            "accent": "#C02F30",
            "sleep_min": 10,
            "presets": {"pla": [205, 55], "petg": [235, 75], "abs": [260, 100]},
        }
        code = encode_share_code("Custom Temps", cfg)
        decoded = decode_share_payload(code)
        self.assertEqual(decoded["config"]["sleep_min"], 10)
        self.assertEqual(decoded["config"]["presets"]["pla"], [205, 55])
        self.assertEqual(decoded["config"]["presets"]["abs"], [260, 100])

    def test_rich_print_telemetry_and_firmware_bin_validation(self) -> None:
        self.assertEqual(shorten_print_filename("voron/parts/stealthburner_body_v2.gcode", 18), "stealthburner_bod~")
        status = {
            "extruder": {"temperature": 220.0, "target": 220.0},
            "heater_bed": {"temperature": 60.0, "target": 60.0},
            "print_stats": {
                "state": "printing",
                "filename": "jobs/benchy_test.gcode",
                "print_duration": 600.0,
                "filament_used": 1500.0,
                "info": {"current_layer": 40, "total_layer": 120},
            },
            "display_status": {"progress": 0.5},
            "fan": {"speed": 0.8},
            "webhooks": {"state": "ready"},
        }
        p = build_telemetry_payload(status, seq=1, uds_connected=True, host_url="kevin.local:6969")
        self.assertEqual(p["fn"], "benchy_test")
        self.assertEqual(p["et"], 600)
        self.assertEqual(p["rem"], 600)
        self.assertEqual(p["ly"], 40)
        self.assertEqual(p["lt"], 120)
        self.assertEqual(p["fan"], 80)
        self.assertEqual(p["host"], "kevin.local:6969")

        # Valid ESP32-S3 magic image passes; wrong magic / too small fail
        validate_esp32s3_firmware_bin(b"\xE9" + b"\x00" * 120_000)
        with self.assertRaises(ValueError):
            validate_esp32s3_firmware_bin(b"\x00" * 120_000)
        with self.assertRaises(ValueError):
            validate_esp32s3_firmware_bin(b"\xE9" * 1024)

    def test_optional_gif_packs_discovery_and_lvgl_compatibility(self) -> None:
        packs = discover_gif_packs()
        self.assertGreaterEqual(len(packs), 2)
        self.assertEqual(packs[0]["id"], "default")
        self.assertTrue(packs[0]["is_default"])
        pack_ids = [p["id"] for p in packs]
        self.assertIn("boykisser-dark", pack_ids)

        bk_dir = pathlib.Path(__file__).resolve().parent / "gif_packs" / "boykisser-dark"
        gifs = sorted(bk_dir.glob("*.gif"))
        self.assertEqual(len(gifs), 10)
        self.assertFalse((bk_dir / "print_ok.gif").exists())
        self.assertTrue((bk_dir / "heating_nozzle.gif").exists())
        self.assertTrue((bk_dir / "heating_bed.gif").exists())
        self.assertEqual(
            (bk_dir / "heating_nozzle.gif").read_bytes(),
            (bk_dir / "heating_bed.gif").read_bytes(),
        )
        for gp in gifs:
            raw = gp.read_bytes()
            info = inspect_gif_header(raw)
            self.assertEqual(info["version"], "GIF89a", gp.name)
            self.assertTrue(info["has_gct"], gp.name)
            self.assertLessEqual(info["width"], 240, gp.name)
            self.assertLessEqual(info["height"], 240, gp.name)
            out, note = normalize_gif_for_lvgl(raw)
            self.assertEqual(out, raw, gp.name)
            self.assertEqual(note, "", gp.name)

    def test_embedded_backend_start_install_pack_delegates(self) -> None:
        calls: list[tuple[pathlib.Path, str, bool]] = []

        class FakeCtrl:
            def start_install_pack(
                self, pack_dir: pathlib.Path, pack_name: str, clear_other: bool = False
            ) -> dict[str, object]:
                calls.append((pack_dir, pack_name, clear_other))
                return {"started": True, "pack": pack_name}

        backend = EmbeddedBridgeBackend(FakeCtrl())
        res = backend.start_install_pack("boykisser-dark")
        self.assertEqual(res, {"started": True, "pack": "Boykisser Dark"})
        self.assertEqual(len(calls), 1)
        pack_dir, pack_name, clear_other = calls[0]
        self.assertEqual(pack_dir.name, "boykisser-dark")
        self.assertEqual(pack_name, "Boykisser Dark")
        self.assertTrue(clear_other)

    def test_idle_dim_color_aliases_and_studio_ui_labels(self) -> None:
        san = sanitize_preset_config(
            {
                "primary": "#e11d48",
                "secondary": "#0ea5e9",
                "sleep_min": 5,
                "sleep_brightness": 22,
            }
        )
        self.assertEqual(san["accent"], "#E11D48")
        self.assertEqual(san["bed"], "#0EA5E9")
        self.assertEqual(san["sleep_min"], 5)
        self.assertEqual(san["sleep_brightness"], 15)

        code = encode_share_code("Dim Mode", {"accent": "#C02F30", "sleep_min": 10, "sleep_brightness": 3})
        decoded = decode_share_payload(code)
        self.assertEqual(decoded["config"]["sleep_brightness"], 3)

        for needle in (">Primary<", ">Secondary<", ">Values<", ">Background<", "Dim Brightness", "sleep_brightness", "selCompleteSec", "complete_sec"):
            self.assertIn(needle, HTML_PAGE)

        cs = sanitize_preset_config({"complete_sec": 99999})
        self.assertEqual(cs["complete_sec"], 7200)
        cs_code = encode_share_code("Complete Timeout", {"accent": "#C02F30", "complete_sec": 300})
        self.assertEqual(decode_share_payload(cs_code)["config"]["complete_sec"], 300)

    def test_lite_subscription_omits_motion_and_toolhead(self) -> None:
        sent: list[tuple[str, object]] = []
        cli = KlipperUDSClient("/tmp/unused.sock", lite=True)
        cli._pending[1] = "objects/list"
        cli._send_request = lambda method, params=None: sent.append((method, params)) or 2  # type: ignore[method-assign]
        cli._handle_message(
            {
                "id": 1,
                "result": {
                    "objects": [
                        "extruder",
                        "heater_bed",
                        "print_stats",
                        "motion_report",
                        "toolhead",
                        "webhooks",
                    ]
                },
            }
        )
        self.assertEqual(len(sent), 1)
        method, params = sent[0]
        self.assertEqual(method, "objects/subscribe")
        assert isinstance(params, dict)
        objs = params["objects"]
        self.assertIn("extruder", objs)
        self.assertNotIn("motion_report", objs)
        self.assertNotIn("toolhead", objs)

    def test_isolated_gif_normalization(self) -> None:
        default_standby = (pathlib.Path(__file__).resolve().parent / "default_gifs" / "standby.gif").read_bytes()
        out, note = normalize_gif_for_lvgl_isolated(default_standby)
        self.assertEqual(out, default_standby)
        self.assertEqual(note, "")

        if HAS_PIL:
            no_gct_gif = (
                b"GIF89a\x01\x00\x01\x00\x00\x00\x00"
                b"\x2c\x00\x00\x00\x00\x01\x00\x01\x00\x80"
                b"\x00\x00\x00\xff\xff\xff"
                b"\x02\x02\x4c\x01\x00\x3b"
            )
            conv, cnote = normalize_gif_for_lvgl_isolated(no_gct_gif, max_dim=240, bg_hex="#000000")
            cinfo = inspect_gif_header(conv)
            self.assertEqual(cinfo["version"], "GIF89a")
            self.assertTrue(cinfo["has_gct"])
            self.assertIn("no global color table", cnote)


if __name__ == "__main__":
    unittest.main()
