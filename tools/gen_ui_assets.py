#!/usr/bin/env python3
"""Generate 4x-supersampled LV_IMG_CF_ALPHA_8BIT vector icons, Stealth Visor layers,
and AB-1 curved radial sector masks for Knomi-USB v0.9.2.

Outputs:
  - firmware/src/ui_assets.h
  - firmware/src/ui_assets.c

100% original procedural MIT-licensed assets.
"""

from __future__ import annotations

import math
import pathlib
from typing import Callable

from PIL import Image, ImageDraw, ImageFilter

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT_H = REPO_ROOT / "firmware" / "src" / "ui_assets.h"
OUT_C = REPO_ROOT / "firmware" / "src" / "ui_assets.c"

SS = 4  # 4x supersampling for crisp anti-aliasing


def _new_mask(w: int, h: int) -> Image.Image:
    return Image.new("L", (w * SS, h * SS), 0)


def _finalize(img: Image.Image, w: int, h: int) -> bytes:
    if img.size != (w, h):
        img = img.resize((w, h), Image.Resampling.LANCZOS)
    return img.tobytes()


# ---------------------------------------------------------------------------
# Crisp minimalist vector icons
# ---------------------------------------------------------------------------

def gen_nozzle(sz: int) -> bytes:
    m = _new_mask(sz, sz)
    d = ImageDraw.Draw(m)
    s = sz * SS
    # Heater block
    d.rounded_rectangle([s * 0.24, s * 0.14, s * 0.76, s * 0.44], radius=s * 0.06, fill=255)
    # Feed neck
    d.rectangle([s * 0.40, s * 0.04, s * 0.60, s * 0.18], fill=255)
    # Tapered nozzle hex + cone
    d.polygon([
        (s * 0.30, s * 0.46),
        (s * 0.70, s * 0.46),
        (s * 0.56, s * 0.74),
        (s * 0.44, s * 0.74),
    ], fill=255)
    # Tiny tip + molten bead
    d.rectangle([s * 0.46, s * 0.74, s * 0.54, s * 0.80], fill=255)
    r = s * 0.075
    d.ellipse([s * 0.50 - r, s * 0.89 - r, s * 0.50 + r, s * 0.89 + r], fill=255)
    # Subtle cut slot inside heater block
    d.line([(s * 0.32, s * 0.29), (s * 0.68, s * 0.29)], fill=0, width=max(2, int(round(s * 0.055))))
    return _finalize(m, sz, sz)


def gen_bed(sz: int) -> bytes:
    m = _new_mask(sz, sz)
    d = ImageDraw.Draw(m)
    s = sz * SS
    lw = max(2, int(round(s * 0.085)))
    # Heated bed base plate
    d.rounded_rectangle([s * 0.10, s * 0.66, s * 0.90, s * 0.86], radius=s * 0.06, fill=255)
    # Three vertical wavy heat lines
    for frac in (0.28, 0.50, 0.72):
        cx = s * frac
        pts = []
        steps = 24
        for i in range(steps + 1):
            t = i / steps
            y = s * (0.14 + t * 0.42)
            x = cx + math.sin(t * math.pi * 2.2) * (s * 0.065)
            pts.append((x, y))
        d.line(pts, fill=255, width=lw, joint="curve")
    return _finalize(m, sz, sz)


def gen_home(sz: int) -> bytes:
    m = _new_mask(sz, sz)
    d = ImageDraw.Draw(m)
    s = sz * SS
    lw = max(3, int(round(s * 0.095)))
    # Roof
    d.line([(s * 0.12, s * 0.48), (s * 0.50, s * 0.16), (s * 0.88, s * 0.48)], fill=255, width=lw, joint="curve")
    # Walls + base (leaving doorway open)
    d.line([
        (s * 0.22, s * 0.46),
        (s * 0.22, s * 0.86),
        (s * 0.41, s * 0.86),
        (s * 0.41, s * 0.64),
        (s * 0.59, s * 0.64),
        (s * 0.59, s * 0.86),
        (s * 0.78, s * 0.86),
        (s * 0.78, s * 0.46),
    ], fill=255, width=lw, joint="curve")
    return _finalize(m, sz, sz)


