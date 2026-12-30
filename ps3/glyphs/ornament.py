"""Draws the scrollwork behind the four PlayStation face buttons (ornament.bti).

    python ornament.py [preview.png]

Original artwork in the manner of the game's own ornament. One picture is 128 units of the button layout wide, with the
diamond in its middle; the output is a 32-byte BTI header and GX-tiled IA8 (alpha, intensity).
"""
import math
import pathlib
import struct
import sys

import numpy as np
from PIL import Image, ImageFilter

SIZE, OVER, UNITS = 192, 6, 128.0
SPREAD, RING = 29.0, 16.6  # of the buttons from the middle; around each
N = SIZE * OVER


def stroke(field, points, widths):
    """Marks a line of changing width."""
    for (x, y), w in zip(points, widths):
        px, py, r = (x / UNITS + 0.5) * N, (y / UNITS + 0.5) * N, w / UNITS * N / 2
        x0, x1, y0, y1 = int(px - r - 1), int(px + r + 2), int(py - r - 1), int(py + r + 2)
        if x0 < 0 or y0 < 0 or x1 >= N or y1 >= N:
            continue
        gy, gx = np.mgrid[y0:y1, x0:x1]
        field[y0:y1, x0:x1] |= (gx - px) ** 2 + (gy - py) ** 2 <= r * r


def arc(cx, cy, r0, r1, a0, a1, w0, w1, steps=900):
    """From angle a0 to a1 (degrees, clockwise from the right), radius r0 to r1; the middle is widest."""
    points, widths = [], []
    for i in range(steps + 1):
        t = i / steps
        a, r = math.radians(a0 + (a1 - a0) * t), r0 + (r1 - r0) * t
        points.append((cx + r * math.cos(a), cy + r * math.sin(a)))
        widths.append(w0 + (w1 - w0) * math.sin(math.pi * t))
    return points, widths


def turn(points, quarter):
    for _ in range(quarter):
        points = [(-y, x) for x, y in points]
    return points


def draw():
    lines, holes = np.zeros((N, N), bool), np.zeros((N, N), bool)
    for q in range(4):
        cx, cy = turn([(SPREAD, 0.0)], q)[0]
        stroke(holes, [(cx, cy)], [2 * RING])
    for q in range(4):
        for points, widths in (
            arc(0, 0, 36.5, 36.5, 24, 66, 0.4, 1.7),   # between two buttons
            arc(0, 0, 33.2, 33.2, 30, 60, 0.3, 0.9),
            arc(0, 0, 11.0, 11.0, 12, 78, 0.3, 1.1),   # the star in the middle
            arc(29.7, 38.7, 7.4, 1.5, -140, 330, 0.35, 1.35),  # a scroll, and below its mirror image
            arc(23.9, 45.4, 3.4, 0.9, -60, 260, 0.3, 0.9),
        ):
            stroke(lines, turn(points, q), widths)
            stroke(lines, turn([(y, x) for x, y in points], q), widths)
    lines &= ~holes
    for q in range(4):
        cx, cy = turn([(SPREAD, 0.0)], q)[0]
        for r, off, w0, w1 in ((RING, 0.0, 0.7, 1.5), (RING - 1.9, 0.35, 0.3, 0.8)):
            for half in (0, 180):
                points, widths = arc(cx + off, cy + off, r, r, 45 + half, 225 + half, w0, w1, 1500)
                stroke(lines, points, widths)
    full = Image.fromarray((lines * 255).astype(np.uint8))
    line = np.asarray(full.resize((SIZE, SIZE), Image.LANCZOS), float) / 255
    shade = full.filter(ImageFilter.GaussianBlur(OVER * 1.3)).resize((SIZE, SIZE), Image.LANCZOS)
    shade = np.clip(np.asarray(shade, float) / 255 * 1.7, 0, 1) * 0.6
    alpha = line + shade * (1 - line)
    light = np.where(alpha > 0, line / np.maximum(alpha, 1e-6), 0)
    return (np.clip(light, 0, 1) * 255 + 0.5).astype(np.uint8), (np.clip(alpha, 0, 1) * 255 + 0.5).astype(np.uint8)


light, alpha = draw()
header = struct.pack(">BBHHBBBBHIBBBBBBBBBBhI", 3, 2, SIZE, SIZE, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0, 32)
assert len(header) == 32
tiles = bytearray()
for y in range(0, SIZE, 4):
    for x in range(0, SIZE, 4):
        tiles += np.dstack((alpha, light))[y:y + 4, x:x + 4].tobytes()
pathlib.Path(__file__).with_name("ornament.bti").write_bytes(header + tiles)
if len(sys.argv) > 1:
    gold = (np.array([209, 197, 169])[None, None] * (light[..., None] / 255.0)).astype(np.uint8)
    picture = Image.fromarray(np.dstack((gold, alpha)), "RGBA").resize((768, 768), Image.BICUBIC)
    back = Image.new("RGBA", picture.size, (90, 110, 80, 255))
    back.alpha_composite(picture)
    back.convert("RGB").save(sys.argv[1])
