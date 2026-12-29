#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Draws assets/icon.png, icon-40.png and pane.png: a flame with a ruler's mark. Needs Pillow."""
import pathlib
from PIL import Image, ImageDraw

S = 16
OUT = pathlib.Path(__file__).resolve().parent.parent / "assets"


def bezier(points, steps=40):
    (ax, ay), (bx, by), (cx, cy), (dx, dy) = points
    for i in range(steps):
        t = i / steps
        u = 1 - t
        yield (u**3 * ax + 3 * u * u * t * bx + 3 * u * t * t * cx + t**3 * dx,
               u**3 * ay + 3 * u * u * t * by + 3 * u * t * t * cy + t**3 * dy)


# In a square of 100
FLAME = [((52, 6), (58, 26), (84, 38), (84, 63)), ((84, 63), (84, 83), (69, 95), (50, 95)),
         ((50, 95), (31, 95), (16, 83), (16, 63)), ((16, 63), (16, 50), (23, 41), (31, 33)),
         ((31, 33), (32, 42), (35, 47), (41, 49)), ((41, 49), (38, 32), (42, 17), (52, 6))]
HOLE = [((51, 54), (54, 63), (65, 67), (65, 77)), ((65, 77), (65, 86), (58, 90), (50, 90)),
        ((50, 90), (42, 90), (35, 86), (35, 77)), ((35, 77), (35, 67), (47, 65), (51, 54))]


def picture(size, pane):
    big = size * S
    image = Image.new("RGBA", (big, big), (255, 255, 255, 0))
    draw = ImageDraw.Draw(image)
    if not pane:
        draw.rounded_rectangle((0, 0, big - 1, big - 1), big * .22, fill=(236, 98, 48, 255))
    fit = big * (.94 if pane else .72)
    def shape(curves):
        return [((big - fit) / 2 + x * fit / 100, (big - fit) / 2 + y * fit / 100) for c in curves for x, y in bezier(c)]
    draw.polygon(shape(FLAME), fill=(255, 255, 255, 255))
    draw.polygon(shape(HOLE), fill=(255, 255, 255, 0) if pane else (236, 98, 48, 255))
    return image.resize((size, size), Image.Resampling.BOX)


for name, size, pane in (("icon.png", 52, False), ("icon-40.png", 40, False), ("pane.png", 96, True)):
    picture(size, pane).save(OUT / name)