def gen_ztilt(sz: int) -> bytes:
    m = _new_mask(sz, sz)
    d = ImageDraw.Draw(m)
    s = sz * SS
    lw = max(3, int(round(s * 0.09)))
    # Top and bottom horizontal reference bars
    d.line([(s * 0.18, s * 0.16), (s * 0.82, s * 0.16)], fill=255, width=lw)
    d.line([(s * 0.18, s * 0.84), (s * 0.82, s * 0.84)], fill=255, width=lw)
    # Center vertical shaft
    d.line([(s * 0.50, s * 0.29), (s * 0.50, s * 0.71)], fill=255, width=lw)
    # Up chevron
    d.line([(s * 0.34, s * 0.42), (s * 0.50, s * 0.27), (s * 0.66, s * 0.42)], fill=255, width=lw, joint="curve")
    # Down chevron
    d.line([(s * 0.34, s * 0.58), (s * 0.50, s * 0.73), (s * 0.66, s * 0.58)], fill=255, width=lw, joint="curve")
    return _finalize(m, sz, sz)


def gen_mesh(sz: int) -> bytes:
    m = _new_mask(sz, sz)
    d = ImageDraw.Draw(m)
    s = sz * SS
    lw = max(2, int(round(s * 0.075)))
    pos = (0.16, 0.386, 0.613, 0.84)
    for p in pos:
        d.line([(s * p, s * 0.16), (s * p, s * 0.84)], fill=255, width=lw)
        d.line([(s * 0.16, s * p), (s * 0.84, s * p)], fill=255, width=lw)
    return _finalize(m, sz, sz)


def gen_power(sz: int) -> bytes:
    m = _new_mask(sz, sz)
    d = ImageDraw.Draw(m)
    s = sz * SS
    lw = max(3, int(round(s * 0.095)))
    pad = s * 0.16
    d.arc([pad, pad + s * 0.04, s - pad, s - pad + s * 0.04], start=308, end=232, fill=255, width=lw)
    d.line([(s * 0.50, s * 0.12), (s * 0.50, s * 0.50)], fill=255, width=lw)
    return _finalize(m, sz, sz)


def gen_arrow_up(sz: int) -> bytes:
    m = _new_mask(sz, sz)
    d = ImageDraw.Draw(m)
    s = sz * SS
    lw = max(3, int(round(s * 0.10)))
    d.line([(s * 0.50, s * 0.22), (s * 0.50, s * 0.82)], fill=255, width=lw)
    d.line([(s * 0.24, s * 0.45), (s * 0.50, s * 0.19), (s * 0.76, s * 0.45)], fill=255, width=lw, joint="curve")
    return _finalize(m, sz, sz)


def gen_arrow_dn(sz: int) -> bytes:
    m = _new_mask(sz, sz)
    d = ImageDraw.Draw(m)
    s = sz * SS
    lw = max(3, int(round(s * 0.10)))
    d.line([(s * 0.50, s * 0.18), (s * 0.50, s * 0.78)], fill=255, width=lw)
    d.line([(s * 0.24, s * 0.55), (s * 0.50, s * 0.81), (s * 0.76, s * 0.55)], fill=255, width=lw, joint="curve")
    return _finalize(m, sz, sz)


def gen_check(sz: int) -> bytes:
    m = _new_mask(sz, sz)
    d = ImageDraw.Draw(m)
    s = sz * SS
    lw = max(3, int(round(s * 0.12)))
    d.line([(s * 0.18, s * 0.52), (s * 0.41, s * 0.75), (s * 0.82, s * 0.26)], fill=255, width=lw, joint="curve")
    return _finalize(m, sz, sz)


def gen_cross(sz: int) -> bytes:
    m = _new_mask(sz, sz)
    d = ImageDraw.Draw(m)
    s = sz * SS
    lw = max(3, int(round(s * 0.11)))
    d.line([(s * 0.24, s * 0.24), (s * 0.76, s * 0.76)], fill=255, width=lw)
    d.line([(s * 0.76, s * 0.24), (s * 0.24, s * 0.76)], fill=255, width=lw)
    return _finalize(m, sz, sz)


