#!/usr/bin/env python3
"""Generate lightweight, 100% original MIT-licensed default 240x240 animated GIFs for Knomi-USB.

Pure Python 3 standard library (no Pillow required) using minimal-code-width LZW GIF89a encoding
so each 240x240 animation stays ~6-18 KB for fast USB-C installation.
"""

from __future__ import annotations

import math
import pathlib
import struct


# 8-color shared palette (3-bit color table -> tiny LZW compressed frames!)
PALETTE: list[tuple[int, int, int]] = [
    (0x00, 0x00, 0x00),  # 0: Jet black background
    (0xC0, 0x2F, 0x30),  # 1: Crimson accent
    (0x45, 0x11, 0x12),  # 2: Dark crimson
    (0xFF, 0xD1, 0x64),  # 3: Warm gold
    (0xF8, 0xFA, 0xFC),  # 4: Bright white
    (0x22, 0xC5, 0x5E),  # 5: Emerald green
    (0x0B, 0x3A, 0x1E),  # 6: Dark green
    (0x38, 0xBD, 0xF8),  # 7: Cyan/blue
]

W = 240
H = 240


def lzw_encode(indices: bytes, min_code_size: int = 3) -> bytes:
    """Standard GIF variable-length LZW encoder."""
    clear_code = 1 << min_code_size
    eoi_code = clear_code + 1

    out_bits = 0
    bit_count = 0
    out_bytes = bytearray()

    def emit(code: int, width: int) -> None:
        nonlocal out_bits, bit_count
        out_bits |= code << bit_count
        bit_count += width
        while bit_count >= 8:
            out_bytes.append(out_bits & 0xFF)
            out_bits >>= 8
            bit_count -= 8

    code_size = min_code_size + 1
    next_code = eoi_code + 1
    table: dict[bytes, int] = {bytes([i]): i for i in range(clear_code)}

    emit(clear_code, code_size)
    if not indices:
        emit(eoi_code, code_size)
    else:
        buf = bytes([indices[0]])
        for b in indices[1:]:
            nxt = buf + bytes([b])
            if nxt in table:
                buf = nxt
            else:
                emit(table[buf], code_size)
                if next_code < 4096:
                    table[nxt] = next_code
                    next_code += 1
                    if next_code > (1 << code_size) and code_size < 12:
                        code_size += 1
                else:
                    emit(clear_code, code_size)
                    table = {bytes([i]): i for i in range(clear_code)}
                    code_size = min_code_size + 1
                    next_code = eoi_code + 1
                buf = bytes([b])
        emit(table[buf], code_size)
        emit(eoi_code, code_size)

    if bit_count > 0:
        out_bytes.append(out_bits & 0xFF)

    # Split into GIF sub-blocks (max 255 bytes each)
    blocks = bytearray([min_code_size])
    for i in range(0, len(out_bytes), 255):
        chunk = out_bytes[i : i + 255]
        blocks.append(len(chunk))
        blocks.extend(chunk)
    blocks.append(0)
    return bytes(blocks)


def write_gif(path: pathlib.Path, frames: list[tuple[bytearray, int]]) -> None:
    """Write looping GIF89a from list of (240*240 palette-index buffer, delay_cs)."""
    out = bytearray()
    out.extend(b"GIF89a")
    # Global color table flag=1, color res=7, sort=0, size=2 (2^(2+1)=8 colors)
    out.extend(struct.pack("<HHBBB", W, H, 0xF2, 0, 0))
    for r, g, b in PALETTE:
        out.extend((r, g, b))
    # Netscape 2.0 infinite loop extension
    out.extend(b"\x21\xFF\x0BNETSCAPE2.0\x03\x01\x00\x00\x00")

    for pixels, delay_cs in frames:
        # Graphic Control Extension
        out.extend(struct.pack("<BBBBHBB", 0x21, 0xF9, 4, 0x04, delay_cs, 0, 0))
        # Image Descriptor
        out.extend(struct.pack("<BHHHHB", 0x2C, 0, 0, W, H, 0))
        out.extend(lzw_encode(bytes(pixels), min_code_size=3))

    out.append(0x3B)  # Trailer
    path.write_bytes(bytes(out))


def new_frame() -> bytearray:
    return bytearray(W * H)


def draw_circle(fb: bytearray, cx: int, cy: int, r: int, col: int) -> None:
    r2 = r * r
    y0, y1 = max(0, cy - r), min(H - 1, cy + r)
    x0, x1 = max(0, cx - r), min(W - 1, cx + r)
    for y in range(y0, y1 + 1):
        dy2 = (y - cy) * (y - cy)
        row = y * W
        for x in range(x0, x1 + 1):
            if (x - cx) * (x - cx) + dy2 <= r2:
                fb[row + x] = col


def draw_ring(fb: bytearray, cx: int, cy: int, r_outer: int, r_inner: int, col: int) -> None:
    ro2 = r_outer * r_outer
    ri2 = r_inner * r_inner
    for y in range(max(0, cy - r_outer), min(H, cy + r_outer + 1)):
        dy2 = (y - cy) * (y - cy)
        row = y * W
        for x in range(max(0, cx - r_outer), min(W, cx + r_outer + 1)):
            d2 = (x - cx) * (x - cx) + dy2
            if ri2 <= d2 <= ro2:
                fb[row + x] = col


