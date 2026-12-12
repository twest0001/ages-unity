#!/usr/bin/env python3
"""Fails when AGES editor code writes a default asset path at the Assets root.

Generated assets belong in Assets/AGES/<System>/ (shared) or next to their scene
(AgesPaths in com.twest.ages.editor). This looks for the patterns that put a file or a
fallback folder directly in "Assets": "Assets/<file>", "Assets/" + name, `? "Assets" :` and
"Assets" passed as a default folder. A line that must stay may end with `// assets-root-ok`.
"""
import re, sys, pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent / "Packages"
PATTERNS = [
    (re.compile(r'\$?"Assets/[^/"{}]*\.[A-Za-z]+"'), 'file directly in Assets/'),
    (re.compile(r'\$?"Assets/\{[^}/]*\}\.[A-Za-z]+"'), 'file directly in Assets/'),
    (re.compile(r'"Assets/"\s*\+'), 'Assets/ + name'),
    (re.compile(r'\?\s*"Assets"\s*:'), 'fallback folder "Assets"'),
    (re.compile(r'(SaveFilePanel|OpenFilePanel|SaveFolderPanel|OpenFolderPanel)\([^;]*"Assets"'), 'file panel default "Assets"'),
    (re.compile(r'(folder|dir|root)\s*=\s*"Assets"\s*;'), 'folder = "Assets"'),
]

def main() -> int:
    bad = []
    for f in ROOT.rglob("*.cs"):
        rel = f.relative_to(ROOT).as_posix()
        if "/Tests/" in rel or "Samples~" in rel or "/Runtime/" in rel:
            continue
        for n, line in enumerate(f.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            if "assets-root-ok" in line or line.strip().startswith("//"):
                continue
            for rx, what in PATTERNS:
                if rx.search(line):
                    bad.append(f"{rel}:{n}: {what}: {line.strip()[:120]}")
                    break
    for b in bad:
        print("AGES-FAIL asset-roots", b)
    print(("AGES-FAIL" if bad else "AGES-PASS") + f" asset-roots ({len(bad)} writes at the Assets root)")
    return 1 if bad else 0

if __name__ == "__main__":
    sys.exit(main())
