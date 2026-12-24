#!/usr/bin/env python3
"""Convert the Boykisser Knomi GIF pack into a stylized dark-mode neon-ink edition
with thematic AB-1 state rings, preserved blush/paw accents, glossy dark pupils
(no inverted eyeballs), natural mood-graded petting hand, and LVGL-safe GIF89a+GCT output.

Usage:
  python tools/stylize_boykisser_dark.py --src <extracted_dir> [--out host/gif_packs/boykisser-dark]
"""

from __future__ import annotations

import argparse
import io
import json
import math
import pathlib
import struct
from typing import Any

from PIL import Image, ImageDraw, ImageFilter, ImageSequence

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_SRC = pathlib.Path(r"C:\Users\ricco\.gemini\antigravity-cli\brain\772e0064-ab46-4e67-829e-d2f5b31630cc\scratch\bk_src")
DEFAULT_OUT = REPO_ROOT / "host" / "gif_packs" / "boykisser-dark"

W, H = 240, 240

# (source_relative_path, target_slot_name, accent_rgb, style_kind, scale, cy_offset)
SLOT_SPECS: list[tuple[str, str, tuple[int, int, int], str, float, int]] = [
    ("gif_standby/gif_standby.gif", "standby",        (0xFB, 0x0E, 0x2A), "standby", 0.78, 113),
    ("gif_voron.gif",               "voron",          (0xFB, 0x0E, 0x2A), "pulse",   0.78, 116),
    ("gif_homing/gif_homing.gif",   "homing",         (0xFB, 0x0E, 0x2A), "homing",  0.76, 118),
    ("gif_probing/gif_probing.gif", "probing",        (0x25, 0x63, 0xEB), "probing", 0.76, 118),
    ("gif_qgling/gif_qgling.gif",   "qgling",         (0x38, 0xBD, 0xF8), "qgling",  0.75, 118),
    ("gif_heated/gif_heated.gif",   "heating_nozzle", (0xFF, 0x4D, 0x2A), "heating", 0.76, 118),
    ("gif_print/gif_print.gif",     "printing",       (0xFB, 0x0E, 0x2A), "printing",0.76, 118),
    ("gif_printed/gif_printed.gif", "printed",        (0x22, 0xC5, 0x5E), "printed", 0.76, 118),
    ("gif_welcome.gif",             "paused",         (0xF5, 0x9E, 0x0B), "paused",  0.76, 118),
    ("gif_print_ok.gif",            "print_ok",       (0x22, 0xC5, 0x5E), "printok", 0.79, 118),
]


def lerp_col(a: tuple[int, int, int], b: tuple[int, int, int], t: float) -> tuple[int, int, int]:
    t = max(0.0, min(1.0, t))
    return (
        int(round(a[0] + (b[0] - a[0]) * t)),
        int(round(a[1] + (b[1] - a[1]) * t)),
        int(round(a[2] + (b[2] - a[2]) * t)),
    )


def make_radial_bg(accent: tuple[int, int, int], strength: float = 0.14, cy: int = 118) -> Image.Image:
    """Pitch-black backdrop with a subtle thematic radial aura fading to #000000 by R=96."""
    bg = Image.new("RGB", (W, H), (0, 0, 0))
    px = bg.load()
    assert px is not None
    r_max = 98.0
    for y in range(H):
        dy = y - cy
        dy2 = dy * dy
        for x in range(W):
            dx = x - 120
            d = math.sqrt(dx * dx + dy2)
            if d < r_max:
                t = (1.0 - d / r_max)
                a = t * t * strength
                px[x, y] = (
                    int(accent[0] * a),
                    int(accent[1] * a),
                    int(accent[2] * a),
                )
    return bg