def gen_pause(sz: int) -> bytes:
    m = _new_mask(sz, sz)
    d = ImageDraw.Draw(m)
    s = sz * SS
    d.rounded_rectangle([s * 0.24, s * 0.18, s * 0.43, s * 0.82], radius=s * 0.06, fill=255)
    d.rounded_rectangle([s * 0.57, s * 0.18, s * 0.76, s * 0.82], radius=s * 0.06, fill=255)
    return _finalize(m, sz, sz)


def gen_play(sz: int) -> bytes:
    m = _new_mask(sz, sz)
    d = ImageDraw.Draw(m)
    s = sz * SS
    d.polygon([
        (s * 0.28, s * 0.18),
        (s * 0.80, s * 0.50),
        (s * 0.28, s * 0.82),
    ], fill=255)
    return _finalize(m, sz, sz)


# ---------------------------------------------------------------------------
# Original Concept A Stealth Visor (148x64) + 8 Expressive Eyes + Glow (48x36)
# ---------------------------------------------------------------------------

def _catmull_rom_closed(pts: list[tuple[float, float]], samples_per_seg: int = 16) -> list[tuple[float, float]]:
    n = len(pts)
    out: list[tuple[float, float]] = []
    for i in range(n):
        p0 = pts[(i - 1) % n]
        p1 = pts[i]
        p2 = pts[(i + 1) % n]
        p3 = pts[(i + 2) % n]
        for j in range(samples_per_seg):
            t = j / samples_per_seg
            t2 = t * t
            t3 = t2 * t
            x = 0.5 * (
                (2 * p1[0])
                + (-p0[0] + p2[0]) * t
                + (2 * p0[0] - 5 * p1[0] + 4 * p2[0] - p3[0]) * t2
                + (-p0[0] + 3 * p1[0] - 3 * p2[0] + p3[0]) * t3
            )
            y = 0.5 * (
                (2 * p1[1])
                + (-p0[1] + p2[1]) * t
                + (2 * p0[1] - 5 * p1[1] + 4 * p2[1] - p3[1]) * t2
                + (-p0[1] + 3 * p1[1] - 3 * p2[1] + p3[1]) * t3
            )
            out.append((x, y))
    return out


def _visor_points() -> list[tuple[float, float]]:
    # Slightly roomier futuristic goggle/visor silhouette (148x64 logical space, center 74,32)
    ctrl = [
        (74.0,  9.5),  # top center brow dip
        (104.5, 6.0),  # right upper brow peak
        (127.5, 8.8),  # right top corner
        (131.5, 29.5), # right outer cheek
        (125.0, 49.5), # right bottom corner
        (103.0, 56.5), # right lower curve
        (86.5, 50.0),  # right nose approach
        (74.0, 45.8),  # center nose bridge notch
        (61.5, 50.0),  # left nose approach
        (45.0, 56.5),  # left lower curve
        (23.0, 49.5),  # left bottom corner
        (16.5, 29.5),  # left outer cheek
        (20.5,  8.8),  # left top corner
        (43.5,  6.0),  # left upper brow peak
    ]
    return _catmull_rom_closed(ctrl, 16)


def _scale_pts(pts: list[tuple[float, float]]) -> list[tuple[float, float]]:
    return [(x * SS, y * SS) for x, y in pts]


def gen_visor_fill() -> bytes:
    w, h = 148, 64
    m = _new_mask(w, h)
    d = ImageDraw.Draw(m)
    pts = _scale_pts(_visor_points())
    # Angled side temple lugs
    d.polygon([
        (12.2 * SS, 20.5 * SS),
        (5.5 * SS,  18.8 * SS),
        (6.8 * SS,  38.5 * SS),
        (12.8 * SS, 40.5 * SS),
    ], fill=255)
    d.polygon([
        (135.8 * SS, 20.5 * SS),
        (142.5 * SS, 18.8 * SS),
        (141.2 * SS, 38.5 * SS),
        (135.2 * SS, 40.5 * SS),
    ], fill=255)
    d.polygon(pts, fill=255)
    return _finalize(m, w, h)


