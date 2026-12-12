#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""Draws the 32 px editor icons of the clips and playtest packages.

    python3 -I scripts/gen_capture_icons.py            writes every icon (and a .meta beside a new one)
    python3 -I scripts/gen_capture_icons.py --check    fails when an icon is missing
"""
import os, sys, uuid
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = 256


def hexc(h):
    h = h.lstrip("#")
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), 255)


def recorder(d, fill, line):
    d.rounded_rectangle((20, 56, 236, 200), radius=28, fill=fill, outline=line, width=14)
    d.ellipse((92, 88, 164, 160), fill=hexc("#e5483c"), outline=line, width=10)
    d.ellipse((176, 70, 206, 100), fill=line)


def replay_camera(d, fill, line):
    d.rounded_rectangle((20, 70, 176, 190), radius=24, fill=fill, outline=line, width=14)
    d.polygon([(176, 110), (236, 70), (236, 190), (176, 150)], fill=line)
    d.arc((56, 90, 136, 170), 40, 330, fill=line, width=14)
    d.polygon([(132, 84), (150, 112), (116, 112)], fill=line)


def playtest(d, fill, line):
    d.rounded_rectangle((24, 36, 232, 176), radius=30, fill=fill, outline=line, width=14)
    d.polygon([(70, 176), (70, 230), (122, 176)], fill=fill, outline=line)
    for i, h in enumerate((40, 76, 52, 100)):
        d.rectangle((58 + i * 40, 150 - h, 86 + i * 40, 150), fill=line)


ICONS = {
    "com.twest.ages.clips": ("#e0674a", "#6b2412", {"ClipRecorder": recorder, "ReplayCamera": replay_camera}),
    "com.twest.ages.playtest": ("#8d6fd6", "#32215f", {"PlaytestKit": playtest}),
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
                if not os.path.exists(path):
                    print("missing", path); missing += 1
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
