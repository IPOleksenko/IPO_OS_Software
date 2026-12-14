#!/usr/bin/env python3
"""
Generate multi-resolution (16x16, 32x32, 48x48 32-bit BGRA BMP-DIB) .ico icons
for Slate Shell built-ins, file/system types, all installed IPO_OS applications,
drivers, and toolchain binaries into build/system/icons/.
"""

from __future__ import annotations

import argparse
import shutil
import struct
from pathlib import Path
from PIL import Image, ImageDraw

ICO_SIZES = (16, 32, 48)
SUPERSAMPLE = 4  # Render each target size at 4x and downsample with Lanczos


def _rgba(hex_or_tuple, alpha: int = 255) -> tuple[int, int, int, int]:
    if isinstance(hex_or_tuple, tuple):
        if len(hex_or_tuple) == 4:
            return hex_or_tuple
        return (hex_or_tuple[0], hex_or_tuple[1], hex_or_tuple[2], alpha)
    h = hex_or_tuple.lstrip("#")
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), alpha)


def _lerp(c1, c2, t: float) -> tuple[int, int, int, int]:
    t = max(0.0, min(1.0, t))
    return (
        int(c1[0] + (c2[0] - c1[0]) * t),
        int(c1[1] + (c2[1] - c1[1]) * t),
        int(c1[2] + (c2[2] - c1[2]) * t),
        int(c1[3] + (c2[3] - c1[3]) * t),
    )


def _rrect(d: ImageDraw.ImageDraw, x0, y0, x1, y1, r, fill, outline=None, width=4):
    d.rounded_rectangle([x0, y0, x1, y1], radius=r, fill=fill, outline=outline, width=width)


def _badge_plate(img: Image.Image, c_top: str, c_bot: str, border: str, radius: int = 44):
    s = img.width
    pad = 12
    mask = Image.new("L", (s, s), 0)
    md = ImageDraw.Draw(mask)
    md.rounded_rectangle([pad, pad, s - pad, s - pad], radius=radius, fill=255)
    grad = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    gd = ImageDraw.Draw(grad)
    ct, cb = _rgba(c_top), _rgba(c_bot)
    for y in range(pad, s - pad + 1):
        t = (y - pad) / max(1, (s - 2 * pad))
        gd.line([(pad, y), (s - pad, y)], fill=_lerp(ct, cb, t))
    grad.putalpha(mask)
    img.alpha_composite(grad)
    bd = ImageDraw.Draw(img)
    bd.rounded_rectangle([pad, pad, s - pad, s - pad], radius=radius, outline=_rgba(border), width=6)
    # Subtle top inner highlight
    bd.rounded_rectangle([pad + 5, pad + 5, s - pad - 5, pad + 26], radius=max(8, radius - 6),
                         outline=(255, 255, 255, 48), width=3)