def gen_visor_rim() -> bytes:
    w, h = 148, 64
    m = _new_mask(w, h)
    d = ImageDraw.Draw(m)
    pts = _scale_pts(_visor_points())
    d.line(pts + [pts[0]], fill=255, width=3 * SS, joint="curve")
    d.line([
        (12.2 * SS, 20.5 * SS),
        (5.5 * SS,  18.8 * SS),
        (6.8 * SS,  38.5 * SS),
        (12.8 * SS, 40.5 * SS),
    ], fill=255, width=2 * SS, joint="curve")
    d.line([
        (135.8 * SS, 20.5 * SS),
        (142.5 * SS, 18.8 * SS),
        (141.2 * SS, 38.5 * SS),
        (135.2 * SS, 40.5 * SS),
    ], fill=255, width=2 * SS, joint="curve")
    return _finalize(m, w, h)


def gen_eye_standby() -> bytes:
    # Classic Concept A relaxed warm half-moon dome (32x20)
    w, h = 32, 20
    m = _new_mask(w, h)
    d = ImageDraw.Draw(m)
    cx, rx = w / 2.0, w / 2.0 - 2.0
    bot_y, top_y = h - 2.2, 2.0
    pts: list[tuple[float, float]] = []
    steps = 36
    for i in range(steps + 1):
        a = math.pi + (math.pi * i / steps)
        pts.append((cx + math.cos(a) * rx, (bot_y - 1.5) + math.sin(a) * (bot_y - top_y - 1.5)))
    for i in range(1, steps):
        t = i / steps
        x = cx + rx * (1.0 - 2.0 * t)
        y = bot_y - 1.4 - math.sin(t * math.pi) * 2.4
        pts.append((x, y))
    d.polygon([(x * SS, y * SS) for x, y in pts], fill=255)
    return _finalize(m, w, h)


def gen_eye_blink() -> bytes:
    # Crisp full-width horizontal slit line (32x6)
    w, h = 32, 6
    m = _new_mask(w, h)
    d = ImageDraw.Draw(m)
    d.rounded_rectangle([2.0 * SS, 1.3 * SS, (w - 2.0) * SS, (h - 1.3) * SS], radius=1.7 * SS, fill=255)
    return _finalize(m, w, h)


def gen_eye_alert() -> bytes:
    # Tall, wide-open rounded alert capsule (30x28)
    w, h = 30, 28
    m = _new_mask(w, h)
    d = ImageDraw.Draw(m)
    d.rounded_rectangle([2.5 * SS, 1.5 * SS, (w - 2.5) * SS, (h - 1.5) * SS], radius=11.5 * SS, fill=255)
    return _finalize(m, w, h)


def gen_eye_focus() -> bytes:
    # Sleek narrow focused flat-top analytical eye (34x12)
    w, h = 34, 12
    m = _new_mask(w, h)
    d = ImageDraw.Draw(m)
    d.rounded_rectangle([1.5 * SS, 1.8 * SS, (w - 1.5) * SS, (h - 1.8) * SS], radius=4.0 * SS, fill=255)
    # Sharpen upper lid slightly flatter for laser-focused squint
    d.rectangle([3.0 * SS, 1.8 * SS, (w - 3.0) * SS, 5.2 * SS], fill=255)
    return _finalize(m, w, h)


def gen_eye_sleepy() -> bytes:
    # Drowsy half-lidded eye: flat heavy upper lid + curved lower pouch (32x12)
    w, h = 32, 12
    m = _new_mask(w, h)
    d = ImageDraw.Draw(m)
    cx, rx = w / 2.0, w / 2.0 - 2.0
    pts: list[tuple[float, float]] = [(cx - rx, 2.0), (cx + rx, 2.0)]
    steps = 32
    for i in range(steps + 1):
        a = math.pi * i / steps
        pts.append((cx + math.cos(a) * rx, 2.2 + math.sin(a) * (h - 4.0)))
    d.polygon([(x * SS, y * SS) for x, y in pts], fill=255)
    return _finalize(m, w, h)


def gen_eye_happy() -> bytes:
    # Bold joyful hollow crescent smile arch ⌒ (34x20)
    w, h = 34, 20
    m = _new_mask(w, h)
    d = ImageDraw.Draw(m)
    pts: list[tuple[float, float]] = []
    steps = 36
    for i in range(steps + 1):
        a = math.radians(196 + (148 * i / steps))
        pts.append(((w / 2.0 + math.cos(a) * 14.5) * SS, (17.0 + math.sin(a) * 13.5) * SS))
    d.line(pts, fill=255, width=int(round(4.6 * SS)), joint="curve")
    # Rounded end caps
    for px, py in (pts[0], pts[-1]):
        r = 2.3 * SS
        d.ellipse([px - r, py - r, px + r, py + r], fill=255)
    return _finalize(m, w, h)


