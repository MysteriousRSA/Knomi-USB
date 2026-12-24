#!/usr/bin/env python3
"""Generate lightweight, 100% original MIT-licensed Stealth Visor default 240x240 animated GIFs.

Pure Python 3 standard library (no Pillow required) using minimal-code-width LZW GIF89a encoding
with a shared 16-color Global Color Table so each 240x240 animation stays ~10-28 KB for fast
USB-C installation.

Visual language: Knomi-USB Concept AB-1 "Stealth Ring" + Original Concept A Stealth Visor eyes.
"""

from __future__ import annotations

import math
import pathlib
import struct


# 16-color (4-bit) Stealth Ring palette
PALETTE: list[tuple[int, int, int]] = [
    (0x00, 0x00, 0x00),  # 0: Jet black background
    (0x0B, 0x0F, 0x17),  # 1: Visor interior fill
    (0x16, 0x1B, 0x26),  # 2: Dark slate surface
    (0x26, 0x2E, 0x3D),  # 3: Subtle slate border / dim tick
    (0x40, 0x4A, 0x5C),  # 4: Visor rim / temple lugs
    (0x94, 0xA3, 0xB8),  # 5: Muted slate highlight
    (0xF8, 0xFA, 0xFC),  # 6: Crisp white
    (0xFB, 0x0E, 0x2A),  # 7: Vivid crimson accent
    (0x7A, 0x0A, 0x18),  # 8: Soft crimson glow
    (0x3B, 0x07, 0x10),  # 9: Deep crimson outer glow
    (0xFF, 0xE4, 0xE8),  # 10: Warm-pale crimson eye core
    (0x25, 0x63, 0xEB),  # 11: Cobalt blue accent
    (0x10, 0x2A, 0x63),  # 12: Soft cobalt glow
    (0xDB, 0xEA, 0xFE),  # 13: Ice-blue eye core
    (0x22, 0xC5, 0x5E),  # 14: Emerald green accent
    (0x0B, 0x3A, 0x1E),  # 15: Soft emerald glow
]

W = 240
H = 240


def lzw_encode(indices: bytes, min_code_size: int = 4) -> bytes:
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

    blocks = bytearray([min_code_size])
    for i in range(0, len(out_bytes), 255):
        chunk = out_bytes[i : i + 255]
        blocks.append(len(chunk))
        blocks.extend(chunk)
    blocks.append(0)
    return bytes(blocks)


def write_gif(path: pathlib.Path, frames: list[tuple[bytearray, int]]) -> None:
    """Write looping GIF89a with shared 16-color Global Color Table."""
    out = bytearray()
    out.extend(b"GIF89a")
    # Global color table flag=1, color res=7, sort=0, size=3 (2^(3+1)=16 colors)
    out.extend(struct.pack("<HHBBB", W, H, 0xF3, 0, 0))
    for r, g, b in PALETTE:
        out.extend((r, g, b))
    # Netscape 2.0 infinite loop extension
    out.extend(b"\x21\xFF\x0BNETSCAPE2.0\x03\x01\x00\x00\x00")

    for pixels, delay_cs in frames:
        out.extend(struct.pack("<BBBBHBB", 0x21, 0xF9, 4, 0x04, delay_cs, 0, 0))
        out.extend(struct.pack("<BHHHHB", 0x2C, 0, 0, W, H, 0))
        out.extend(lzw_encode(bytes(pixels), min_code_size=4))

    out.append(0x3B)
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


