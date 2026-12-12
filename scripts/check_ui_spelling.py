#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""US spelling in user-facing text (docs/EDITOR-UX.md): tooltips, labels, hints and menu names in C# string literals.

    python3 -I scripts/check_ui_spelling.py          lists British spellings in string literals (exit 1 when any)
    python3 -I scripts/check_ui_spelling.py --fix    rewrites them

Only literals that contain a space are touched (a lone word can be a property or shader name), never the
part of an interpolated literal inside braces, and never lines that look up a property by name.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORDS = {
    "colour": "color", "colours": "colors", "coloured": "colored", "colouring": "coloring",
    "centre": "center", "centres": "centers", "centred": "centered",
    "behaviour": "behavior", "behaviours": "behaviors", "behavioural": "behavioral",
    "licence": "license", "licences": "licenses",
    "catalogue": "catalog", "catalogues": "catalogs",
    "grey": "gray", "metre": "meter", "metres": "meters",
    "customise": "customize", "customised": "customized", "analyse": "analyze", "analysed": "analyzed",
    "neighbour": "neighbor", "neighbours": "neighbors", "recognised": "recognized", "recognisable": "recognizable",
    "optimisation": "optimization", "initialise": "initialize", "initialised": "initialized",
    "organisational": "organizational", "serialise": "serialize", "normalise": "normalize", "normalised": "normalized",
    "visualise": "visualize", "synchronise": "synchronize", "synchronised": "synchronized",
}
WORD = re.compile(r"\b(" + "|".join(sorted(WORDS, key=len, reverse=True)) + r")\b", re.I)
LITERAL = re.compile(r'(\$?@?)"((?:[^"\\\n]|\\.)*)"')
SKIP_LINE = re.compile(r"FindProperty|nameof|PropertyToID|SetFloat|GetFloat|SetColor|SetVector|SetTexture|Shader\.Find|\.Q<|\.Q\(|name\s*=|Resources\.Load|LoadAssetAtPath|GetKeyword|SetKeyword|\[Shortcut|Shortcut\(|LogAssert|Regex|Contains\(|StringAssert|Assert\.|Expect\(|IndexOf\(|StartsWith\(|EndsWith\(")


def fix_case(m):
    w = m.group(0)
    new = WORDS[w.lower()]
    if w.isupper() and len(w) > 1:
        return new.upper()
    return new.capitalize() if w[0].isupper() else new


def fix_literal(m):
    prefix, body = m.group(1), m.group(2)
    if " " not in body:
        return m.group(0)
    if "$" in prefix:
        parts = re.split(r"(\{[^{}]*\})", body)
        body = "".join(p if p.startswith("{") else WORD.sub(fix_case, p) for p in parts)
    else:
        body = WORD.sub(fix_case, body)
    return f'{prefix}"{body}"'


def main():
    fix = "--fix" in sys.argv
    hits = 0
    for dp, _, files in os.walk(os.path.join(ROOT, "Packages")):
        if "third_party" in dp or "Tests" in dp.split(os.sep):
            continue
        for f in files:
            if not f.endswith(".cs"):
                continue
            path = os.path.join(dp, f)
            lines = open(path, encoding="utf8", errors="ignore").read().split("\n")
            changed = False
            for i, line in enumerate(lines):
                if line.lstrip().startswith("//") or SKIP_LINE.search(line):
                    continue
                new = LITERAL.sub(fix_literal, line)
                if new != line:
                    hits += 1
                    if fix:
                        lines[i] = new
                        changed = True
                    else:
                        print(f"{os.path.relpath(path, ROOT)}:{i + 1}: {line.strip()[:140]}")
            if changed:
                open(path, "w", encoding="utf8", newline="\n").write("\n".join(lines))
    print(("fixed " if fix else "") + f"{hits} lines with British spellings in UI strings")
    sys.exit(1 if hits and not fix else 0)


if __name__ == "__main__":
    main()