def gen_eye_err(flip: bool = False) -> bytes:
    # Sharp inward-slanted stern/alert eye (32x18)
    # Left eye slopes down toward center-right; right eye is mirrored.
    w, h = 32, 18
    m = _new_mask(w, h)
    d = ImageDraw.Draw(m)
    pts = [
        (2.0,  2.5),
        (30.0, 9.0),
        (28.0, 15.2),
        (16.0, 16.0),
        (4.5,  12.8),
    ]
    d.polygon([(x * SS, y * SS) for x, y in pts], fill=255)
    # Slight smooth corner rounding
    m = m.filter(ImageFilter.GaussianBlur(radius=0.8 * SS))
    m = m.point(lambda v: 0 if v < 110 else (255 if v > 155 else int((v - 110) * 255 / 45)))
    if flip:
        m = m.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    return _finalize(m, w, h)


def gen_visor_glow() -> bytes:
    w, h = 48, 36
    m = _new_mask(w, h)
    d = ImageDraw.Draw(m)
    d.ellipse([9.0 * SS, 8.0 * SS, (w - 9.0) * SS, (h - 8.0) * SS], fill=255)
    m = m.filter(ImageFilter.GaussianBlur(radius=5.0 * SS))
    m = m.point(lambda v: min(255, int(v * 1.25)))
    return _finalize(m, w, h)


# ---------------------------------------------------------------------------
# AB-1 Curved Radial Sectors (centered at 120, 120; R_in=43, R_out=96)
# ---------------------------------------------------------------------------

def _norm_angle(a: float) -> float:
    return a % 360.0


def _angle_in_range(a: float, start: float, end: float) -> bool:
    """True if angle `a` (deg) lies inside [start, end] clockwise mod 360."""
    a = _norm_angle(a)
    start = _norm_angle(start)
    end = _norm_angle(end)
    if start <= end:
        return start <= a <= end
    return a >= start or a <= end


def _angle_dist_deg(a: float, b: float) -> float:
    d = abs((a - b + 180.0) % 360.0 - 180.0)
    return d


