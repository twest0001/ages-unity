#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""Checks the Unity menu paths of every AGES package (docs/EDITOR-UX.md section 3).

Rules:
  * Every menu path sits under a system submenu named like the Hub catalog (display name without "AGES "),
    or under Core / Editor Kit for the base packages:
      Window/AGES/<System>/<Window>, GameObject/AGES/<System>/<Item>, Assets/Create/AGES/<System>/<Asset>
      (CreateAssetMenu "AGES/<System>/..."), Add Component "AGES/<System>/...", Assets/AGES/<System>/...
  * Right-click (CONTEXT/<Type>/...) entries live in an "AGES" submenu: CONTEXT/<Type>/AGES/<Item>.
  * Tools/AGES/<System>/<Action> is for actions only; a window never appears under Tools, and an action
    (Create Sample, Validate, Cook, Bake, Generate, Convert, Import, Set Up) never appears under Window.
  * The few base entries Window/AGES/Hub, Window/AGES/About, Tools/AGES/Swap Now and friends are listed below.

    python3 -I scripts/check_menu_paths.py       prints violations and exits 1 when there are any
"""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CATALOG = os.path.join(ROOT, "Packages", "com.twest.ages.editor", "Editor", "Hub", "AgesCatalog.json")
SYSTEMS = {"Core", "Editor Kit"}
for p in json.load(open(CATALOG, encoding="utf8"))["packages"]:
    SYSTEMS.add(re.sub(r"^AGES ", "", p["displayName"]))
TOP_LEVEL = {"Window/AGES/Hub", "Window/AGES/About", "Tools/AGES/Swap Now", "Tools/AGES/Use Vulkan on Linux",
             "Tools/AGES/Configure Native Plugins", "Tools/AGES/Check Binding Layout"}
ACTION_WORDS = re.compile(r"\b(Create Sample|Sample Scene|Validate|Cook|Bake|Generate|Convert|Import|Set Up|Build|Fit|Add )\b")
PATTERNS = [
    re.compile(r'\[MenuItem\("([^"]+)"'),
    re.compile(r'AddComponentMenu\("([^"]+)"'),
    re.compile(r'CreateAssetMenu\([^)]*?menuName\s*=\s*"([^"]+)"'),
]


def check(path, line_no, menu, problems):
    where = f"{os.path.relpath(path, ROOT)}:{line_no}"
    parts = menu.split("/")
    if menu.startswith("CONTEXT/"):
        if len(parts) < 4 or parts[2] != "AGES":
            problems.append(f"{where}: context entry '{menu}' belongs under CONTEXT/<Type>/AGES/")
        return
    if menu.startswith("AGES/"):
        kind, rest = "create/component", parts[1:]
    elif parts[0] in ("Window", "Tools", "GameObject", "Assets") and len(parts) > 1 and parts[1] == "AGES":
        kind, rest = parts[0], parts[2:]
    elif menu.startswith("Assets/Create/AGES/"):
        kind, rest = "create/component", parts[3:]
    else:
        return
    if menu in TOP_LEVEL:
        return
    if len(rest) < 2 or rest[0] not in SYSTEMS:
        problems.append(f"{where}: '{menu}' is not under a system submenu named like the Hub ({rest[0] if rest else '?'})")
        return
    item = "/".join(rest[1:])
    if kind == "Window" and ACTION_WORDS.search(item):
        problems.append(f"{where}: '{menu}' is an action; actions go under Tools/AGES/<System>/")


def main():
    problems = []
    for pkg in sorted(os.listdir(os.path.join(ROOT, "Packages"))):
        for dp, _, files in os.walk(os.path.join(ROOT, "Packages", pkg)):
            for f in files:
                if not f.endswith(".cs"):
                    continue
                path = os.path.join(dp, f)
                for n, line in enumerate(open(path, encoding="utf8", errors="ignore"), 1):
                    if line.lstrip().startswith("//"):
                        continue
                    for pat in PATTERNS:
                        for m in pat.finditer(line):
                            check(path, n, m.group(1), problems)
    for p in problems:
        print(p)
    print(("AGES-FAIL" if problems else "AGES-PASS") + f" menu paths ({len(problems)} problems)")
    sys.exit(1 if problems else 0)


if __name__ == "__main__":
    main()