def draw_thematic_overlay(
    canvas: Image.Image,
    accent: tuple[int, int, int],
    kind: str,
    frame_idx: int,
    total_frames: int,
) -> Image.Image:
    """Draw crisp AB-1 ring + subtle thematic animation overlay on a 240x240 RGBA layer."""
    ov = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    phase = (frame_idx / max(1, total_frames)) * 2.0 * math.pi
    pulse = 0.72 + 0.28 * math.sin(phase)
    ring_col = lerp_col((20, 24, 34), accent, pulse if kind in ("pulse", "heating", "paused", "printed") else 0.92)
    tick_col = (51, 65, 85, 220)

    # Outer AB-1 ring (R=107..113)
    d.ellipse([7, 7, 232, 232], outline=(*ring_col, 255), width=5)

    # Subtle inner perimeter dial ticks (kept clean on R=97..103)
    if kind in ("standby", "pulse", "probing", "qgling", "printed", "paused", "printok"):
        for i in range(0, 60, 2):
            ang = math.radians(i * 6 - 90)
            major = (i % 5 == 0)
            r0 = 96 if major else 99
            r1 = 103
            x0, y0 = 120 + math.cos(ang) * r0, 120 + math.sin(ang) * r0
            x1, y1 = 120 + math.cos(ang) * r1, 120 + math.sin(ang) * r1
            d.line([(x0, y0), (x1, y1)], fill=tick_col, width=2 if major else 1)

    if kind == "homing":
        # Pulsing 4-corner targeting reticle brackets
        pad = 26 + int(round(3 * math.sin(phase * 2)))
        bl = 14
        c = (*accent, 215)
        for sx, sy in ((-1, -1), (1, -1), (-1, 1), (1, 1)):
            cx = 120 + sx * (94 - pad + 18)
            cy = 120 + sy * (94 - pad + 18)
            # Keep comfortably on R~88 corners
            bx = 120 + sx * (66 - int(round(3 * math.sin(phase * 2))))
            by = 120 + sy * (66 - int(round(3 * math.sin(phase * 2))))
            d.line([(bx, by), (bx - sx * bl, by)], fill=c, width=2)
            d.line([(bx, by), (bx, by - sy * bl)], fill=c, width=2)
    elif kind == "printing":
        # Bright rotating arc highlight over dark-slate ring
        d.ellipse([7, 7, 232, 232], outline=(38, 46, 61, 255), width=5)
        start_deg = int((frame_idx * 360) / max(1, total_frames)) - 90
        d.arc([7, 7, 232, 232], start=start_deg, end=start_deg + 145, fill=(*accent, 255), width=5)
    elif kind == "heating":
        # Subtle warm rising ember sparks inside left/right lower rim
        embers = [(48, 178), (62, 192), (178, 190), (192, 175), (76, 165), (164, 166)]
        for ei, (ex, ey) in enumerate(embers):
            t = ((frame_idx / max(1, total_frames)) + ei * 0.19) % 1.0
            sy = ey - t * 52.0
            alpha = int(round(220 * math.sin(t * math.pi)))
            rad = 2 if t < 0.6 else 1
            ecol = (255, int(110 + 90 * (1 - t)), 50, alpha)
            d.ellipse([ex - rad, sy - rad, ex + rad, sy + rad], fill=ecol)
    elif kind == "printed":
        # Twinkling emerald celebration sparkles
        sparks = [(50, 68), (190, 70), (42, 148), (198, 144), (120, 32)]
        for si, (sx, sy) in enumerate(sparks):
            t = 0.5 + 0.5 * math.sin(phase * 2 + si * 1.3)
            r = int(round(2 + 4 * t))
            if r >= 2:
                sc = (220, 252, 231, int(round(130 + 120 * t)))
                d.line([(sx - r, sy), (sx + r, sy)], fill=sc, width=2)
                d.line([(sx, sy - r), (sx, sy + r)], fill=sc, width=2)
    elif kind == "qgling":
        # Clean horizontal leveling ticks left/right
        c = (*accent, 220)
        for yoff in (-16, 0, 16):
            lw = 10 if yoff == 0 else 6
            d.line([(20, 120 + yoff), (20 + lw, 120 + yoff)], fill=c, width=2)
            d.line([(220 - lw, 120 + yoff), (220, 120 + yoff)], fill=c, width=2)

    return Image.alpha_composite(canvas.convert("RGBA"), ov).convert("RGB")