def _gen_annular_sector(
    start_deg: float,
    end_deg: float,
    r_in: float = 43.0,
    r_out: float = 96.0,
    corner_r: float = 8.0,
    border_px: float = 1.5,
) -> tuple[int, int, int, int, bytes, bytes]:
    """Compute crisp antialiased annular sector fill and border masks using exact SDF."""
    cx, cy = 120.0, 120.0
    # Render on 240x240 canvas via exact pixel SDF with 1px smoothstep AA (no aliasing jaggies!)
    fill_raw = bytearray(240 * 240)
    border_raw = bytearray(240 * 240)

    # Inset boundaries by corner_r for exact rounded-corner offsetting
    r_in_c = r_in + corner_r
    r_out_c = r_out - corner_r
    # Midline angle gap offset in radians approximated at each radius
    a_start = math.radians(start_deg)
    a_end = math.radians(end_deg)
    if a_end < a_start:
        a_end += 2.0 * math.pi
    a_span = a_end - a_start
    a_mid = a_start + a_span * 0.5

    # Exact unit normals pointing INWARD from the two straight radial edges (through origin)
    # Use parallel-shifted straight radial lines for clean uniform gap between adjacent sectors!
    gap_half = 3.0  # 6 px uniform gap between adjacent sectors

    def sdf_sector(px: float, py: float) -> float:
        x = px - cx
        y = py - cy
        r = math.hypot(x, y)
        # Signed distance to ring (negative inside)
        d_ring = max(r_in - r, r - r_out)
        # Distance to two straight edges parallel to rays a_start and a_end, offset inward by gap_half
        # Ray unit vector u = (cos a, sin a).
        # For start ray, interior is counterclockwise(+angle) side => dot(p, (-sin a, cos a)) >= gap_half
        n1x, n1y = -math.sin(a_start), math.cos(a_start)
        d_edge1 = gap_half - (x * n1x + y * n1y)
        # For end ray, interior is clockwise(-angle) side => dot(p, (sin a, -cos a)) >= gap_half
        n2x, n2y = math.sin(a_end), -math.cos(a_end)
        d_edge2 = gap_half - (x * n2x + y * n2y)
        if a_span <= math.pi:
            d_wedge = max(d_edge1, d_edge2)
        else:
            d_wedge = min(d_edge1, d_edge2)
        # Combine with soft rounded corners by doing smooth max (polynomial smin/smax? No, exact fillet offset!)
        # For exact corner_r rounding on convex intersection of ring & wedge:
        # Shrink shapes by corner_r, compute positive distance to shrunk shape, subtract corner_r.
        d_ring_s = max(r_in_c - r, r - r_out_c)
        d_e1_s = (gap_half + corner_r) - (x * n1x + y * n1y)
        d_e2_s = (gap_half + corner_r) - (x * n2x + y * n2y)
        if a_span <= math.pi:
            d_w_s = max(d_e1_s, d_e2_s)
        else:
            d_w_s = min(d_e1_s, d_e2_s)
        if d_ring_s > 0 and d_w_s > 0:
            return math.hypot(d_ring_s, d_w_s) - corner_r
        return max(d_ring_s, d_w_s) - corner_r

    # Also compute true Euclidean corner rounding on inner/outer arcs intersected with offset lines
    # Note: for a_span <= 180 deg, max(d_ring_s, d_w_s) is exact everywhere except corner fillet zones
    min_x, min_y = 240, 240
    max_x, max_y = 0, 0
    sdfs = [[0.0] * 240 for _ in range(240)]
    for y in range(240):
        for x in range(240):
            d = sdf_sector(x + 0.5, y + 0.5)
            sdfs[y][x] = d
            if d < 1.5:
                if x < min_x: min_x = x
                if y < min_y: min_y = y
                if x > max_x: max_x = x
                if y > max_y: max_y = y

    min_x = max(0, min_x - 1)
    min_y = max(0, min_y - 1)
    max_x = min(239, max_x + 1)
    max_y = min(239, max_y + 1)
    bw = max_x - min_x + 1
    bh = max_y - min_y + 1

    def clamp01(v: float) -> float:
        return 0.0 if v < 0.0 else (1.0 if v > 1.0 else v)

    fill_crop = bytearray(bw * bh)
    border_crop = bytearray(bw * bh)
    for j in range(bh):
        y = min_y + j
        row = j * bw
        for i in range(bw):
            x = min_x + i
            d = sdfs[y][x]
            # Fill AA: solid inside (d <= -0.5), 0 outside (d >= 0.5)
            a_fill = clamp01(0.5 - d)
            # Crisp inner border stroke: band [-border_px, 0]
            a_inner = clamp01(0.5 - (d + border_px))
            a_bord = clamp01(a_fill - a_inner * 0.96)
            fill_crop[row + i] = int(round(a_fill * 255.0))
            border_crop[row + i] = int(round(a_bord * 255.0))

    return min_x, min_y, bw, bh, bytes(fill_crop), bytes(border_crop)


# ---------------------------------------------------------------------------
# C / Header emission
# ---------------------------------------------------------------------------

def _fmt_bytes(data: bytes) -> str:
    lines = []
    for i in range(0, len(data), 16):
        chunk = data[i : i + 16]
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in chunk) + ",")
    return "\n".join(lines)


