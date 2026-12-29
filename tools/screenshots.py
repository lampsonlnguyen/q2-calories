#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Turns build/check's pictures into the README's PNG files. Needs Pillow."""
import pathlib, sys
from PIL import Image

source, target = map(pathlib.Path, sys.argv[1:3])
for name in ("day", "kind", "name-quick", "name-corrected", "value", "history"):
    Image.open(source / f"{name}.ppm").save(target / f"{name}.png", optimize=True)
