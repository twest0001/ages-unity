#!/usr/bin/env python3
"""Bring every Packages/com.twest.* package to the release legal baseline (idempotent).

For each package: README.md carries the fork disclosure and warranty disclaimer, LICENSE.md
carries the MIT text for AGES's own code plus the Unreal Engine technology notice, and a
copy of LICENSE-UnrealEngine-EULA.md ships wherever derived code or native libraries do.
New files get a .meta with a stable guid. Run: python3 -I scripts/sync_package_legal.py
Run it again after merging a new package; scripts/release_check.sh verifies the result.
"""
import hashlib
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PKGS = ROOT / "Packages"
EULA = "LICENSE-UnrealEngine-EULA.md"
MARK = "<!-- ages-legal-notice -->"
DISCLOSURE = "Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games."
NO_EULA_OK = {"com.twest.ages.editor", "com.twest.virtualgeometry", "com.twest.ages.sockets", "com.twest.ages.props", "com.twest.ages.neighborhood", "com.twest.ages.credits", "com.twest.ages.assetfetch"}  # no derived code, no Epic-derived binaries

DISCLAIMER = (
    "**No representations or warranties.** The Unreal Engine technology in this package is provided \"as is\" and use is at "
    "your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, "
    "warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including "
    "merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. "
    "If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal "
    "Engine technology (EULA section 4)."
)

MIT = """MIT License

Copyright (c) 2026 Tanner West

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
"""


def needs_eula(pkg: Path) -> bool:
    if pkg.name not in NO_EULA_OK:
        return True
    if any(p.is_dir() for p in pkg.rglob("EpicDerived")) or any(p.is_dir() for p in pkg.rglob("epic")):
        return True
    plug = pkg / "Plugins"
    return plug.is_dir() and any(f.suffix in (".so", ".dll", ".dylib") for f in plug.rglob("*"))


def meta_for(path: Path):
    meta = Path(str(path) + ".meta")
    if meta.exists():
        return
    guid = hashlib.md5(("ages-release:" + path.relative_to(ROOT).as_posix()).encode()).hexdigest()
    meta.write_text("fileFormatVersion: 2\nguid: %s\nTextScriptImporter:\n  externalObjects: {}\n  userData: \n"
                    "  assetBundleName: \n  assetBundleVariant: \n" % guid, encoding="utf-8")


def readme_block(eula: bool) -> str:
    lines = ["> **" + DISCLOSURE + "** Experimental release 0.1.0-experimental."]
    if eula:
        lines.append("> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only "
                     "(`" + EULA + "`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the "
                     "EULA-licensed parts is subject to the EULA, including Epic's royalty terms.")
    else:
        lines.append("> This package contains only AGES's own code, MIT (`LICENSE.md`); it contains no code derived from Unreal Engine.")
    lines.append("> " + DISCLAIMER)
    return MARK + "\n" + "\n".join(lines) + "\n"


def sync_readme(pkg: Path, eula: bool):
    p = pkg / "README.md"
    if not p.exists():
        title = pkg.name
        pj = pkg / "package.json"
        m = re.search(r'"displayName"\s*:\s*"([^"]+)"', pj.read_text(encoding="utf-8")) if pj.exists() else None
        title = m.group(1) if m else title
        p.write_text("# %s (`%s`)\n\nSee `package.json` and `docs/STATUS.md` in the repository for what this package does.\n" % (title, pkg.name),
                     encoding="utf-8")
    s = p.read_text(encoding="utf-8")
    if MARK in s:  # replace the previous block
        s = re.sub(re.escape(MARK) + r"\n(?:> .*\n?)+", "", s, count=1)
    # drop the earlier draft banner
    s = re.sub(r"^> \*\*Independently maintained fork of Unreal Engine systems\..*\n(?:> .*\n)*\n?", "", s, count=1, flags=re.M)
    lines = s.split("\n")
    i = next((k for k, l in enumerate(lines) if l.startswith("# ")), -1)
    block = readme_block(eula).rstrip("\n").split("\n")
    lines[i + 1:i + 1] = [""] + block
    out = "\n".join(lines)
    out = re.sub(r"\n{3,}", "\n\n", out)
    p.write_text(out, encoding="utf-8")
    meta_for(p)


def sync_docs(pkg: Path):
    """User-facing documentation carries the disclosure too (EULA section 7)."""
    for p in (pkg / "Documentation~").glob("*.md") if (pkg / "Documentation~").is_dir() else []:
        s = p.read_text(encoding="utf-8")
        line = "> **" + DISCLOSURE + "**\n"
        if MARK in s:
            s = re.sub(re.escape(MARK) + r"\n> .*\n", "", s, count=1)
        if p.name != "index.md":
            p.write_text(s, encoding="utf-8")
            continue
        lines = s.split("\n")
        i = next((k for k, l in enumerate(lines) if l.startswith("# ")), -1)
        lines[i + 1:i + 1] = ["", MARK, line.rstrip("\n")]
        p.write_text(re.sub(r"\n{3,}", "\n\n", "\n".join(lines)), encoding="utf-8")


def sync_license(pkg: Path, eula: bool):
    p = pkg / "LICENSE.md"
    s = p.read_text(encoding="utf-8") if p.exists() else MIT
    if MARK in s:
        s = s[:s.index(MARK)].rstrip("\n") + "\n"
    if "Permission is hereby granted" not in s:
        s = s.rstrip("\n") + "\n\n---\n\n" + MIT
    sec = [MARK, "", "## Unreal Engine technology", ""]
    sec.append(DISCLOSURE)
    if eula:
        sec.append("")
        sec.append("Code in `EpicDerived/` and `epic/` folders and the native libraries built from it are Licensed Technology and may be "
                   "used only under the Unreal Engine EULA (`" + EULA + "`, shipped in this package). They are not covered by the MIT "
                   "licence above. Recipients receive them subject to the EULA.")
    else:
        sec.append("")
        sec.append("This package contains no code derived from Unreal Engine. Packages that do ship `" + EULA + "`.")
    sec += ["", DISCLAIMER, ""]
    p.write_text(s.rstrip("\n") + "\n\n" + "\n".join(sec), encoding="utf-8")
    meta_for(p)


def main():
    src = ROOT / EULA
    changed = 0
    for pkg in sorted(PKGS.glob("com.twest.*")):
        if not pkg.is_dir():
            continue
        eula = needs_eula(pkg)
        if eula:
            dst = pkg / EULA
            if not dst.exists() or dst.read_bytes() != src.read_bytes():
                dst.write_bytes(src.read_bytes())
                changed += 1
            meta_for(dst)
        sync_readme(pkg, eula)
        sync_license(pkg, eula)
        sync_docs(pkg)
    print("sync_package_legal: ok (%d EULA copies written)" % changed)
    return 0


if __name__ == "__main__":
    sys.exit(main())