# Crisp vector glyphs in [0..1] x [0..1] normalized cell
VECTOR_GLYPHS: dict[str, list[list[tuple[float, float]]]] = {
    "A": [[(0.1, 0.9), (0.5, 0.1), (0.9, 0.9)], [(0.24, 0.62), (0.76, 0.62)]],
    "B": [[(0.15, 0.9), (0.15, 0.1), (0.65, 0.1), (0.82, 0.25), (0.65, 0.48), (0.15, 0.48)],
          [(0.65, 0.48), (0.86, 0.66), (0.68, 0.9), (0.15, 0.9)]],
    "C": [[(0.85, 0.24), (0.62, 0.1), (0.3, 0.14), (0.14, 0.36), (0.14, 0.64), (0.3, 0.86), (0.62, 0.9), (0.85, 0.76)]],
    "D": [[(0.15, 0.9), (0.15, 0.1), (0.58, 0.1), (0.84, 0.3), (0.84, 0.7), (0.58, 0.9), (0.15, 0.9)]],
    "E": [[(0.82, 0.1), (0.18, 0.1), (0.18, 0.9), (0.82, 0.9)], [(0.18, 0.5), (0.68, 0.5)]],
    "F": [[(0.82, 0.1), (0.18, 0.1), (0.18, 0.9)], [(0.18, 0.5), (0.68, 0.5)]],
    "G": [[(0.84, 0.24), (0.6, 0.1), (0.28, 0.14), (0.14, 0.38), (0.14, 0.66), (0.3, 0.88), (0.66, 0.88), (0.84, 0.7), (0.84, 0.5), (0.52, 0.5)]],
    "H": [[(0.18, 0.1), (0.18, 0.9)], [(0.82, 0.1), (0.82, 0.9)], [(0.18, 0.5), (0.82, 0.5)]],
    "I": [[(0.3, 0.1), (0.7, 0.1)], [(0.5, 0.1), (0.5, 0.9)], [(0.3, 0.9), (0.7, 0.9)]],
    "J": [[(0.75, 0.1), (0.75, 0.72), (0.55, 0.9), (0.28, 0.86), (0.18, 0.72)]],
    "L": [[(0.2, 0.1), (0.2, 0.9), (0.84, 0.9)]],
    "M": [[(0.12, 0.9), (0.12, 0.1), (0.5, 0.55), (0.88, 0.1), (0.88, 0.9)]],
    "N": [[(0.16, 0.9), (0.16, 0.1), (0.84, 0.9), (0.84, 0.1)]],
    "O": [[(0.5, 0.1), (0.82, 0.26), (0.82, 0.74), (0.5, 0.9), (0.18, 0.74), (0.18, 0.26), (0.5, 0.1)]],
    "P": [[(0.18, 0.9), (0.18, 0.1), (0.68, 0.1), (0.84, 0.28), (0.68, 0.52), (0.18, 0.52)]],
    "Q": [[(0.5, 0.1), (0.82, 0.26), (0.82, 0.68), (0.5, 0.86), (0.18, 0.68), (0.18, 0.26), (0.5, 0.1)], [(0.56, 0.62), (0.88, 0.94)]],
    "R": [[(0.18, 0.9), (0.18, 0.1), (0.68, 0.1), (0.84, 0.28), (0.68, 0.5), (0.18, 0.5)], [(0.54, 0.5), (0.84, 0.9)]],
    "S": [[(0.82, 0.22), (0.58, 0.1), (0.26, 0.16), (0.18, 0.34), (0.5, 0.5), (0.82, 0.64), (0.74, 0.84), (0.42, 0.9), (0.16, 0.78)]],
    "T": [[(0.12, 0.12), (0.88, 0.12)], [(0.5, 0.12), (0.5, 0.9)]],
    "U": [[(0.18, 0.1), (0.18, 0.72), (0.36, 0.9), (0.64, 0.9), (0.82, 0.72), (0.82, 0.1)]],
    "V": [[(0.14, 0.1), (0.5, 0.9), (0.86, 0.1)]],
    "W": [[(0.1, 0.1), (0.28, 0.9), (0.5, 0.42), (0.72, 0.9), (0.9, 0.1)]],
    "X": [[(0.15, 0.1), (0.85, 0.9)], [(0.85, 0.1), (0.15, 0.9)]],
    "Y": [[(0.16, 0.1), (0.5, 0.52), (0.84, 0.1)], [(0.5, 0.52), (0.5, 0.9)]],
    "Z": [[(0.15, 0.12), (0.85, 0.12), (0.15, 0.88), (0.85, 0.88)]],
    "0": [[(0.5, 0.1), (0.8, 0.28), (0.8, 0.72), (0.5, 0.9), (0.2, 0.72), (0.2, 0.28), (0.5, 0.1)]],
    "1": [[(0.32, 0.26), (0.54, 0.1), (0.54, 0.9)], [(0.26, 0.9), (0.8, 0.9)]],
    "2": [[(0.18, 0.28), (0.4, 0.1), (0.74, 0.14), (0.82, 0.34), (0.18, 0.88), (0.84, 0.88)]],
    "3": [[(0.18, 0.16), (0.76, 0.16), (0.44, 0.46), (0.78, 0.56), (0.78, 0.82), (0.44, 0.9), (0.16, 0.8)]],
    "4": [[(0.7, 0.9), (0.7, 0.1), (0.16, 0.64), (0.86, 0.64)]],
    "6": [[(0.76, 0.16), (0.44, 0.1), (0.2, 0.34), (0.2, 0.76), (0.5, 0.9), (0.8, 0.76), (0.8, 0.54), (0.5, 0.44), (0.2, 0.56)]],
    "+": [[(0.5, 0.22), (0.5, 0.78)], [(0.22, 0.5), (0.78, 0.5)]],
    ">": [[(0.22, 0.2), (0.78, 0.5), (0.22, 0.8)]],
    "_": [[(0.18, 0.84), (0.84, 0.84)]],
    "{": [[(0.72, 0.12), (0.52, 0.18), (0.52, 0.42), (0.34, 0.5), (0.52, 0.58), (0.52, 0.82), (0.72, 0.88)]],
    "}": [[(0.28, 0.12), (0.48, 0.18), (0.48, 0.42), (0.66, 0.5), (0.48, 0.58), (0.48, 0.82), (0.28, 0.88)]],
    "a": [[(0.24, 0.46), (0.54, 0.4), (0.76, 0.54), (0.76, 0.88)],
          [(0.76, 0.64), (0.36, 0.64), (0.2, 0.76), (0.36, 0.88), (0.76, 0.86)]],
    "g": [[(0.78, 0.4), (0.38, 0.38), (0.2, 0.54), (0.38, 0.72), (0.78, 0.7)],
          [(0.78, 0.38), (0.78, 0.86), (0.54, 0.96), (0.24, 0.92)]],
    "n": [[(0.2, 0.9), (0.2, 0.38)], [(0.2, 0.54), (0.48, 0.38), (0.76, 0.46), (0.76, 0.9)]],
}


def _draw_text(d: ImageDraw.ImageDraw, text: str, cx: float, cy: float, h: float,
               color, stroke: int = 10, tracking: float = 0.76):
    w_ch = h * 0.68
    step = w_ch * tracking
    total_w = w_ch + (len(text) - 1) * step if len(text) > 1 else w_ch
    x0 = cx - total_w / 2.0
    y0 = cy - h / 2.0
    col = _rgba(color)
    for idx, ch in enumerate(text):
        strokes = VECTOR_GLYPHS.get(ch)
        if not strokes and ch.upper() in VECTOR_GLYPHS:
            strokes = VECTOR_GLYPHS[ch.upper()]
        if not strokes:
            continue
        gx = x0 + idx * step
        for poly in strokes:
            pts = [(gx + px * w_ch, y0 + py * h) for (px, py) in poly]
            d.line(pts, fill=col, width=stroke, joint="curve")


def _draw_gear(d: ImageDraw.ImageDraw, cx: float, cy: float, r_out: float, r_in: float,
               r_hole: float, teeth: int, fill, outline, width: int = 5):
    import math
    pts = []
    steps = teeth * 4
    for i in range(steps):
        ang = (2.0 * math.pi * i) / steps
        mod = i % 4
        rad = r_out if mod in (1, 2) else r_in
        pts.append((cx + rad * math.cos(ang), cy + rad * math.sin(ang)))
    d.polygon(pts, fill=_rgba(fill), outline=_rgba(outline), width=width)
    if r_hole > 0:
        d.ellipse([cx - r_hole, cy - r_hole, cx + r_hole, cy + r_hole],
                  fill=(24, 34, 52, 230), outline=_rgba(outline), width=max(3, width - 1))