def main() -> int:
    assets: list[tuple[str, int, int, bytes]] = [
        ("ui_ico_nozzle_16",   16, 16, gen_nozzle(16)),
        ("ui_ico_nozzle_24",   24, 24, gen_nozzle(24)),
        ("ui_ico_bed_16",      16, 16, gen_bed(16)),
        ("ui_ico_bed_24",      24, 24, gen_bed(24)),
        ("ui_ico_home_24",     24, 24, gen_home(24)),
        ("ui_ico_ztilt_24",    24, 24, gen_ztilt(24)),
        ("ui_ico_mesh_24",     24, 24, gen_mesh(24)),
        ("ui_ico_power_24",    24, 24, gen_power(24)),
        ("ui_ico_arrow_up_24", 24, 24, gen_arrow_up(24)),
        ("ui_ico_arrow_dn_24", 24, 24, gen_arrow_dn(24)),
        ("ui_ico_check_20",    20, 20, gen_check(20)),
        ("ui_ico_cross_20",    20, 20, gen_cross(20)),
        ("ui_ico_pause_24",    24, 24, gen_pause(24)),
        ("ui_ico_play_24",     24, 24, gen_play(24)),
        ("ui_visor_fill_148x64", 148, 64, gen_visor_fill()),
        ("ui_visor_rim_148x64",  148, 64, gen_visor_rim()),
        ("ui_visor_glow_48x36",   48, 36, gen_visor_glow()),
        ("ui_eye_standby_32x20",  32, 20, gen_eye_standby()),
        ("ui_eye_blink_32x6",     32,  6, gen_eye_blink()),
        ("ui_eye_alert_30x28",    30, 28, gen_eye_alert()),
        ("ui_eye_focus_34x12",    34, 12, gen_eye_focus()),
        ("ui_eye_sleepy_32x12",   32, 12, gen_eye_sleepy()),
        ("ui_eye_happy_34x20",    34, 20, gen_eye_happy()),
        ("ui_eye_err_l_32x18",    32, 18, gen_eye_err(False)),
        ("ui_eye_err_r_32x18",    32, 18, gen_eye_err(True)),
    ]

    # Parallel-gap radial sectors matching AB-1 Move & Level:
    # TL: 150..270 deg, TR: 270..390 deg, BOT: 30..150 deg (uniform 6px radial gaps!)
    sectors_spec = [
        ("TL",  150.0, 270.0),
        ("TR",  270.0, 390.0),
        ("BOT",  30.0, 150.0),
    ]
    sector_defines: list[str] = []
    for tag, sdeg, edeg in sectors_spec:
        x, y, bw, bh, fdata, bdata = _gen_annular_sector(sdeg, edeg)
        low = tag.lower()
        assets.append((f"ui_sec_{low}_fill",   bw, bh, fdata))
        assets.append((f"ui_sec_{low}_border", bw, bh, bdata))
        sector_defines.append(f"#define UI_SEC_{tag}_X {x}")
        sector_defines.append(f"#define UI_SEC_{tag}_Y {y}")
        sector_defines.append(f"#define UI_SEC_{tag}_W {bw}")
        sector_defines.append(f"#define UI_SEC_{tag}_H {bh}")

    total_bytes = sum(len(d) for _, _, _, d in assets)

    h_lines = [
        "/* Auto-generated by tools/gen_ui_assets.py — do not edit manually. */",
        "#ifndef UI_ASSETS_H",
        "#define UI_ASSETS_H",
        "",
        "#include <lvgl.h>",
        "",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "",
    ]
    h_lines.extend(sector_defines)
    h_lines.append("")
    for name, _, _, _ in assets:
        h_lines.append(f"extern const lv_img_dsc_t {name};")
    h_lines.extend([
        "",
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "",
        "#endif  /* UI_ASSETS_H */",
        "",
    ])

    c_lines = [
        "/* Auto-generated by tools/gen_ui_assets.py — do not edit manually. */",
        '#include "ui_assets.h"',
        "",
    ]
    for name, w, h, data in assets:
        c_lines.append(f"static const uint8_t {name}_map[] = {{")
        c_lines.append(_fmt_bytes(data))
        c_lines.append("};")
        c_lines.append(f"const lv_img_dsc_t {name} = {{")
        c_lines.append("    .header.always_zero = 0,")
        c_lines.append(f"    .header.w = {w},")
        c_lines.append(f"    .header.h = {h},")
        c_lines.append(f"    .data_size = {w * h},")
        c_lines.append("    .header.cf = LV_IMG_CF_ALPHA_8BIT,")
        c_lines.append(f"    .data = {name}_map,")
        c_lines.append("};")
        c_lines.append("")

    OUT_H.write_text("\n".join(h_lines), encoding="utf-8")
    OUT_C.write_text("\n".join(c_lines), encoding="utf-8")
    print(f"Generated {len(assets)} assets ({total_bytes:,} bytes total) -> {OUT_H.name}, {OUT_C.name}")
    for name, w, h, data in assets:
        print(f"  {name:24s} {w:3d}x{h:<3d} ({len(data):5d} B)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