def stylize_frame(
    src_rgba: Image.Image,
    accent: tuple[int, int, int],
    kind: str,
    scale: float,
    cy: int,
    radial_bg: Image.Image,
    frame_idx: int,
    total_frames: int,
) -> Image.Image:
    # First composite onto pure white in native size so transparency is crisp
    white = Image.new("RGBA", src_rgba.size, (255, 255, 255, 255))
    flat = Image.alpha_composite(white, src_rgba).convert("RGB")

    # Scale smoothly inside the circular safe zone
    tw = int(round(W * scale))
    th = int(round(H * scale))
    small = flat.resize((tw, th), Image.Resampling.LANCZOS)
    padded = Image.new("RGB", (W, H), (255, 255, 255))
    ox = (W - tw) // 2
    oy = cy - th // 2
    padded.paste(small, (ox, oy))

    px = padded.load()
    assert px is not None

    is_print_ok = (kind == "printok")
    is_printing = (kind == "printing")

    # Build classification masks at 240x240
    ink_mask = Image.new("L", (W, H), 0)
    accent_mask = Image.new("L", (W, H), 0)
    gray_mask = Image.new("L", (W, H), 0)
    hand_img = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    bright_mask = Image.new("L", (W, H), 0)

    im_px = ink_mask.load()
    ac_px = accent_mask.load()
    gr_px = gray_mask.load()
    hn_px = hand_img.load()
    br_px = bright_mask.load()
    assert im_px and ac_px and gr_px and hn_px and br_px

    for y in range(H):
        for x in range(W):
            r, g, b = px[x, y]
            mx = max(r, g, b)
            mn = min(r, g, b)
            chroma = mx - mn
            lum = (299 * r + 587 * g + 114 * b) // 1000

            if lum >= 210 and chroma < 24:
                br_px[x, y] = 255

            if is_print_ok:
                # Preserve natural warm skin-toned petting hand instead of inverting
                if chroma >= 16 and r > b + 10 and r >= g - 4 and lum < 238 and lum > 35:
                    # Subtle dark-mode mood grading so hand sits naturally on black
                    hr = min(255, int(r * 0.86))
                    hg = min(255, int(g * 0.80))
                    hb = min(255, int(b * 0.78))
                    hn_px[x, y] = (hr, hg, hb, 255)
                    continue

            # Blush marks & pink paw pads (warm saturated pixels)
            if not is_print_ok and chroma >= 26 and r >= b + 10 and r > g + 8:
                ac_px[x, y] = min(255, int((chroma - 16) * 4.5))
                continue

            # Neutral mid-gray fill (keyboard pad in gif_print.gif)
            if is_printing and 78 <= lum <= 185 and chroma < 24:
                gr_px[x, y] = 255
                continue

            # Dark ink (outlines + filled eye pupils)
            if lum < 145:
                # Soft anti-aliased alpha curve for crisp smooth neon strokes
                val = int(round(max(0.0, min(1.0, (145.0 - lum) / 90.0)) * 255.0))
                im_px[x, y] = val

    # Isolate large filled dark eye pupils using morphological opening (MinFilter -> MaxFilter)
    # Thin 2..4px outlines disappear completely; filled pupils (diameter >= 9px) survive cleanly!
    ink_bin = ink_mask.point(lambda v: 255 if v > 120 else 0)
    if kind in ("qgling", "printed", "voron", "homing", "heated", "heating"):
        eroded = ink_bin.filter(ImageFilter.MinFilter(7))
        pupil_core = eroded.filter(ImageFilter.MaxFilter(9))
    else:
        eroded = ink_bin.filter(ImageFilter.MinFilter(7))
        pupil_core = eroded.filter(ImageFilter.MaxFilter(7))
    # Only keep pupil inside actual ink region so outlines never get swallowed
    p_px = pupil_core.load()
    o_mask = Image.new("L", (W, H), 0)
    o_px = o_mask.load()
    assert p_px and o_px

    # Keep catchlights strictly inside the eroded dark pupil core (zero square artifacts!)
    spark_zone = eroded.filter(ImageFilter.MaxFilter(5))
    pd_px = spark_zone.load()
    assert pd_px

    for y in range(H):
        for x in range(W):
            iv = im_px[x, y]
            if iv > 0:
                if p_px[x, y] > 0:
                    o_px[x, y] = 0
                else:
                    o_px[x, y] = iv

    # Compose dark-mode layers onto radial background
    out = radial_bg.copy()

    # 1. Medium-gray keyboard pad in sleek dark slate
    if is_printing:
        slate = Image.new("RGB", (W, H), (0x24, 0x2D, 0x3F))
        out.paste(slate, (0, 0), gray_mask)

    # 2. Glossy dark obsidian pupils (keeps eyes dark & cute, never spooky white!)
    pupil_fill = Image.new("RGB", (W, H), (0x08, 0x0B, 0x12))
    out.paste(pupil_fill, (0, 0), pupil_core)

    # 3. Subtle thematic outer neon glow halo around white outlines
    glow = o_mask.filter(ImageFilter.GaussianBlur(radius=2.4))
    glow = glow.point(lambda v: min(255, int(v * 0.58)))
    glow_layer = Image.new("RGB", (W, H), lerp_col(accent, (255, 255, 255), 0.12))
    out.paste(glow_layer, (0, 0), glow)

    # 4. Crisp luminous off-white ink outlines
    line_col = (0xF1, 0xF5, 0xF9)
    out.paste(Image.new("RGB", (W, H), line_col), (0, 0), o_mask)

    # 5. Eye catchlights (tiny bright white dots strictly inside the pupil core — smooth, never boxy)
    if kind in ("qgling",):
        spark_mask = Image.new("L", (W, H), 0)
        sp_px = spark_mask.load()
        assert sp_px
        for y in range(H):
            for x in range(W):
                if br_px[x, y] > 0 and pd_px[x, y] > 0:
                    sp_px[x, y] = 255
        spark_mask = spark_mask.filter(ImageFilter.GaussianBlur(radius=0.6)).point(lambda v: 255 if v > 110 else 0)
        out.paste(Image.new("RGB", (W, H), (255, 255, 255)), (0, 0), spark_mask)

    # 6. Vibrant rose-pink blush / paw pads with soft pink glow
    if not is_print_ok:
        ac_glow = accent_mask.filter(ImageFilter.GaussianBlur(radius=2.0)).point(lambda v: min(255, int(v * 0.65)))
        out.paste(Image.new("RGB", (W, H), (0xFF, 0x2E, 0x63)), (0, 0), ac_glow)
        out.paste(Image.new("RGB", (W, H), (0xFF, 0x5C, 0x8A)), (0, 0), accent_mask)

    # 7. Natural mood-graded petting hand on top for print_ok
    if is_print_ok:
        out = Image.alpha_composite(out.convert("RGBA"), hand_img).convert("RGB")

    # 7b. Clip interior cleanly to R <= 105 so no wrist/line ever crosses the outer ring!
    clip_mask = Image.new("L", (W, H), 0)
    ImageDraw.Draw(clip_mask).ellipse([14, 14, 225, 225], fill=255)
    black_bg = Image.new("RGB", (W, H), (0, 0, 0))
    black_bg.paste(out, (0, 0), clip_mask)
    out = black_bg

    # 8. Crisp AB-1 thematic outer ring + animation accents
    out = draw_thematic_overlay(out, accent, kind, frame_idx, total_frames)
    return out