def _paint_icon(name: str, canvas_sz: int = 256) -> Image.Image:
    s = canvas_sz
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    # ---------------- Core Shell & System File Types ----------------
    if name in ("folder", "files"):
        # Crisp Slate glowing golden folder
        _rrect(d, 18, 42, 114, 96, 18, "#D48817", "#A46409", 4)
        _rrect(d, 18, 66, 238, 214, 24, "#F7B932", "#BA760C", 5)
        d.rounded_rectangle([24, 72, 232, 134], radius=18, fill=_rgba("#FFD563"))
        _rrect(d, 24, 92, 232, 208, 20, "#F5B428")
        if name == "files":
            # Crisp front window badge for File Explorer
            _rrect(d, 118, 116, 216, 192, 16, "#EEF4FF", "#3478D8", 5)
            d.rounded_rectangle([122, 120, 212, 140], radius=10, fill=_rgba("#3584E4"))
            d.line([(134, 156), (198, 156)], fill=_rgba("#5A78A0"), width=6)
            d.line([(134, 174), (182, 174)], fill=_rgba("#5A78A0"), width=6)

    elif name == "terminal":
        _badge_plate(img, "#1E283A", "#0C1119", "#526888", 40)
        d.rounded_rectangle([26, 26, 230, 62], radius=18, fill=_rgba("#2D3B52"))
        d.ellipse([42, 37, 56, 51], fill=_rgba("#E5534B"))
        d.ellipse([64, 37, 78, 51], fill=_rgba("#E6A82E"))
        d.ellipse([86, 37, 100, 51], fill=_rgba("#3FB950"))
        _draw_text(d, ">_", 124, 148, 84, "#4CE07A", stroke=16, tracking=0.92)

    elif name == "settings":
        _badge_plate(img, "#263B59", "#152033", "#6496DA", 46)
        _draw_gear(d, 128, 128, 86, 66, 28, 8, "#7EC0FF", "#E8F4FF", 6)

    elif name == "monitor":
        _badge_plate(img, "#14262E", "#0B151B", "#39BA7E", 42)
        d.line([(28, 192), (228, 192)], fill=_rgba("#245242"), width=4)
        for bx in (56, 104, 152, 200):
            d.line([(bx, 48), (bx, 200)], fill=_rgba("#1C3E34"), width=3)
        pts = [(30, 154), (70, 154), (92, 92), (118, 186), (148, 58), (176, 168), (196, 126), (226, 126)]
        d.line(pts, fill=_rgba("#4CE896"), width=12, joint="curve")

    elif name in ("editor", "doc"):
        _rrect(d, 40, 20, 212, 236, 24, "#F2F6FC", "#7A8FA8", 6)
        d.polygon([(164, 20), (212, 68), (164, 68)], fill=_rgba("#C6D4EA"), outline=_rgba("#7A8FA8"), width=4)
        d.line([(68, 92), (172, 92)], fill=_rgba("#3584E4"), width=10)
        d.line([(68, 124), (182, 124)], fill=_rgba("#627690"), width=8)
        d.line([(68, 154), (164, 154)], fill=_rgba("#627690"), width=8)
        d.line([(68, 184), (144, 184)], fill=_rgba("#8496B0"), width=8)
        if name == "editor":
            # Gold pencil overlapping lower-right
            d.polygon([(126, 208), (218, 116), (236, 134), (144, 226)], fill=_rgba("#F0A82E"), outline=_rgba("#7A4E04"), width=5)
            d.polygon([(114, 226), (126, 208), (144, 226)], fill=_rgba("#243040"))

    elif name in ("viewer", "image"):
        _badge_plate(img, "#1B2E4E", "#121E34", "#6AAEFF", 40)
        d.ellipse([160, 44, 206, 90], fill=_rgba("#FFD24A"))
        d.polygon([(24, 218), (94, 108), (156, 218)], fill=_rgba("#38B26C"))
        d.polygon([(92, 218), (156, 128), (232, 218)], fill=_rgba("#54D48A"))

    elif name == "video":
        _badge_plate(img, "#321C4D", "#180D29", "#A874FF", 44)
        _rrect(d, 38, 46, 218, 210, 22, "#241438", "#C89BFF", 5)
        for sx in (52, 184):
            for sy in range(62, 198, 36):
                _rrect(d, sx, sy, sx + 20, sy + 20, 4, "#C89BFF")
        d.polygon([(104, 88), (104, 168), (168, 128)], fill=_rgba("#FFFFFF"))

    elif name == "audio":
        _badge_plate(img, "#143844", "#0C1E26", "#42D4E6", 44)
        d.ellipse([60, 150, 110, 196], fill=_rgba("#62EEFF"))
        d.ellipse([142, 134, 192, 180], fill=_rgba("#62EEFF"))
        d.line([(104, 170), (104, 62), (186, 46), (186, 156)], fill=_rgba("#62EEFF"), width=14)
        d.line([(104, 86), (186, 70)], fill=_rgba("#9BF6FF"), width=10)

    elif name == "driver":
        _badge_plate(img, "#35261D", "#1E140E", "#E68A3E", 40)
        for p in (68, 108, 148, 188):
            d.rectangle([p - 7, 20, p + 7, 48], fill=_rgba("#F0BE68"))
            d.rectangle([p - 7, 208, p + 7, 236], fill=_rgba("#F0BE68"))
            d.rectangle([20, p - 7, 48, p + 7], fill=_rgba("#F0BE68"))
            d.rectangle([208, p - 7, 236, p + 7], fill=_rgba("#F0BE68"))
        _rrect(d, 48, 48, 208, 208, 20, "#242B36", "#F09C4A", 6)
        _rrect(d, 82, 82, 174, 174, 12, "#F0943C")
        d.rectangle([108, 108, 148, 148], fill=_rgba("#242B36"))

    elif name == "config":
        _rrect(d, 40, 20, 212, 236, 24, "#2B3547", "#7D95B8", 6)
        _draw_gear(d, 126, 128, 60, 44, 18, 8, "#F2B63D", "#FFF0BE", 5)

    elif name == "script":
        _badge_plate(img, "#123A36", "#0A201E", "#42D4B0", 42)
        _draw_text(d, "{}", 128, 128, 104, "#6CF5CA", stroke=15, tracking=0.88)

    elif name == "app":
        _badge_plate(img, "#265599", "#152F59", "#6EB2FF", 46)
        d.polygon([(128, 48), (196, 86), (128, 124), (60, 86)], fill=_rgba("#8FD0FF"))
        d.polygon([(60, 86), (128, 124), (128, 204), (60, 166)], fill=_rgba("#3B84E8"))
        d.polygon([(196, 86), (128, 124), (128, 204), (196, 166)], fill=_rgba("#205DBB"))

    elif name == "game":
        _badge_plate(img, "#2B2D6E", "#161840", "#828AFF", 46)
        _rrect(d, 40, 82, 216, 174, 42, "#4B62B8", "#B4C8FF", 5)
        d.rectangle([76, 110, 92, 148], fill=_rgba("#FFFFFF"))
        d.rectangle([65, 121, 103, 137], fill=_rgba("#FFFFFF"))
        d.ellipse([162, 106, 180, 124], fill=_rgba("#54E688"))
        d.ellipse([180, 126, 198, 144], fill=_rgba("#FF625A"))
        d.ellipse([144, 126, 162, 144], fill=_rgba("#62C8FF"))
        d.ellipse([162, 144, 180, 162], fill=_rgba("#FFD24A"))

    elif name == "theme":
        _badge_plate(img, "#2B2242", "#171126", "#D29EFF", 46)
        d.ellipse([44, 44, 212, 212], fill=_rgba("#EAEFF7"), outline=_rgba("#96A6C2"), width=5)
        d.ellipse([138, 140, 184, 186], fill=_rgba("#2B2242"))
        for cx, cy, col in [(92, 82, "#FF5252"), (144, 74, "#FFB830"), (174, 110, "#4CE07A"), (80, 134, "#4A9EFF")]:
            d.ellipse([cx - 16, cy - 16, cx + 16, cy + 16], fill=_rgba(col))

    elif name == "layout":
        _badge_plate(img, "#183B4E", "#0E222E", "#5CC8FF", 42)
        _rrect(d, 36, 42, 220, 184, 14, "#1C4F6B", "#88DEFF", 5)
        _rrect(d, 46, 52, 114, 174, 10, "#4CB8FF")
        _rrect(d, 124, 52, 210, 110, 10, "#8AE2FF")
        _rrect(d, 124, 120, 210, 174, 10, "#348CE0")
        _rrect(d, 36, 194, 220, 220, 10, "#DDF4FF")

    elif name == "power":
        _badge_plate(img, "#591A24", "#2E0C12", "#FF6878", 46)
        d.arc([60, 62, 196, 198], start=-55, end=235, fill=_rgba("#FFFFFF"), width=18)
        d.line([(128, 48), (128, 128)], fill=_rgba("#FFFFFF"), width=18)

    elif name == "start_logo":
        # Original Slate beveled obsidian-sapphire prism diamond emblem
        _badge_plate(img, "#14294A", "#0A1528", "#4DA6FF", 48)
        d.polygon([(128, 36), (208, 92), (128, 148), (48, 92)], fill=_rgba("#62C8FF"), outline=_rgba("#C6EAFF"), width=4)
        d.polygon([(48, 92), (128, 148), (128, 214), (48, 158)], fill=_rgba("#2B78E4"), outline=_rgba("#84C6FF"), width=3)
        d.polygon([(208, 92), (128, 148), (128, 214), (208, 158)], fill=_rgba("#1C52B8"), outline=_rgba("#68ACFF"), width=3)
        d.polygon([(128, 56), (174, 92), (128, 128), (82, 92)], fill=_rgba("#9CE2FF"))

    # ---------------- Studio Creative Suite ----------------
    elif name == "paint":
        _badge_plate(img, "#35214D", "#19102A", "#D488FF", 46)
        d.ellipse([44, 46, 208, 208], fill=_rgba("#F4F7FC"), outline=_rgba("#8EA0BA"), width=4)
        for cx, cy, col in [(88, 88, "#FF4D5E"), (138, 76, "#FFC83D"), (174, 112, "#46E382"), (82, 146, "#3D9BFF")]:
            d.ellipse([cx - 17, cy - 17, cx + 17, cy + 17], fill=_rgba(col))
        d.polygon([(126, 196), (206, 104), (222, 120), (142, 212)], fill=_rgba("#FF8B38"), outline=_rgba("#7A3408"), width=4)

    elif name == "player":
        _badge_plate(img, "#152654", "#0A1330", "#66B8FF", 46)
        d.polygon([(128, 34), (218, 128), (128, 222), (38, 128)], fill=_rgba("#204EA8"), outline=_rgba("#92D2FF"), width=5)
        d.polygon([(102, 82), (102, 174), (176, 128)], fill=_rgba("#FFFFFF"))

    elif name == "videoedit":
        _badge_plate(img, "#3B1E4A", "#1C0D26", "#E07BFF", 46)
        _rrect(d, 36, 62, 220, 194, 18, "#251438", "#FF9A44", 5)
        _rrect(d, 50, 82, 132, 122, 8, "#4DA6FF")
        _rrect(d, 140, 82, 206, 122, 8, "#E86BFF")
        _rrect(d, 50, 134, 166, 174, 8, "#42D496")
        d.line([(128, 42), (128, 214)], fill=_rgba("#FF5454"), width=8)

    elif name == "audioedit":
        _badge_plate(img, "#102E38", "#07181E", "#3CE6D2", 46)
        bars = [(52, 116), (82, 74), (112, 54), (142, 92), (172, 64), (202, 120)]
        cols = ["#3CE6D2", "#4AB8FF", "#9B7AFF", "#FF6B9D", "#FFC84A", "#4CE88A"]
        for (bx, top_y), c in zip(bars, cols):
            _rrect(d, bx - 10, top_y, bx + 10, 206, 8, c)

    elif name == "edit":
        _badge_plate(img, "#1A3224", "#0D1A13", "#56D482", 42)
        d.polygon([(52, 56), (92, 56), (128, 154), (164, 56), (204, 56), (144, 200), (112, 200)],
                  fill=_rgba("#5AE68A"), outline=_rgba("#E4FFE8"), width=4)

    # ---------------- Games ----------------
    elif name == "doom":
        _badge_plate(img, "#4A1210", "#1E0605", "#FF4830", 42)
        # Iconic Doom Marine crimson/brass emblem + fiery 'D'
        d.polygon([(46, 52), (210, 52), (192, 196), (128, 224), (64, 196)], fill=_rgba("#B82014"), outline=_rgba("#FFAA30"), width=6)
        _draw_text(d, "D", 128, 128, 112, "#FFE048", stroke=16)

    elif name == "quake":
        _badge_plate(img, "#3D2212", "#1A0D06", "#E07A30", 42)
        d.arc([58, 48, 198, 178], start=130, end=50, fill=_rgba("#E67E28"), width=20)
        d.line([(128, 40), (128, 218)], fill=_rgba("#FF9C42"), width=18)

    elif name == "wolf3d":
        _badge_plate(img, "#2E3642", "#151920", "#C83C3C", 42)
        d.polygon([(52, 74), (204, 74), (176, 178), (128, 210), (80, 178)], fill=_rgba("#A81C1C"), outline=_rgba("#DCE4F0"), width=6)
        _draw_text(d, "W", 128, 134, 88, "#FFFFFF", stroke=14)

    elif name == "mario":
        _badge_plate(img, "#267AE0", "#12428C", "#6EC4FF", 44)
        d.pieslice([44, 48, 212, 180], 180, 360, fill=_rgba("#E82820"))
        _rrect(d, 40, 122, 216, 160, 14, "#B81812")
        d.ellipse([96, 72, 160, 134], fill=_rgba("#FFFFFF"))
        _draw_text(d, "M", 128, 103, 44, "#E82820", stroke=8)

    elif name == "zelda":
        _badge_plate(img, "#104A28", "#072614", "#F2C638", 44)
        # Golden Triforce
        d.polygon([(128, 44), (82, 126), (174, 126)], fill=_rgba("#FFD842"), outline=_rgba("#FFF2A0"), width=4)
        d.polygon([(82, 126), (36, 206), (128, 206)], fill=_rgba("#F0BE28"), outline=_rgba("#FFF2A0"), width=4)
        d.polygon([(174, 126), (128, 206), (220, 206)], fill=_rgba("#F0BE28"), outline=_rgba("#FFF2A0"), width=4)

    elif name == "pokered":
        _badge_plate(img, "#261822", "#140A10", "#FF5252", 46)
        d.pieslice([40, 40, 216, 216], 180, 360, fill=_rgba("#E82E2E"), outline=_rgba("#1C1E26"), width=6)
        d.pieslice([40, 40, 216, 216], 0, 180, fill=_rgba("#F4F6FA"), outline=_rgba("#1C1E26"), width=6)
        d.line([(40, 128), (216, 128)], fill=_rgba("#1C1E26"), width=16)
        d.ellipse([98, 98, 158, 158], fill=_rgba("#FFFFFF"), outline=_rgba("#1C1E26"), width=12)
        d.ellipse([114, 114, 142, 142], fill=_rgba("#E4ECFF"))

    elif name == "pacman":
        _badge_plate(img, "#141848", "#0A0C24", "#4868FF", 46)
        d.pieslice([44, 44, 198, 198], 35, 325, fill=_rgba("#FFE228"), outline=_rgba("#FFB400"), width=5)
        d.ellipse([122, 68, 142, 88], fill=_rgba("#141848"))
        d.ellipse([186, 118, 204, 136], fill=_rgba("#FFF0A0"))
        d.ellipse([212, 118, 228, 134], fill=_rgba("#FFF0A0"))

    elif name == "tetris":
        _badge_plate(img, "#151E34", "#0C1220", "#58A6FF", 42)
        blocks = [
            (54, 154, "#FF5252"), (96, 154, "#FF5252"), (138, 154, "#3CD87A"), (138, 112, "#3CD87A"),
            (96, 112, "#46B8FF"), (96, 70, "#FFD238"), (54, 70, "#FFD238"), (138, 70, "#D068FF"),
        ]
        for bx, by, col in blocks:
            _rrect(d, bx, by, bx + 38, by + 38, 6, col, "#FFFFFF", 3)

    elif name == "snake":
        _badge_plate(img, "#122B1E", "#0A1810", "#4AE07A", 44)
        d.line([(54, 184), (176, 184), (176, 128), (74, 128), (74, 76), (138, 76)],
               fill=_rgba("#4CE87A"), width=26, joint="curve")
        d.ellipse([124, 58, 162, 94], fill=_rgba("#72FF9C"))
        d.ellipse([182, 56, 216, 90], fill=_rgba("#FF4848"))

    elif name == "pong":
        _badge_plate(img, "#111622", "#07090F", "#6C82A4", 42)
        for dy in range(36, 220, 26):
            d.rectangle([124, dy, 132, dy + 14], fill=_rgba("#4A5C78"))
        _rrect(d, 42, 62, 62, 146, 6, "#FFFFFF")
        _rrect(d, 194, 114, 214, 198, 6, "#46E09E")
        d.ellipse([114, 108, 142, 136], fill=_rgba("#FFD84A"))

    elif name == "minesweeper":
        _badge_plate(img, "#2B3442", "#181E26", "#889AB4", 40)
        d.ellipse([78, 86, 178, 186], fill=_rgba("#242830"), outline=_rgba("#DCE4F0"), width=5)
        for p in ((128, 52), (128, 220), (44, 136), (212, 136), (68, 76), (188, 196), (68, 196), (188, 76)):
            d.line([(128, 136), p], fill=_rgba("#DCE4F0"), width=8)
        d.ellipse([74, 82, 182, 190], fill=_rgba("#181C24"))
        d.ellipse([100, 104, 124, 128], fill=_rgba("#FF4646"))

    elif name == "maze":
        _badge_plate(img, "#1B2840", "#0E1624", "#46D29E", 42)
        d.rectangle([44, 44, 212, 212], outline=_rgba("#72B4FF"), width=12)
        d.line([(98, 44), (98, 158), (156, 158)], fill=_rgba("#72B4FF"), width=12)
        d.line([(156, 98), (156, 212)], fill=_rgba("#72B4FF"), width=12)
        d.line([(44, 102), (98, 102)], fill=_rgba("#72B4FF"), width=12)
        d.ellipse([58, 58, 84, 84], fill=_rgba("#4CE88A"))
        d.ellipse([172, 172, 198, 198], fill=_rgba("#FFD242"))

    elif name == "invaders":
        _badge_plate(img, "#141028", "#0A0716", "#76FF6A", 42)
        pix = [
            (2, 0), (8, 0), (3, 1), (7, 1), (2, 2), (3, 2), (4, 2), (5, 2), (6, 2), (7, 2), (8, 2),
            (1, 3), (2, 3), (4, 3), (5, 3), (6, 3), (8, 3), (9, 3),
            (0, 4), (1, 4), (2, 4), (3, 4), (4, 4), (5, 4), (6, 4), (7, 4), (8, 4), (9, 4), (10, 4),
            (0, 5), (2, 5), (3, 5), (4, 5), (5, 5), (6, 5), (7, 5), (8, 5), (10, 5),
            (0, 6), (2, 6), (8, 6), (10, 6), (3, 7), (4, 7), (6, 7), (7, 7),
        ]
        for px, py in pix:
            x0, y0 = 40 + px * 16, 64 + py * 16
            d.rectangle([x0, y0, x0 + 14, y0 + 14], fill=_rgba("#74FF68"))

    elif name == "spacewar":
        _badge_plate(img, "#0C1226", "#050712", "#68A0FF", 44)
        d.ellipse([110, 110, 146, 146], fill=_rgba("#FFD858"))
        d.polygon([(52, 68), (100, 82), (66, 116)], fill=_rgba("#5CE2FF"))
        d.polygon([(204, 188), (156, 174), (190, 140)], fill=_rgba("#FF6858"))

    elif name == "donkey_kong":
        _badge_plate(img, "#26121A", "#12080C", "#FF5462", 42)
        for gy in (72, 134, 196):
            d.rectangle([38, gy, 218, gy + 16], fill=_rgba("#D93848"))
        _rrect(d, 96, 86, 156, 132, 16, "#A65A24", "#F2A862", 4)

    elif name == "ashen_realms":
        _badge_plate(img, "#1C1422", "#0D0910", "#F07030", 42)
        # Crown + glowing ember blade
        d.polygon([(52, 170), (52, 86), (92, 124), (128, 60), (164, 124), (204, 86), (204, 170)],
                  fill=_rgba("#F07828"), outline=_rgba("#FFD878"), width=5)
        d.rectangle([118, 136, 138, 214], fill=_rgba("#FFFFFF"))

    # ---------------- Browser, Networking, 3D & Utilities ----------------
    elif name == "firefox":
        _badge_plate(img, "#1E2254", "#111230", "#FF8638", 46)
        d.ellipse([60, 60, 196, 196], fill=_rgba("#2E8BFF"))
        d.arc([40, 44, 216, 216], start=35, end=310, fill=_rgba("#FF7224"), width=28)
        d.ellipse([142, 48, 196, 98], fill=_rgba("#FFB838"))

    elif name == "git":
        _badge_plate(img, "#381B14", "#1C0C08", "#F06038", 44)
        d.polygon([(128, 38), (218, 128), (128, 218), (38, 128)], fill=_rgba("#F05032"), outline=_rgba("#FFAE88"), width=5)
        d.line([(106, 78), (106, 172)], fill=_rgba("#FFFFFF"), width=12)
        d.line([(106, 108), (154, 140)], fill=_rgba("#FFFFFF"), width=12)
        d.ellipse([92, 158, 120, 186], fill=_rgba("#FFFFFF"))
        d.ellipse([142, 126, 170, 154], fill=_rgba("#FFFFFF"))

    elif name in ("gl_cube", "gl_gears", "gl_teapot", "sdk_3d_audio_demo"):
        _badge_plate(img, "#162A4A", "#0A1428", "#4CD8FF", 44)
        if name == "gl_gears":
            _draw_gear(d, 102, 108, 48, 35, 14, 7, "#FF6458", "#FFD0C8", 4)
            _draw_gear(d, 164, 156, 42, 30, 12, 7, "#58D4FF", "#D8F6FF", 4)
        elif name == "gl_teapot":
            _rrect(d, 68, 92, 184, 192, 34, "#E8A042", "#FFE6A8", 5)
            d.arc([164, 104, 214, 162], start=-90, end=90, fill=_rgba("#FFE6A8"), width=10)
            d.line([(74, 128), (42, 92)], fill=_rgba("#FFE6A8"), width=14)
        else:
            d.polygon([(128, 46), (198, 86), (128, 126), (58, 86)], fill=_rgba("#8CEAFF"), outline=_rgba("#FFFFFF"), width=4)
            d.polygon([(58, 86), (128, 126), (128, 208), (58, 168)], fill=_rgba("#3A96E8"), outline=_rgba("#FFFFFF"), width=4)
            d.polygon([(198, 86), (128, 126), (128, 208), (198, 168)], fill=_rgba("#2460B8"), outline=_rgba("#FFFFFF"), width=4)
            if name == "sdk_3d_audio_demo":
                d.arc([28, 44, 228, 228], start=-35, end=35, fill=_rgba("#58FF9A"), width=9)

    elif name == "fps_meter":
        _badge_plate(img, "#1B2E22", "#0D1811", "#5AE87E", 44)
        d.arc([48, 52, 208, 212], start=150, end=30, fill=_rgba("#46E080"), width=18)
        d.line([(128, 142), (186, 86)], fill=_rgba("#FF5A4E"), width=12)
        d.ellipse([112, 126, 144, 158], fill=_rgba("#FFFFFF"))

    elif name == "gpu_info":
        _badge_plate(img, "#1E2C3E", "#101824", "#6AB4FF", 40)
        _rrect(d, 36, 72, 220, 176, 16, "#2C425E", "#A0CCFF", 5)
        d.ellipse([54, 88, 122, 156], fill=_rgba("#162230"), outline=_rgba("#5CC8FF"), width=5)
        d.ellipse([134, 88, 202, 156], fill=_rgba("#162230"), outline=_rgba("#5CC8FF"), width=5)
        _rrect(d, 64, 176, 142, 194, 4, "#F0B842")

    elif name == "ping":
        _badge_plate(img, "#10303E", "#081820", "#46D8FF", 46)
        for r in (26, 54, 82):
            d.ellipse([128 - r, 128 - r, 128 + r, 128 + r], outline=_rgba("#4CE8B0"), width=7)
        d.ellipse([114, 114, 142, 142], fill=_rgba("#FFFFFF"))

    elif name in ("hosting_server", "hosting_client"):
        c_hi = "#3888E8" if name == "hosting_server" else "#2CA07A"
        _badge_plate(img, "#182840", "#0C1422", c_hi, 42)
        _rrect(d, 44, 52, 212, 112, 14, "#2A3E5C", c_hi, 5)
        _rrect(d, 44, 134, 212, 194, 14, "#2A3E5C", c_hi, 5)
        d.ellipse([64, 72, 82, 90], fill=_rgba("#4CE87A"))
        d.ellipse([64, 154, 82, 172], fill=_rgba("#4CE8FF"))
        if name == "hosting_client":
            d.line([(168, 70), (168, 176)], fill=_rgba("#FFFFFF"), width=12)
            d.line([(144, 152), (168, 176), (192, 152)], fill=_rgba("#FFFFFF"), width=12)

    elif name == "binfmt":
        _badge_plate(img, "#262844", "#141628", "#8C9EFF", 42)
        _draw_text(d, "01", 128, 128, 92, "#96B8FF", stroke=15)

    elif name == "setfont":
        _badge_plate(img, "#263042", "#141A24", "#82B4FF", 42)
        _draw_text(d, "Aa", 128, 128, 96, "#FFFFFF", stroke=14, tracking=0.82)

    elif name == "term_ctl":
        _badge_plate(img, "#182636", "#0D1620", "#4EE8A2", 42)
        _draw_text(d, ">_", 108, 118, 74, "#68F2B0", stroke=14)
        d.polygon([(164, 72), (196, 124), (166, 124), (186, 184), (138, 122), (168, 122)], fill=_rgba("#FFD842"))

    elif name in ("hello", "echo"):
        _badge_plate(img, "#1E4266", "#102438", "#62B8FF", 44)
        _rrect(d, 44, 58, 212, 176, 30, "#EBF4FF", "#68B4FF", 4)
        d.polygon([(74, 174), (108, 174), (66, 210)], fill=_rgba("#EBF4FF"))
        _draw_text(d, "HI" if name == "hello" else ">", 128, 118, 66, "#246AE0", stroke=13)

    elif name in ("lang_ru", "lang_ua", "lang_zh"):
        _badge_plate(img, "#222E46", "#121826", "#78AEFF", 44)
        if name == "lang_ru":
            d.rectangle([38, 42, 218, 86], fill=_rgba("#FFFFFF"))
            d.rectangle([38, 86, 218, 130], fill=_rgba("#2468E0"))
            d.rectangle([38, 130, 218, 174], fill=_rgba("#DC3434"))
            _draw_text(d, "RU", 128, 200, 40, "#FFFFFF", stroke=8)
        elif name == "lang_ua":
            d.rectangle([38, 44, 218, 110], fill=_rgba("#2878E8"))
            d.rectangle([38, 110, 218, 174], fill=_rgba("#F8CE32"))
            _draw_text(d, "UA", 128, 200, 40, "#FFFFFF", stroke=8)
        else:
            d.rectangle([38, 44, 218, 174], fill=_rgba("#D62828"))
            d.polygon([(74, 62), (82, 86), (106, 86), (86, 100), (94, 122), (74, 108), (54, 122), (62, 100), (42, 86), (66, 86)],
                      fill=_rgba("#FFD838"))
            _draw_text(d, "ZH", 128, 200, 40, "#FFFFFF", stroke=8)

    elif name in ("elf_loader", "elf64_loader"):
        _badge_plate(img, "#262048", "#120E26", "#A484FF", 42)
        lbl = "E64" if name == "elf64_loader" else "ELF"
        _draw_text(d, lbl, 128, 128, 64, "#D6B8FF", stroke=12, tracking=0.72)

    # ---------------- Compilers & Toolchain ----------------
    elif name in ("tcc", "gcc", "gxx", "ld", "as", "ar", "ranlib", "objcopy", "objdump", "readelf", "nm", "strip"):
        styles = {
            "tcc":     ("#1C3B58", "#0E2034", "#5CC2FF", "TCC"),
            "gcc":     ("#2B3B54", "#152030", "#7CB8FF", "GCC"),
            "gxx":     ("#263560", "#131C38", "#88A8FF", "G++"),
            "ld":      ("#382A4E", "#1A1228", "#C898FF", "LD"),
            "as":      ("#223D36", "#10201C", "#5CE8BA", "AS"),
            "ar":      ("#48321E", "#24180D", "#F0AA58", "AR"),
            "ranlib":  ("#3C3022", "#1E1810", "#E8BA62", "RL"),
            "objcopy": ("#1D3C46", "#0D2026", "#58D8EE", "OC"),
            "objdump": ("#2C364A", "#161B28", "#8CAEFF", "OD"),
            "readelf": ("#362850", "#1A122B", "#BC92FF", "RE"),
            "nm":      ("#223B2B", "#102016", "#64E08C", "NM"),
            "strip":   ("#46242C", "#241016", "#FF7892", "ST"),
        }
        ct, cb, bd, txt = styles[name]
        _badge_plate(img, ct, cb, bd, 42)
        _draw_text(d, txt, 128, 128, 72 if len(txt) <= 2 else 58, "#FFFFFF", stroke=13, tracking=0.78)

    elif name in ("lua", "luac"):
        _badge_plate(img, "#121C4E", "#080D2B", "#6A8EFF", 46)
        d.ellipse([48, 48, 208, 208], fill=_rgba("#2442C8"), outline=_rgba("#9AB8FF"), width=5)
        d.ellipse([128, 72, 168, 112], fill=_rgba("#FFFFFF"))
        d.ellipse([186, 40, 218, 72], fill=_rgba("#9AB8FF"))

    elif name == "microphone":
        _badge_plate(img, "#243050", "#11182C", "#4EE8C2", 44)
        # Studio condenser mic capsule + stand + live wave arcs
        _rrect(d, 100, 48, 156, 134, 28, "#D8E4F8", "#78B8FF", 5)
        for gy in (70, 86, 102):
            d.line([(106, gy), (150, gy)], fill=_rgba("#4A6A98"), width=4)
        d.arc([82, 82, 174, 158], start=0, end=180, fill=_rgba("#4EE8C2"), width=10)
        d.line([(128, 158), (128, 198)], fill=_rgba("#DCE8F8"), width=10)
        d.line([(92, 198), (164, 198)], fill=_rgba("#4EE8C2"), width=10)

    elif name == "midi":
        _badge_plate(img, "#2E204E", "#150D2A", "#F0A842", 44)
        d.ellipse([54, 54, 202, 202], fill=_rgba("#1E2840"), outline=_rgba("#F0A842"), width=7)
        for px, py in [(86, 126), (98, 94), (128, 82), (158, 94), (170, 126)]:
            d.ellipse([px - 10, py - 10, px + 10, py + 10], fill=_rgba("#FFE07A"))
        d.rectangle([116, 166, 140, 194], fill=_rgba("#58E0FF"))

    # ---------------- Specific Kernel Drivers ----------------
    elif name in ("rtl8139", "net", "touchpad", "gamepad", "custom_proto", "ashen_sys", "posix", "slate"):
        d_styles = {
            "rtl8139":      ("#143B46", "#0B1E26", "#4CE0F0", "ETH"),
            "net":          ("#12364E", "#0A1C2B", "#52D0FF", "NET"),
            "touchpad":     ("#1E364D", "#101E2E", "#62B8FF", "TP"),
            "gamepad":      ("#2E2858", "#161232", "#9A88FF", "GP"),
            "custom_proto": ("#36284A", "#1C1228", "#CA88FF", "XM"),
            "ashen_sys":    ("#46241C", "#22100B", "#FF8648", "AS"),
            "posix":        ("#203D34", "#0E201A", "#56E0A8", "API"),
            "slate":        ("#1D3860", "#0F1E38", "#62B8FF", "SL"),
        }
        ct, cb, bd, txt = d_styles[name]
        _badge_plate(img, ct, cb, bd, 40)
        _draw_text(d, txt, 128, 128, 66 if len(txt) <= 2 else 54, "#FFFFFF", stroke=13, tracking=0.78)

    else:
        _badge_plate(img, "#264672", "#142642", "#62AAFF", 44)
        _draw_text(d, name[:2].upper(), 128, 128, 74, "#FFFFFF", stroke=13)

    return img