def draw_rrect(fb: bytearray, x0: int, y0: int, w: int, h: int, r: int, col: int) -> None:
    r = min(r, w // 2, h // 2)
    x1, y1 = x0 + w - 1, y0 + h - 1
    for y in range(max(0, y0), min(H, y1 + 1)):
        row = y * W
        for x in range(max(0, x0), min(W, x1 + 1)):
            dx = 0
            dy = 0
            if x < x0 + r:
                dx = (x0 + r) - x
            elif x > x1 - r:
                dx = x - (x1 - r)
            if y < y0 + r:
                dy = (y0 + r) - y
            elif y > y1 - r:
                dy = y - (y1 - r)
            if dx * dx + dy * dy <= r * r:
                fb[row + x] = col


def draw_line(fb: bytearray, x0: int, y0: int, x1: int, y1: int, thick: int, col: int) -> None:
    steps = max(abs(x1 - x0), abs(y1 - y0), 1)
    rad = max(1, thick // 2)
    for i in range(steps + 1):
        x = int(round(x0 + (x1 - x0) * i / steps))
        y = int(round(y0 + (y1 - y0) * i / steps))
        draw_circle(fb, x, y, rad, col)


def make_standby() -> list[tuple[bytearray, int]]:
    # Smooth expressive eyes looking center -> left -> center -> right -> blink
    poses = [
        (0, 52, 1, 70),
        (-10, 52, 1, 55),
        (-10, 52, 2, 55),
        (0, 52, 1, 45),
        (10, 52, 1, 55),
        (10, 52, 2, 55),
        (0, 52, 1, 60),
        (0, 14, 1, 7),
        (0, 6, 1, 9),
        (0, 26, 1, 7),
    ]
    frames = []
    for gx, eh, rcol, cs in poses:
        fb = new_frame()
        draw_ring(fb, 120, 120, 114, 104, rcol)
        ey = 108 - eh // 2
        draw_rrect(fb, 84 - 16 + gx, ey, 32, eh, eh // 2, 4)
        draw_rrect(fb, 156 - 16 + gx, ey, 32, eh, eh // 2, 4)
        frames.append((fb, cs))
    return frames


def make_homing() -> list[tuple[bytearray, int]]:
    # Animated pulsing crimson/gold homing target crosshair
    frames = []
    for i in range(10):
        fb = new_frame()
        draw_ring(fb, 120, 120, 114, 105, 1)
        r = 26 + int(28 * (0.5 + 0.5 * math.sin(i * 2 * math.pi / 10)))
        draw_ring(fb, 120, 120, r, max(2, r - 6), 3)
        draw_rrect(fb, 117, 46, 6, 148, 3, 4)
        draw_rrect(fb, 46, 117, 148, 6, 3, 4)
        draw_circle(fb, 120, 120, 10, 1)
        draw_circle(fb, 120, 120, 5, 3)
        frames.append((fb, 10))
    return frames


def make_probing() -> list[tuple[bytearray, int]]:
    # Animated 3x3 bed mesh probing sweep
    pts = [(74 + c * 46, 74 + r * 46) for r in range(3) for c in range(3)]
    frames = []
    for active in range(len(pts)):
        fb = new_frame()
        draw_ring(fb, 120, 120, 114, 105, 7)
        # Subtle grid lines
        for k in (74, 120, 166):
            draw_rrect(fb, 68, k - 1, 104, 2, 1, 2)
            draw_rrect(fb, k - 1, 68, 2, 104, 1, 2)
        for idx, (px, py) in enumerate(pts):
            if idx < active:
                draw_circle(fb, px, py, 9, 5)
            elif idx == active:
                draw_ring(fb, px, py, 16, 11, 3)
                draw_circle(fb, px, py, 9, 4)
            else:
                draw_circle(fb, px, py, 7, 2)
        frames.append((fb, 16))
    return frames


def make_qgling() -> list[tuple[bytearray, int]]:
    # Animated gantry bar tilting left -> right -> level green
    angles = [-18, -10, 0, 10, 18, 10, 0, 0, 0]
    frames = []
    for idx, deg in enumerate(angles):
        fb = new_frame()
        leveled = idx >= 6
        draw_ring(fb, 120, 120, 114, 105, 5 if leveled else 3)
        rad = math.radians(deg)
        dx = int(round(62 * math.cos(rad)))
        dy = int(round(62 * math.sin(rad)))
        draw_line(fb, 120 - dx, 120 - dy, 120 + dx, 120 + dy, 12, 5 if leveled else 4)
        draw_circle(fb, 120 - dx, 120 - dy, 10, 3 if not leveled else 5)
        draw_circle(fb, 120 + dx, 120 + dy, 10, 3 if not leveled else 5)
        draw_circle(fb, 120, 120, 8, 1 if not leveled else 4)
        frames.append((fb, 16 if not leveled else 22))
    return frames


def make_printed() -> list[tuple[bytearray, int]]:
    # Celebratory emerald ring + animated checkmark
    frames = []
    for i in range(8):
        fb = new_frame()
        draw_ring(fb, 120, 120, 114, 102, 5 if i % 2 == 0 else 6)
        draw_circle(fb, 120, 120, 68, 6)
        if i >= 1:
            draw_line(fb, 84, 122, 110, 148, 14, 4)
        if i >= 2:
            draw_line(fb, 110, 148, 160, 94, 14, 5 if i % 2 == 0 else 4)
        frames.append((fb, 18 if i < 4 else 28))
    return frames


def main() -> int:
    out_dir = pathlib.Path(__file__).resolve().parent / "default_gifs"
    out_dir.mkdir(parents=True, exist_ok=True)
    generators = {
        "standby.gif": make_standby,
        "homing.gif": make_homing,
        "probing.gif": make_probing,
        "qgling.gif": make_qgling,
        "printed.gif": make_printed,
    }
    for name, fn in generators.items():
        dst = out_dir / name
        write_gif(dst, fn())
        print(f"Generated {dst.name:12s} ({dst.stat().st_size:,} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
