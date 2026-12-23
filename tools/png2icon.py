#!/usr/bin/env python3
"""Put a PNG into src/icons.local.txt if that exists, or else src/icons.txt.
Needs Pillow.

Usage: png2icon.py [--tile] NAME picture.png

NAME is an icon in that file, such as files. The picture is shrunk to fill
the icon, and see-through areas stay see-through. With --tile, it is made
smaller and centered on a white tile with rounded corners.
"""
import os
import re
import sys

from PIL import Image

WIDTH, HEIGHT = 48, 20
COLORS = {"#": (0, 0, 0), "b": (0, 170, 170), "g": (170, 170, 170),
          ".": (255, 255, 255)}
CORNERS = [5, 2, 1]             # see-through pixels at each end of a line
ART_W, ART_H = 32, 16           # picture size on a tile

args = sys.argv[1:]
tile = "--tile" in args
args = [a for a in args if a != "--tile"]
if len(args) != 2:
    sys.exit(__doc__)
name, picture = args


if tile:
    del COLORS["g"]             # shrinking would leave gray fringes on a shape


def nearest(pixel):
    return min(COLORS, key=lambda c: sum((a - b) ** 2
                                         for a, b in zip(COLORS[c], pixel)))


size = (ART_W, ART_H) if tile else (WIDTH, HEIGHT)
image = Image.open(picture).convert("RGBA").resize(size, Image.Resampling.BOX)
if tile:
    x, y = (WIDTH - ART_W) // 2, (HEIGHT - ART_H) // 2
    canvas = Image.new("RGBA", (WIDTH, HEIGHT), "white")
    canvas.alpha_composite(image, (x, y))
    image = canvas

rows = []
for y in range(HEIGHT):
    edge = min(y, HEIGHT - 1 - y)
    corner = CORNERS[edge] if tile and edge < len(CORNERS) else 0
    row = ""
    for x in range(WIDTH):
        *color, alpha = image.getpixel((x, y))
        clear = alpha < 128 or min(x, WIDTH - 1 - x) < corner
        row += " " if clear else nearest(color)
    rows.append(f"|{row}|\n")

folder = os.path.join(os.path.dirname(__file__), "..", "src")
path = os.path.join(folder, "icons.local.txt")
if not os.path.exists(path):
    path = os.path.join(folder, "icons.txt")
text = open(path).read()
text, found = re.subn(rf"(?m)^icon {re.escape(name)}\n(\|.*\n)+",
                      lambda m: f"icon {name}\n" + "".join(rows), text)
if not found:
    sys.exit(f"There is no icon called {name} in {path}")
open(path, "w").write(text)
