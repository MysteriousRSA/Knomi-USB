#!/usr/bin/env python3
"""Windows/Linux bench sender for Knomi-USB firmware verification.

Opens the CH340K serial port WITHOUT asserting DTR/RTS (avoiding ESP32-S3 reset),
streams framed CRC-16 telemetry at 4 Hz, reads @K1R heartbeats from the KNOMI V2,
and optionally pauses to verify >1.5 s STALE detection and live recovery.
"""

from __future__ import annotations

import argparse
import json
import math
import sys
import time

import serial


def crc16_ccitt(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def encode_frame(payload: dict) -> bytes:
    body = "@K1," + json.dumps(payload, separators=(",", ":"))
    raw = body.encode("utf-8")
    crc = crc16_ccitt(raw)
    return f"{body}*{crc:04X}\n".encode("ascii")


def open_non_resetting_serial(port: str, baud: int) -> serial.Serial:
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 0.05
    ser.write_timeout = 0.5
    ser.dtr = False
    ser.rts = False
    ser.open()
    # Re-assert low right after open for Windows CH340 driver safety
    ser.dtr = False
    ser.rts = False
    return ser


def drain_replies(ser: serial.Serial, rx_buf: bytearray) -> list[str]:
    lines: list[str] = []
    chunk = ser.read(ser.in_waiting or 1)
    if chunk:
        rx_buf.extend(chunk)
        while b"\n" in rx_buf:
            idx = rx_buf.index(b"\n")
            raw_line = bytes(rx_buf[:idx]).rstrip(b"\r")
            del rx_buf[: idx + 1]
            if raw_line:
                lines.append(raw_line.decode("utf-8", errors="replace"))
    return lines


def main() -> int:
    parser = argparse.ArgumentParser(description="Bench telemetry sender for Knomi-USB")
    parser.add_argument("--port", default="COM7", help="Serial port (default: COM7)")
    parser.add_argument("--baud", type=int, default=115200, help="Baud rate (default: 115200)")
    parser.add_argument("--hz", type=float, default=4.0, help="Transmit rate in Hz (default: 4.0)")
    parser.add_argument("--duration", type=float, default=15.0, help="Total test duration in seconds (default: 15)")
    parser.add_argument(
        "--stale-gap",
        type=float,
        default=3.0,
        help="Optional silence gap in the middle to verify STALE >1.5s and recovery (default: 3.0s, 0 to disable)",
    )
    args = parser.parse_args()

    period = 1.0 / max(args.hz, 0.5)
    rx_buf = bytearray()
    seq = 0
    heartbeats = 0

    print(f"Opening {args.port} @ {args.baud} (DTR=False, RTS=False)...")
    with open_non_resetting_serial(args.port, args.baud) as ser:
        start = time.monotonic()
        gap_start = args.duration * 0.45 if args.stale_gap > 0 else -1.0
        gap_end = gap_start + args.stale_gap if gap_start > 0 else -1.0
        in_gap_announced = False
        recovered_announced = False

        next_tx = start
        while True:
            now = time.monotonic()
            elapsed = now - start
            if elapsed >= args.duration:
                break

            for line in drain_replies(ser, rx_buf):
                if line.startswith("@K1R,"):
                    heartbeats += 1
                print(f"  [RX] {line}")

            if gap_start > 0 and gap_start <= elapsed < gap_end:
                if not in_gap_announced:
                    print(f"--- Pausing TX for {args.stale_gap:.1f}s to verify STALE indicator (>1.5s) ---")
                    in_gap_announced = True
                time.sleep(0.05)
                continue

            if in_gap_announced and not recovered_announced:
                print("--- Resuming TX to verify automatic recovery from STALE ---")
                recovered_announced = True
                next_tx = now

            if now >= next_tx:
                seq += 1
                prog = min(1.0, elapsed / max(args.duration, 1.0))
                # Simulate realistic K1 Max printing telemetry with alternating extrude/retract
                phase = elapsed * 1.4
                speed = 180.0 + 70.0 * math.sin(phase)
                ext_vel = -35.0 if (seq % 10 == 0) else round(10.5 + 4.5 * math.sin(phase), 1)
                payload = {
                    "seq": seq,
                    "st": "printing" if prog < 0.92 else "complete",
                    "ks": "ready",
                    "nt": round(218.5 + 1.5 * math.sin(phase * 0.5), 1),
                    "ntg": 220.0,
                    "bt": round(59.8 + 0.4 * math.cos(phase * 0.3), 1),
                    "btg": 60.0,
                    "pr": round(prog, 3),
                    "v": round(max(0.0, speed), 1),
                    "ev": ext_vel,
                    "a": 12000 if (seq % 16) < 8 else 20000,
                    "fu": round(1250.0 + elapsed * 18.0, 1),
                }
                frame = encode_frame(payload)
                ser.write(frame)
                ser.flush()
                if seq <= 3 or seq % 4 == 0:
                    print(f"  [TX #{seq:03d}] {frame.decode('ascii').strip()}")
                next_tx += period
            else:
                time.sleep(min(0.02, next_tx - now))

        # Drain any final heartbeat
        t_end = time.monotonic() + 0.3
        while time.monotonic() < t_end:
            for line in drain_replies(ser, rx_buf):
                if line.startswith("@K1R,"):
                    heartbeats += 1
                print(f"  [RX] {line}")

    print(f"Done: sent {seq} frames, received {heartbeats} @K1R heartbeats.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
