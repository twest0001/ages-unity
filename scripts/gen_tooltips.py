#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""Adds [Tooltip] to serialized fields that have an XML doc summary but no tooltip (docs/EDITOR-UX.md).

The tooltip text is the field's own `/// <summary>`, flattened to one line. Only fields of MonoBehaviour,
ScriptableObject and [Serializable] types in runtime code are touched, so the Inspector shows the docs on hover.

    python3 -I scripts/gen_tooltips.py             rewrite the sources
    python3 -I scripts/gen_tooltips.py --check     list serialized fields that still lack a tooltip (exit 1 when any have docs)
    python3 -I scripts/gen_tooltips.py --list      print every serialized field that still has no tooltip and no doc to take one from
    python3 -I scripts/gen_tooltips.py --report    count fields with and without docs per package
"""
import collections
import html
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TYPE_RE = re.compile(r'^\s*(?:public |internal |private |protected |sealed |abstract |partial |static |unsafe |readonly |ref )*'
                     r'(class|struct)\s+(\w+)(?:<[^>]*>)?\s*(?::\s*([^\n{]+))?')
FIELD_RE = re.compile(r'^(\s*)(public\s+|\[SerializeField\]\s*|\[SerializeReference\]\s*|\[field:\s*SerializeField\]\s*|private\s+|internal\s+|protected\s+)+'
                      r'(?!const\b|static\b|readonly\b|event\b|class\b|struct\b|enum\b|interface\b|delegate\b|abstract\b|override\b|virtual\b|unsafe\b|extern\b|new\b)'
                      r'[\w<>\[\],.?\s]+?\s+(\w+)(\s*,\s*\w+)*\s*(=[^;{]*)?;')
SERIALIZABLE_BASES = ("MonoBehaviour", "ScriptableObject", "StateMachineBehaviour")


def flatten(lines):
    text = " ".join(l.strip()[3:].strip() for l in lines)
    m = re.search(r"<summary>(.*?)</summary>", text)
    if not m:
        return None
    s = m.group(1)
    s = re.sub(r'<see\s+(?:cref|langword)="([^"]+)"\s*/>', lambda x: x.group(1).split(".")[-1].split(":")[-1], s)
    s = re.sub(r"<paramref name=\"([^\"]+)\"\s*/>", r"\1", s)
    s = re.sub(r"</?[a-zA-Z][^>]*>", "", s)
    s = html.unescape(re.sub(r"\s+", " ", s)).strip()
    if len(s) > 220:
        cut = s.rfind(". ", 0, 220)
        s = s[:cut + 1] if cut > 40 else s[:217].rstrip() + "..."
    return s or None


def comment_text(line, pending):
    """A plain // comment on the line or right above the field, as the fallback tooltip."""
    m = re.search(r";\s*//\s*(.+)$", line)
    text = m.group(1).strip() if m else " ".join(pending).strip()
    if not text or text.lower().startswith(("todo", "fixme", "ages-", "---", "====")) or len(text) < 6:
        return None
    return text if len(text) <= 220 else text[:217].rstrip() + "..."


def usable(text):
    """Skips constant-name placeholders such as AGES_AG_TYPE_*; they say nothing to a user."""
    return bool(text) and not re.fullmatch(r"[A-Z0-9_*\s,]+", text) and " " in text.strip()