def save_lvgl_gif(frames: list[Image.Image], durations: list[int], out_path: pathlib.Path, colors: int = 127) -> int:
    # Build shared Global Color Table across evenly sampled frames
    n = len(frames)
    sample_count = min(n, 8)
    idxs = sorted({int(round(i * (n - 1) / max(1, sample_count - 1))) for i in range(sample_count)})
    strip = Image.new("RGB", (W * len(idxs), H))
    for i, fi in enumerate(idxs):
        strip.paste(frames[fi], (i * W, 0))
    pal = strip.quantize(colors=colors, method=Image.Quantize.MEDIANCUT)
    p_frames = [f.quantize(palette=pal, dither=Image.Dither.NONE) for f in frames]

    buf = io.BytesIO()
    p_frames[0].save(
        buf,
        format="GIF",
        save_all=True,
        append_images=p_frames[1:],
        duration=durations,
        loop=0,
        optimize=True,
        disposal=1,
    )
    data = buf.getvalue()
    # Sanity check GIF89a + GCT flag
    assert data[:6] == b"GIF89a", f"Bad header: {data[:6]!r}"
    assert bool(data[10] & 0x80), f"Missing Global Color Table on {out_path.name}"
    out_path.write_bytes(data)
    return len(data)


def convert_all(src_dir: pathlib.Path, out_dir: pathlib.Path) -> list[tuple[str, str, int, int]]:
    out_dir.mkdir(parents=True, exist_ok=True)
    results: list[tuple[str, str, int, int]] = []

    for rel, slot, accent, kind, scale, cy in SLOT_SPECS:
        src_path = src_dir / rel
        if not src_path.is_file():
            raise FileNotFoundError(f"Missing source GIF: {src_path}")
        im = Image.open(src_path)
        raw_frames = [f.copy().convert("RGBA") for f in ImageSequence.Iterator(im)]
        raw_durs = [max(40, int(f.info.get("duration", im.info.get("duration", 70)))) for f in ImageSequence.Iterator(im)]

        # Subsample overly long standby animation cleanly so USB-C install stays snappy
        if slot == "standby" and len(raw_frames) > 22:
            raw_frames = raw_frames[::2]
            raw_durs = [d * 2 for d in raw_durs[::2]]

        radial_bg = make_radial_bg(accent, strength=0.14 if kind != "printok" else 0.10, cy=cy)
        styled = [
            stylize_frame(fr, accent, kind, scale, cy, radial_bg, idx, len(raw_frames))
            for idx, fr in enumerate(raw_frames)
        ]

        out_path = out_dir / f"{slot}.gif"
        palette_sz = 95 if kind != "printok" else 127
        sz = save_lvgl_gif(styled, raw_durs, out_path, colors=palette_sz)
        # If still large (>260 KB), step palette down gently to 63 colors
        if sz > 260_000 and kind != "printok":
            sz = save_lvgl_gif(styled, raw_durs, out_path, colors=63)
        results.append((rel, slot, len(styled), sz))
        print(f"  {slot:15s} <- {pathlib.Path(rel).name:18s} frames={len(styled):2d}  size={sz:7,d} B")

    meta = {
        "id": "boykisser-dark",
        "name": "Boykisser Dark",
        "description": "Stylized dark-mode neon-ink edition with thematic state rings, preserved blush, and glossy eyes.",
    }
    (out_dir / "pack.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
    return results


def make_compare_sheet(src_dir: pathlib.Path, out_dir: pathlib.Path, dst_png: pathlib.Path) -> None:
    cols = 5
    cell_w, cell_h = 250, 276
    sheet = Image.new("RGB", (cols * cell_w + 16, 4 * cell_h + 16), (18, 22, 30))
    sd = ImageDraw.Draw(sheet)
    for idx, (rel, slot, _, _, _, _) in enumerate(SLOT_SPECS):
        row_pair = idx // cols  # 0 or 1
        col = idx % cols
        # Before (source) on even rows, After (dark) on odd rows
        s_im = Image.open(src_dir / rel)
        s_frames = [f.copy().convert("RGBA") for f in ImageSequence.Iterator(s_im)]
        before = Image.alpha_composite(Image.new("RGBA", (W, H), (255, 255, 255, 255)), s_frames[len(s_frames) // 3]).convert("RGB")
        a_im = Image.open(out_dir / f"{slot}.gif")
        a_frames = [f.copy().convert("RGB") for f in ImageSequence.Iterator(a_im)]
        after = a_frames[len(a_frames) // 3]

        bx = 12 + col * cell_w
        by_b = 12 + (row_pair * 2) * cell_h
        by_a = 12 + (row_pair * 2 + 1) * cell_h
        sheet.paste(before, (bx, by_b))
        sd.text((bx + 120, by_b + 256), f"BEFORE: {pathlib.Path(rel).name}", fill=(148, 163, 184), anchor="mm")
        sheet.paste(after, (bx, by_a))
        sd.text((bx + 120, by_a + 256), f"AFTER: {slot}.gif ({len(a_frames)}f, {(out_dir / f'{slot}.gif').stat().st_size//1024}KB)", fill=(248, 250, 252), anchor="mm")

    dst_png.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(dst_png)
    print(f"Saved preview sheet -> {dst_png}")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", type=pathlib.Path, default=DEFAULT_SRC)
    ap.add_argument("--out", type=pathlib.Path, default=DEFAULT_OUT)
    ap.add_argument("--preview", type=pathlib.Path, default=None)
    args = ap.parse_args()

    res = convert_all(args.src, args.out)
    total = sum(x[3] for x in res)
    print(f"Pack total: {len(res)} GIFs, {total:,} bytes ({total/1024:.1f} KB)")
    if args.preview:
        make_compare_sheet(args.src, args.out, args.preview)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
