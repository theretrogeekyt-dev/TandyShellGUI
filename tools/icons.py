#!/usr/bin/env python3
"""Turn src/icons.txt into C tables in the Tandy 4-color screen format.

Usage: icons.py icons.txt icons.h

Each icon becomes two tables, one for the gray dock and one for the desktop.
Two optional "credit" lines name the artist and the web address.
The see-through corners take the color of the place the icon sits on.
"""
import sys

WIDTH, HEIGHT = 48, 20
COLORS = {"#": 0, "b": 1, "g": 2, ".": 3}   # same order as the enum in desk.c
PLACES = {"dock": 2, "desk": 1}


def read_icons(path):
    icons, credit, rows = {}, [], None
    for number, line in enumerate(open(path), 1):
        line = line.rstrip("\n")
        if line.startswith("icon "):
            rows = icons.setdefault(line[5:].strip(), [])
        elif line.startswith("credit "):
            credit.append(line[7:].strip())
        elif line.startswith("|") and rows is not None:
            row = line.strip("|")
            if len(row) != WIDTH or set(row) - set(COLORS) - {" "}:
                sys.exit(f"{path}:{number}: need {WIDTH} pixels of '#bg. '")
            rows.append(row)
    for name, rows in icons.items():
        if len(rows) != HEIGHT:
            sys.exit(f"{path}: icon {name} has {len(rows)} rows, not {HEIGHT}")
    if credit and len(credit) != 2:
        sys.exit(f"{path}: give two credit lines, or none")
    return icons, credit


def pack(rows, background):
    words = []
    for row in rows:
        for x in range(0, WIDTH, 8):
            low = high = 0
            for char in row[x:x + 8]:
                color = COLORS.get(char, background)
                low = low << 1 | color & 1
                high = high << 1 | color >> 1
            words.append(high << 8 | low)
    return words


icons, credit = read_icons(sys.argv[1])
with open(sys.argv[2], "w") as out:
    out.write("/* Made by tools/icons.py from src/icons.txt. Do not edit. */\n")
    out.write(f"#define ICON_W {WIDTH}\n#define ICON_H {HEIGHT}\n")
    for number, line in enumerate(credit, 1):       # shown in the System window
        out.write(f'#define ICON_CREDIT{number} "{line}"\n')
    for name, rows in icons.items():
        for place, background in PLACES.items():
            if place == "desk" and name != "files":
                continue            # only Files is on the desktop so far
            body = ",".join(f"0x{w:04X}" for w in pack(rows, background))
            out.write(f"static const unsigned {name}_{place}[] = {{{body}}};\n")