def process(path, write):
    src = open(path, encoding="utf8").read()
    lines = src.split("\n")
    out, added, missing = [], 0, []
    stack = []  # (name, depth, serialized)
    depth = 0
    doc, attrs = [], []
    pending_comment = []
    tip_open = False  # a [Tooltip(...)] that spans several lines is being read
    for line in lines:
        stripped = line.strip()
        if stripped.startswith(("[Tooltip(", "[UnityEngine.Tooltip(")) and not stripped.endswith("]"):
            tip_open = True
        if tip_open:
            out.append(line)
            depth += line.count("{") - line.count("}")
            if stripped.endswith("]"):
                tip_open = False
                attrs.append("[Tooltip(multi-line)]")
            continue
        if stripped.startswith("//") and not stripped.startswith("///"):
            pending_comment.append(stripped.lstrip("/").strip())
            out.append(line)
            continue
        if stripped.startswith("///"):
            doc.append(line)
            out.append(line)
            continue
        if stripped.startswith("[") and stripped.endswith("]") and "(" not in stripped.split("]")[0].split("[")[-1][:0]:
            attrs.append(stripped)
            out.append(line)
            depth += line.count("{") - line.count("}")
            continue
        tm = TYPE_RE.match(line)
        if tm and not stripped.startswith("//"):
            bases = tm.group(3) or ""
            is_ser = any(b in bases for b in SERIALIZABLE_BASES) or any("Serializable" in a for a in attrs)
            stack.append([tm.group(2), depth, is_ser])
        fm = FIELD_RE.match(line)
        in_ser = bool(stack) and stack[-1][2] and depth == stack[-1][1] + 1
        if fm and in_ser and "(" not in line.split("=")[0] and "=>" not in line:
            blocked = any(re.search(r"HideInInspector|NonSerialized|Tooltip|Obsolete|ReadOnly", a) for a in attrs) or \
                      "NonSerialized" in line or "HideInInspector" in line or "Tooltip" in line
            is_private = re.match(r"\s*private\s", line) or not re.search(r"\bpublic\b|SerializeField|SerializeReference", line)
            serialized_private = "SerializeField" in line or "SerializeReference" in line or any("SerializeField" in a or "SerializeReference" in a for a in attrs)
            if not blocked and (not is_private or serialized_private):
                text = flatten(doc) if doc else None
                if not text:
                    text = comment_text(line, pending_comment)
                if usable(text):
                    text = text.replace("\\", "\\\\").replace('"', '\\"')
                    out.append(f'{fm.group(1)}[Tooltip("{text}")]')
                    added += 1
                else:
                    missing.append(line.strip())
        out.append(line)
        depth += line.count("{") - line.count("}")
        while stack and depth <= stack[-1][1] and "{" not in line and False:
            stack.pop()
        while stack and depth <= stack[-1][1] and "}" in line:
            stack.pop()
        if not stripped.startswith("//"):
            doc, attrs = ([], []) if stripped else (doc, attrs)
            pending_comment = [] if stripped or not pending_comment else pending_comment
            if stripped:
                pending_comment = []
    if write and added and "using UnityEngine;" not in src:
        out = [l.replace('[Tooltip("', '[UnityEngine.Tooltip("') if l.lstrip().startswith('[Tooltip("') else l for l in out]
    if write and added:
        open(path, "w", encoding="utf8", newline="\n").write("\n".join(out))
    return added, missing


def main():
    write = not {"--check", "--report", "--list"} & set(sys.argv)
    total_added = 0
    per = collections.Counter()
    miss = collections.Counter()
    for pkg in sorted(os.listdir(os.path.join(ROOT, "Packages"))):
        for dp, dn, fn in os.walk(os.path.join(ROOT, "Packages", pkg)):
            parts = dp.split(os.sep)
            if "Editor" in parts or "Tests" in parts or any("~" in p for p in parts):
                continue
            for f in fn:
                if f.endswith(".cs"):
                    a, m = process(os.path.join(dp, f), write)
                    if "--list" in sys.argv:
                        for decl in m:
                            print(f"{os.path.relpath(os.path.join(dp, f), ROOT)}: {decl}")
                    per[pkg] += a
                    miss[pkg] += len(m)
                    total_added += a
                    if "--check" in sys.argv and a:
                        print(f"{os.path.join(dp, f)}: {a} fields with docs but no tooltip")
    if {"--report", "--check", "--list"} & set(sys.argv):
        print(f"with docs: {total_added}, without docs: {sum(miss.values())}")
        if "--report" in sys.argv:
            for k in sorted(per):
                print(f"{k}: docs {per[k]}, no docs {miss[k]}")
    else:
        print(f"added {total_added} tooltips")
    if "--check" in sys.argv and total_added:
        sys.exit(1)


if __name__ == "__main__":
    main()
