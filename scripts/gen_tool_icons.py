#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""Draws the 32 px editor icons of the interaction socket, prop tagger and neighborhood packages.

    python3 -I scripts/gen_tool_icons.py            writes every icon (and a .meta beside a new one)
    python3 -I scripts/gen_tool_icons.py --check    fails when an icon is missing

One accent colour per package and a simple glyph per type, drawn at 256 px and reduced, like gen_editor_icons.py.
"""
import os, sys, uuid
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = 256


def hexc(h):
    h = h.lstrip("#")
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), 255)


def socket(d, fill, line):
    d.ellipse((40, 40, 216, 216), fill=fill, outline=line, width=14)
    d.ellipse((96, 96, 160, 160), fill=line)
    d.line([(128, 128), (230, 128)], fill=line, width=14)


def tag(d, fill, line):
    d.polygon([(30, 128), (110, 30), (226, 30), (226, 226), (110, 226)], fill=fill, outline=line)
    d.line([(30, 128), (110, 30), (226, 30), (226, 226), (110, 226), (30, 128)], fill=line, width=14)
    d.ellipse((120, 108, 160, 148), fill=line)


def wind(d, fill, line):
    for y, x1 in ((80, 200), (128, 226), (176, 180)):
        d.line([(30, y), (x1, y)], fill=line, width=22)
        d.arc((x1 - 40, y - 40, x1 + 20, y + 20), 270, 90, fill=fill, width=18)


def breakable(d, fill, line):
    d.rectangle((30, 60, 226, 196), fill=fill, outline=line, width=14)
    d.line([(150, 60), (120, 120), (170, 150), (130, 196)], fill=line, width=16)


def names(d, fill, line):
    d.rounded_rectangle((24, 40, 232, 216), radius=28, fill=fill, outline=line, width=14)
    for y in (90, 128, 166):
        d.line([(60, y), (196, y)], fill=line, width=14)


def kit(d, fill, line):
    d.polygon([(128, 24), (240, 120), (16, 120)], fill=line)
    d.rectangle((40, 120, 216, 232), fill=fill, outline=line, width=14)
    d.rectangle((108, 160, 148, 232), fill=line)


def lot(d, fill, line):
    d.rectangle((24, 24, 232, 232), fill=fill, outline=line, width=14)
    d.polygon([(128, 60), (190, 112), (66, 112)], fill=line)
    d.rectangle((84, 112, 172, 190), fill=line)


def street(d, fill, line):
    d.rectangle((24, 100, 232, 156), fill=line)
    d.line([(24, 128), (232, 128)], fill=fill, width=10)
    d.rectangle((40, 30, 100, 90), fill=fill, outline=line, width=8)
    d.rectangle((156, 166, 216, 226), fill=fill, outline=line, width=8)


ICONS = {
    "com.twest.ages.sockets": ("#e0a030", "#6b4a0a", {"InteractionSocket": socket}),
    "com.twest.ages.props": ("#3aa6c9", "#0d4a5f", {"PropTag": tag, "PropWindLift": wind, "PropBreakable": breakable, "PropNameList": names}),
    "com.twest.ages.neighborhood": ("#79b45a", "#2f5a1c", {"HouseKit": kit, "HouseAuthoring": kit, "Lot": lot, "NeighborhoodGenerator": street}),
}



def meta_from(template_path, guid):
    text = open(template_path, encoding="utf-8").read().splitlines()
    text[1] = "guid: " + guid
    return "\n".join(text) + "\n"


def main(check):
    template = os.path.join(ROOT, "Packages", "com.twest.ages.wind", "Editor", "Icons", "AgesWindWorld.png.meta")
    missing = 0
    for pkg, (fill, line, items) in ICONS.items():
        folder = os.path.join(ROOT, "Packages", pkg, "Editor", "Icons")
        for name, draw in items.items():
            path = os.path.join(folder, name + ".png")
            if check:
                if not os.path.exists(path): print("missing", path); missing += 1
                continue
            os.makedirs(folder, exist_ok=True)
            img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
            draw(ImageDraw.Draw(img), hexc(fill), hexc(line))
            img.resize((32, 32), Image.LANCZOS).save(path)
            if not os.path.exists(path + ".meta"):
                open(path + ".meta", "w", encoding="utf-8").write(meta_from(template, uuid.uuid4().hex))
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main("--check" in sys.argv))