def draw_line(fb: bytearray, x0: int, y0: int, x1: int, y1: int, thick: int, col: int) -> None:
    steps = max(abs(x1 - x0), abs(y1 - y0), 1)
    rad = max(0, thick // 2)
    for i in range(steps + 1):
        x = int(round(x0 + (x1 - x0) * i / steps))
        y = int(round(y0 + (y1 - y0) * i / steps))
        if rad == 0:
            if 0 <= x < W and 0 <= y < H:
                fb[y * W + x] = col
        else:
            draw_circle(fb, x, y, rad, col)


def fill_poly(fb: bytearray, pts: list[tuple[float, float]], col: int) -> None:
    """Scanline polygon fill (pure Python, zero dependencies)."""
    if len(pts) < 3:
        return
    min_y = max(0, int(math.floor(min(p[1] for p in pts))))
    max_y = min(H - 1, int(math.ceil(max(p[1] for p in pts))))
    n = len(pts)
    for y in range(min_y, max_y + 1):
        yf = y + 0.5
        xs: list[float] = []
        j = n - 1
        for i in range(n):
            xi, yi = pts[i]
            xj, yj = pts[j]
            if (yi <= yf < yj) or (yj <= yf < yi):
                xs.append(xi + (yf - yi) * (xj - xi) / (yj - yi))
            j = i
        xs.sort()
        row = y * W
        for k in range(0, len(xs) - 1, 2):
            x0 = max(0, int(math.ceil(xs[k])))
            x1 = min(W - 1, int(math.floor(xs[k + 1])))
            for x in range(x0, x1 + 1):
                fb[row + x] = col


def stroke_poly(fb: bytearray, pts: list[tuple[float, float]], thick: int, col: int) -> None:
    n = len(pts)
    for i in range(n):
        x0, y0 = pts[i]
        x1, y1 = pts[(i + 1) % n]
        draw_line(fb, int(round(x0)), int(round(y0)), int(round(x1)), int(round(y1)), thick, col)


def _catmull_rom_closed(pts: list[tuple[float, float]], segs: int = 8) -> list[tuple[float, float]]:
    n = len(pts)
    out: list[tuple[float, float]] = []
    for i in range(n):
        p0 = pts[(i - 1) % n]
        p1 = pts[i]
        p2 = pts[(i + 1) % n]
        p3 = pts[(i + 2) % n]
        for j in range(segs):
            t = j / segs
            t2, t3 = t * t, t * t * t
            x = 0.5 * ((2 * p1[0]) + (-p0[0] + p2[0]) * t + (2 * p0[0] - 5 * p1[0] + 4 * p2[0] - p3[0]) * t2 + (-p0[0] + 3 * p1[0] - 3 * p2[0] + p3[0]) * t3)
            y = 0.5 * ((2 * p1[1]) + (-p0[1] + p2[1]) * t + (2 * p0[1] - 5 * p1[1] + 4 * p2[1] - p3[1]) * t2 + (-p0[1] + 3 * p1[1] - 3 * p2[1] + p3[1]) * t3)
            out.append((x, y))
    return out


# Precompute roomier horizontal Stealth Visor base polygon (~148x64 around cx=120, cy=106)
_VISOR_REL_CTRL = [
    (0.0, -22.5),
    (30.5, -26.0),
    (53.5, -23.2),
    (57.5, -2.5),
    (51.0, 17.5),
    (29.0, 24.5),
    (12.5, 18.0),
    (0.0, 13.8),
    (-12.5, 18.0),
    (-29.0, 24.5),
    (-51.0, 17.5),
    (-57.5, -2.5),
    (-53.5, -23.2),
    (-30.5, -26.0),
]
_VISOR_REL = _catmull_rom_closed(_VISOR_REL_CTRL, segs=6)


def draw_tick_ring(fb: bytearray, ring_col: int, tick_col: int = 3) -> None:
    draw_ring(fb, 120, 120, 112, 107, ring_col)
    for i in range(0, 60, 2):
        ang = math.radians(i * 6 - 90)
        major = (i % 5 == 0)
        r0 = 96 if major else 99
        r1 = 103
        x0 = int(round(120 + math.cos(ang) * r0))
        y0 = int(round(120 + math.sin(ang) * r0))
        x1 = int(round(120 + math.cos(ang) * r1))
        y1 = int(round(120 + math.sin(ang) * r1))
        draw_line(fb, x0, y0, x1, y1, 2 if major else 1, tick_col)


def draw_visor(fb: bytearray, cx: int = 120, cy: int = 106) -> None:
    left_lug = [(cx - 61.5, cy - 11.5), (cx - 68.5, cy - 13.2), (cx - 67.0, cy + 6.5), (cx - 60.8, cy + 8.5)]
    right_lug = [(cx + 61.5, cy - 11.5), (cx + 68.5, cy - 13.2), (cx + 67.0, cy + 6.5), (cx + 60.8, cy + 8.5)]
    fill_poly(fb, left_lug, 1)
    stroke_poly(fb, left_lug, 2, 4)
    fill_poly(fb, right_lug, 1)
    stroke_poly(fb, right_lug, 2, 4)

    poly = [(cx + x, cy + y) for x, y in _VISOR_REL]
    fill_poly(fb, poly, 1)
    stroke_poly(fb, poly, 2, 4)


def draw_rrect_filled(fb: bytearray, cx: int, cy: int, rx: int, ry: int, col: int) -> None:
    """Filled rounded capsule / oval centered at (cx, cy)."""
    rad = min(rx, ry)
    x0, y0 = cx - rx, cy - ry
    x1, y1 = cx + rx, cy + ry
    for y in range(max(0, y0), min(H, y1 + 1)):
        dy = 0
        if y < y0 + rad:
            dy = (y0 + rad) - y
        elif y > y1 - rad:
            dy = y - (y1 - rad)
        row = y * W
        for x in range(max(0, x0), min(W, x1 + 1)):
            dx = 0
            if x < x0 + rad:
                dx = (x0 + rad) - x
            elif x > x1 - rad:
                dx = x - (x1 - rad)
            if dx * dx + dy * dy <= rad * rad:
                fb[row + x] = col


def draw_halfmoon_eye(
    fb: bytearray,
    cx: int,
    cy: int,
    rx: int,
    ry: int,
    core_col: int,
    glow_col: int,
    outer_glow: int | None = None,
) -> None:
    if outer_glow is not None:
        fill_poly(fb, _dome_pts(cx, cy + 1, rx + 5, ry + 4), outer_glow)
    fill_poly(fb, _dome_pts(cx, cy + 1, rx + 2, ry + 2), glow_col)
    fill_poly(fb, _dome_pts(cx, cy, rx, ry), core_col)


def _dome_pts(cx: int, cy: int, rx: int, ry: int) -> list[tuple[float, float]]:
    pts: list[tuple[float, float]] = []
    steps = 18
    for i in range(steps + 1):
        a = math.pi + math.pi * i / steps
        pts.append((cx + math.cos(a) * rx, cy + ry * 0.48 + math.sin(a) * ry))
    for i in range(1, steps):
        t = i / steps
        x = cx + rx * (1.0 - 2.0 * t)
        y = cy + ry * 0.48 - math.sin(t * math.pi) * (ry * 0.24)
        pts.append((x, y))
    return pts


def draw_happy_arch(fb: bytearray, cx: int, cy: int, rx: int, ry: int, thick: int, core_col: int, glow_col: int) -> None:
    """Bold joyful hollow crescent smiling eye ⌒."""
    pts: list[tuple[float, float]] = []
    steps = 20
    for i in range(steps + 1):
        a = math.radians(196 + (148 * i / steps))
        pts.append((cx + math.cos(a) * rx, cy + ry * 0.72 + math.sin(a) * ry))
    for i in range(len(pts) - 1):
        draw_line(fb, int(round(pts[i][0])), int(round(pts[i][1])), int(round(pts[i + 1][0])), int(round(pts[i + 1][1])), thick + 4, glow_col)
    for i in range(len(pts) - 1):
        draw_line(fb, int(round(pts[i][0])), int(round(pts[i][1])), int(round(pts[i + 1][0])), int(round(pts[i + 1][1])), thick, core_col)


def draw_focus_eye(fb: bytearray, cx: int, cy: int, rx: int, ry: int, core_col: int, glow_col: int) -> None:
    """Sleek flat-topped narrow analytical slit eye."""
    draw_rrect_filled(fb, cx, cy, rx + 2, ry + 2, glow_col)
    draw_rrect_filled(fb, cx, cy, rx, ry, core_col)
    # Flatten top edge slightly for focused squint
    for y in range(max(0, cy - ry), min(H, cy)):
        row = y * W
        for x in range(max(0, cx - rx + 2), min(W, cx + rx - 1)):
            fb[row + x] = core_col


def draw_alert_eye(fb: bytearray, cx: int, cy: int, rx: int, ry: int, core_col: int, glow_col: int, outer_glow: int) -> None:
    """Tall, wide-open scanning alert capsule eye."""
    draw_rrect_filled(fb, cx, cy, rx + 4, ry + 4, outer_glow)
    draw_rrect_filled(fb, cx, cy, rx + 2, ry + 2, glow_col)
    draw_rrect_filled(fb, cx, cy, rx, ry, core_col)


def draw_blink_slit(fb: bytearray, cx: int, cy: int, rx: int, ry: int, core_col: int, glow_col: int) -> None:
    """Full-width horizontal slit blink (stays wide, closes vertically)."""
    draw_rrect_filled(fb, cx, cy, rx + 2, ry + 2, glow_col)
    draw_rrect_filled(fb, cx, cy, rx, ry, core_col)


def make_standby() -> list[tuple[bytearray, int]]:
    # Relaxed medium Concept A dome eyes + crisp full-width slit blink
    poses = [
        (0,  0, False, 7, 75),
        (-6, 0, False, 7, 55),
        (-6, 0, False, 8, 55),
        (0,  0, False, 7, 45),
        (6,  0, False, 7, 55),
        (6,  0, False, 8, 55),
        (0,  0, False, 7, 65),
        (0,  0, True,  7, 9),
        (0,  0, True,  8, 10),
        (0,  0, False, 7, 12),
    ]
    frames = []
    for gx, gy, blinking, rcol, cs in poses:
        fb = new_frame()
        draw_tick_ring(fb, rcol, 3)
        draw_visor(fb, 120, 114)
        for ex in (89, 151):
            if blinking:
                draw_blink_slit(fb, ex + gx, 112 + gy, 15, 2, 10, 8)
            else:
                draw_halfmoon_eye(fb, ex + gx, 110 + gy, 14, 10, 10, 8, 9)
        frames.append((fb, cs))
    return frames


def make_homing() -> list[tuple[bytearray, int]]:
    # Big, tall wide-open alert eyes scanning briskly above homing reticle
    frames = []
    for i in range(10):
        fb = new_frame()
        draw_tick_ring(fb, 7, 3)
        draw_visor(fb, 120, 92)
        gx = int(round(7 * math.sin(i * 2 * math.pi / 10)))
        for ex in (89, 151):
            draw_alert_eye(fb, ex + gx, 89, 13, 14, 10, 8, 9)
        r = 12 + int(10 * (0.5 + 0.5 * math.sin(i * 2 * math.pi / 10)))
        draw_ring(fb, 120, 162, r, max(2, r - 3), 7)
        draw_line(fb, 120, 136, 120, 188, 2, 6)
        draw_line(fb, 94, 162, 146, 162, 2, 6)
        draw_circle(fb, 120, 162, 4, 6)
        frames.append((fb, 10))
    return frames


def make_probing() -> list[tuple[bytearray, int]]:
    # Sleek narrow focused analytical slits peering down at 3x3 probing grid
    pts = [(88 + c * 32, 138 + r * 22) for r in range(3) for c in range(3)]
    frames = []
    for active in range(len(pts)):
        fb = new_frame()
        draw_tick_ring(fb, 11, 3)
        draw_visor(fb, 120, 88)
        col_idx = active % 3
        gx = (col_idx - 1) * 6
        for ex in (89, 151):
            draw_focus_eye(fb, ex + gx, 88, 16, 5, 13, 12)
        for idx, (px, py) in enumerate(pts):
            if idx < active:
                draw_circle(fb, px, py, 5, 14)
            elif idx == active:
                draw_ring(fb, px, py, 9, 6, 11)
                draw_circle(fb, px, py, 4, 6)
            else:
                draw_circle(fb, px, py, 3, 4)
        frames.append((fb, 16))
    return frames


def make_qgling() -> list[tuple[bytearray, int]]:
    # Asymmetric balancing eyes while tilting, snapping to joyful emerald hollow arches when leveled
    angles = [-16, -9, 0, 9, 16, 9, 0, 0, 0]
    frames = []
    for idx, deg in enumerate(angles):
        fb = new_frame()
        leveled = idx >= 6
        draw_tick_ring(fb, 14 if leveled else 11, 3)
        draw_visor(fb, 120, 90)
        if leveled:
            for ex in (89, 151):
                draw_happy_arch(fb, ex, 88, 15, 11, 5, 6, 15)
        else:
            # Left narrows when tilted left (negative), opens wide when tilted right
            l_ry = 6 if deg < 0 else (13 if deg > 0 else 10)
            r_ry = 13 if deg < 0 else (6 if deg > 0 else 10)
            draw_alert_eye(fb, 89, 87, 13, l_ry, 13, 12, 12)
            draw_alert_eye(fb, 151, 87, 13, r_ry, 13, 12, 12)
        rad = math.radians(deg)
        dx = int(round(46 * math.cos(rad)))
        dy = int(round(46 * math.sin(rad)))
        bar_col = 14 if leveled else 6
        draw_line(fb, 120 - dx, 162 - dy, 120 + dx, 162 + dy, 6, bar_col)
        draw_circle(fb, 120 - dx, 162 - dy, 6, 14 if leveled else 11)
        draw_circle(fb, 120 + dx, 162 + dy, 6, 14 if leveled else 11)
        draw_circle(fb, 120, 162, 4, 6)
        frames.append((fb, 16 if not leveled else 22))
    return frames


def make_printed() -> list[tuple[bytearray, int]]:
    # Bold joyful hollow crescent smiling eyes ⌒ ⌒ + emerald checkmark
    frames = []
    for i in range(8):
        fb = new_frame()
        pulse_col = 14 if i % 2 == 0 else 15
        draw_tick_ring(fb, pulse_col, 3)
        draw_visor(fb, 120, 94)
        bob = -2 if i % 2 == 0 else 0
        for ex in (89, 151):
            draw_happy_arch(fb, ex, 92 + bob, 16, 11, 5, 6, 14)
        draw_circle(fb, 120, 162, 22, 15)
        draw_ring(fb, 120, 162, 22, 19, 14)
        if i >= 1:
            draw_line(fb, 108, 162, 117, 171, 4, 6)
        if i >= 2:
            draw_line(fb, 117, 171, 134, 152, 4, 6)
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