def build_ico_bytes(master_images: dict[int, Image.Image]) -> bytes:
    """Encode multi-size 32bpp BGRA BMP-DIB + 1bpp AND-mask .ico icon."""
    entries = []
    dib_blobs = []
    for sz in sorted(master_images.keys()):
        im = master_images[sz].convert("RGBA")
        w, h = im.size
        raw = im.tobytes("raw", "RGBA")
        xor_data = bytearray(w * h * 4)
        and_stride = ((w + 31) // 32) * 4
        and_data = bytearray(and_stride * h)
        for y in range(h):
            src_y = h - 1 - y  # bottom-up BMP scanline
            for x in range(w):
                si = (src_y * w + x) * 4
                di = (y * w + x) * 4
                r, g, b, a = raw[si], raw[si + 1], raw[si + 2], raw[si + 3]
                xor_data[di + 0] = b
                xor_data[di + 1] = g
                xor_data[di + 2] = r
                xor_data[di + 3] = a
                if a < 16:
                    and_data[y * and_stride + (x >> 3)] |= (0x80 >> (x & 7))
        hdr = struct.pack(
            "<IIIHHIIIIII",
            40,           # biSize
            w,            # biWidth
            h * 2,        # biHeight (XOR + AND mask)
            1,            # biPlanes
            32,           # biBitCount
            0,            # biCompression (BI_RGB)
            len(xor_data) + len(and_data),
            0, 0, 0, 0,
        )
        dib = hdr + bytes(xor_data) + bytes(and_data)
        dib_blobs.append((w, h, dib))

    offset = 6 + 16 * len(dib_blobs)
    header = struct.pack("<HHH", 0, 1, len(dib_blobs))
    for w, h, dib in dib_blobs:
        wb = w if w < 256 else 0
        hb = h if h < 256 else 0
        entries.append(struct.pack("<BBBBHHII", wb, hb, 0, 0, 1, 32, len(dib), offset))
        offset += len(dib)
    return header + b"".join(entries) + b"".join(d for _, _, d in dib_blobs)


ALL_GENERATED_ICONS = [
    # Built-in shell & file categories
    "files", "terminal", "settings", "monitor", "editor", "viewer",
    "folder", "doc", "image", "video", "audio", "driver", "config",
    "script", "app", "game", "theme", "layout", "power", "start_logo",
    # Studio suite
    "paint", "player", "videoedit", "audioedit", "edit",
    # Games
    "doom", "quake", "wolf3d", "mario", "zelda", "pokered", "pacman",
    "tetris", "snake", "pong", "minesweeper", "maze", "invaders",
    "spacewar", "donkey_kong", "ashen_realms",
    # Browser / 3D / Utilities / System apps
    "firefox", "git", "gl_cube", "gl_gears", "gl_teapot", "sdk_3d_audio_demo",
    "fps_meter", "gpu_info", "ping", "hosting_server", "hosting_client",
    "binfmt", "setfont", "term_ctl", "hello", "echo",
    "lang_ru", "lang_ua", "lang_zh", "elf_loader", "elf64_loader",
    # Toolchain (except nasm/micropython which copy upstream .ico directly)
    "tcc", "gcc", "gxx", "ld", "as", "ar", "ranlib",
    "objcopy", "objdump", "readelf", "nm", "strip", "lua", "luac",
    # Specific kernel drivers
    "rtl8139", "net", "touchpad", "gamepad", "microphone", "midi", "custom_proto", "ashen_sys", "posix", "slate",
]


def generate_all(project_root: Path, out_dir: Path) -> int:
    out_dir.mkdir(parents=True, exist_ok=True)
    count = 0
    for icon_name in ALL_GENERATED_ICONS:
        masters: dict[int, Image.Image] = {}
        hi = _paint_icon(icon_name, 256)
        for sz in ICO_SIZES:
            masters[sz] = hi.resize((sz, sz), Image.Resampling.LANCZOS)
        data = build_ico_bytes(masters)
        (out_dir / f"{icon_name}.ico").write_bytes(data)
        count += 1

    # Clean any stale SENSE icon subfolders so SENSE uses third_party icon directly
    for stale_dir_name in ("SENSE: The Game", "SENSE-The-Game"):
        stale_dir = out_dir / stale_dir_name
        if stale_dir.is_dir():
            shutil.rmtree(stale_dir, ignore_errors=True)

    # Preserve authentic original/upstream .ico files without modification
    upstream = {
        "nasm.ico": project_root / "applications" / "nasm" / "nsis" / "nasm.ico",
        "micropython.ico": project_root / "applications" / "micropython" / "logo" / "vector-logo-2.ico",
        "sense.ico": project_root / "third_party" / "SENSE-The-Game" / "app" / "src" / "main" / "assets" / "icon.ico",
    }
    for dst_name, src_path in upstream.items():
        if src_path.is_file():
            shutil.copy2(src_path, out_dir / dst_name)
            count += 1

    return count


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate Slate Shell .ico assets")
    parser.add_argument("--project-root", type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument("--out-dir", type=Path, default=None)
    args = parser.parse_args()
    out_dir = args.out_dir if args.out_dir else (args.project_root / "build" / "system" / "icons")
    n = generate_all(args.project_root, out_dir)
    print(f"[icons] Generated {n} .ico icon files in {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
