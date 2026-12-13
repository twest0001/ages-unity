#!/usr/bin/env python3
"""Generates the AGES Hub system catalog from every Packages/com.twest.ages*/package.json
(and com.twest.virtualgeometry): display name, one-line description, category, version and
AGES package dependencies. Output: Packages/com.twest.ages.editor/Editor/Hub/AgesCatalog.json.

  python3 -I scripts/gen_hub_catalog.py           write the catalog (and its .meta on first run)
  python3 -I scripts/gen_hub_catalog.py --check   exit 1 when the catalog is out of date

A package that is not in CATEGORY below fails the run: add it, so the Hub never lists a system
without a group. Run from anywhere; paths are relative to the repository root.
"""
import glob, json, os, re, sys, hashlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "Packages", "com.twest.ages.editor", "Editor", "Hub", "AgesCatalog.json")

CATEGORY = {
    "com.twest.ages": "Core",
    "com.twest.ages.editor": "Core",
    "com.twest.ages.physics": "Physics",
    "com.twest.ages.destruct": "Physics",
    "com.twest.ages.cloth": "Physics",
    "com.twest.ages.flesh": "Physics",
    "com.twest.ages.vehicles": "Physics",
    "com.twest.ages.anim": "Animation",
    "com.twest.ages.animgraph": "Animation",
    "com.twest.ages.motion": "Animation",
    "com.twest.ages.retarget": "Animation",
    "com.twest.ages.rigvm": "Animation",
    "com.twest.ages.physanim": "Animation",
    "com.twest.ages.ik": "Animation",
    "com.twest.ages.facerig": "Animation",
    "com.twest.ages.hair": "Animation",
    "com.twest.ages.custom": "Animation",
    "com.twest.ages.deform": "Rendering",
    "com.twest.ages.gi": "Rendering",
    "com.twest.ages.manylight": "Rendering",
    "com.twest.ages.materials": "Rendering",
    "com.twest.ages.post": "Rendering",
    "com.twest.ages.looks": "Rendering",
    "com.twest.ages.sdf": "Rendering",
    "com.twest.ages.shadows": "Rendering",
    "com.twest.ages.sky": "Rendering",
    "com.twest.ages.sslight": "Rendering",
    "com.twest.ages.texgraph": "Rendering",
    "com.twest.ages.vfx": "Rendering",
    "com.twest.ages.volume": "Rendering",
    "com.twest.ages.vt": "Rendering",
    "com.twest.virtualgeometry": "Rendering",
    "com.twest.ages.audiograph": "Audio",
    "com.twest.ages.audiomod": "Audio",
    "com.twest.ages.music": "Audio",
    "com.twest.ages.ability": "Gameplay",
    "com.twest.ages.camera": "Gameplay",
    "com.twest.ages.cine": "Gameplay",
    "com.twest.ages.crowd": "Gameplay",
    "com.twest.ages.charactersetup": "Gameplay",
    "com.twest.ages.vehiclesetup": "Gameplay",
    "com.twest.ages.dialog": "Gameplay",
    "com.twest.ages.envq": "Gameplay",
    "com.twest.ages.gplay": "Gameplay",
    "com.twest.ages.hsm": "Gameplay",
    "com.twest.ages.input": "Gameplay",
    "com.twest.ages.move": "Gameplay",
    "com.twest.ages.nav": "Gameplay",
    "com.twest.ages.smartobjects": "Gameplay",
    "com.twest.ages.uiflow": "Gameplay",
    "com.twest.ages.ephem": "World",
    "com.twest.ages.pcg": "World",
    "com.twest.ages.stream": "World",
    "com.twest.ages.terrain": "World",
    "com.twest.ages.water": "World",
    "com.twest.ages.wind": "World",
    "com.twest.ages.storm": "World",
    "com.twest.ages.netcode": "Netcode",
    "com.twest.ages.ability.netcode": "Netcode",
    "com.twest.ages.move.netcode": "Netcode",
    "com.twest.ages.replay": "Netcode",
    "com.twest.ages.geom": "Tools",
    "com.twest.ages.credits": "Tools",
    "com.twest.ages.assetfetch": "Tools",
    "com.twest.ages.sockets": "Tools",
    "com.twest.ages.props": "Tools",
    "com.twest.ages.neighborhood": "Tools",
    "com.twest.ages.clips": "Tools",
    "com.twest.ages.playtest": "Tools",
}

# Sentences that are legal boilerplate, not a description.
BOILER = re.compile(r"(Independently maintained fork|accepting the Unreal Engine EULA|EpicDerived|licensed only under|"
                    r"contains no Epic-derived|This binary contains|holds only AGES|no Unreal Engine code|^Experimental\.?$)", re.I)


def one_line(desc, name):
    sentences = re.split(r"(?<=[.])\s+(?=[A-Z])", desc.strip())
    keep = [s for s in sentences if not BOILER.search(s)]
    if not keep:
        keep = sentences
    text = keep[0]
    if len(text) < 25 and len(keep) > 1:
        text += " " + keep[1]
    text = text.rstrip(".")
    if len(text) > 150:
        cut = text.rfind(", ", 0, 150)
        text = text[: cut if cut > 60 else 150].rstrip(" ,;")
    return text


PUBLIC_DOCS = "https://github.com/twest0001/ages-unity/blob/main/Packages/"
SAMPLE_MENU = re.compile(r'\[MenuItem\("(Tools/AGES/[^"]*(?:Sample|Demo|Test Scene)[^"]*)"')


def plain(md):
    """Markdown to plain text for the Hub: no code ticks, bold, links or stray angle brackets."""
    md = re.sub(r"\[([^\]]+)\]\([^)]*\)", r"\1", md)
    md = re.sub(r"[`*]", "", md)
    md = md.replace("&gt;", ">").replace("&lt;", "<")
    return re.sub(r"\s+", " ", md).strip()


def quick_start(pkg_dir, fallback, system=""):
    """The numbered steps of the README's Quick start (at most three), else the description."""
    readme = os.path.join(pkg_dir, "README.md")
    if os.path.exists(readme):
        text = open(readme, encoding="utf-8").read()
        m = re.search(r"^##\s+(?:Quick start|Getting started)\s*\n(.*?)(?=^##\s|\Z)", text, re.S | re.M | re.I)
        if m:
            steps, cur = [], None
            for line in m.group(1).splitlines():
                n = re.match(r"\s*\d+\.\s+(.*)", line)
                if n:
                    cur = [n.group(1)]
                    steps.append(cur)
                elif cur is not None and line.strip() and line.startswith("   "):
                    cur.append(line.strip())
                elif line.strip() == "" and cur is not None:
                    cur = None
            if steps:
                out = " ".join(f"{i}. {plain(' '.join(s))}" for i, s in enumerate(steps[:3], 1))
                return out if len(out) <= 520 else out[:517].rstrip() + "..."
    return (fallback + ". " + menu_hint(pkg_dir, system)).strip()


def menu_hint(pkg_dir, system):
    """Where the system's entries are, from the menu paths in its code (docs/EDITOR-UX.md section 3)."""
    found = {"create": False, "component": False, "window": False}
    for dp, _, files in os.walk(pkg_dir):
        if "Samples~" in dp:
            continue
        for f in files:
            if not f.endswith(".cs"):
                continue
            text = open(os.path.join(dp, f), encoding="utf-8", errors="ignore").read()
            found["create"] |= f'menuName = "AGES/{system}/' in text
            found["component"] |= f'AddComponentMenu("AGES/{system}/' in text or f'"GameObject/AGES/{system}/' in text
            found["window"] |= f'"Window/AGES/{system}/' in text
    parts = []
    if found["component"]:
        parts.append(f"add its components from GameObject > AGES > {system} or Add Component > AGES > {system}")
    if found["create"]:
        parts.append(f"create its assets from Assets > Create > AGES > {system}")
    if found["window"]:
        parts.append(f"open its windows from Window > AGES > {system}")
    return ("To start, " + "; ".join(parts) + ".") if parts else ""


def sample_menu(pkg_dir, in_samples=False):
    """Menu path of a command that builds the package's sample scene, when it has one.
    in_samples looks inside the importable Samples~ folder instead of the package code."""
    for dp, _, files in os.walk(pkg_dir):
        if "Tests" in dp.split(os.sep) and "Editor" not in dp.split(os.sep):
            continue
        for f in sorted(files):
            if f.endswith(".cs") and ("Samples~" in dp) == in_samples:
                for line in open(os.path.join(dp, f), encoding="utf-8", errors="ignore"):
                    m = SAMPLE_MENU.search(line)
                    if m:
                        return m.group(1)
    return ""


def build():
    packages = []
    names = set()
    files = sorted(glob.glob(os.path.join(ROOT, "Packages", "com.twest.ages*", "package.json")) +
                   glob.glob(os.path.join(ROOT, "Packages", "com.twest.virtualgeometry", "package.json")))
    infos = [json.load(open(f, encoding="utf-8")) for f in files]
    for j in infos:
        names.add(j["name"])
    missing = [j["name"] for j in infos if j["name"] not in CATEGORY]
    if missing:
        sys.exit("gen_hub_catalog: add a category in scripts/gen_hub_catalog.py for: " + ", ".join(missing))
    stale = [n for n in CATEGORY if n not in names]
    if stale:
        sys.exit("gen_hub_catalog: category entry without a package: " + ", ".join(stale))
    for j in sorted(infos, key=lambda j: j["name"]):
        deps = sorted(d for d in j.get("dependencies", {}) if d in names)
        pkg_dir = os.path.join(ROOT, "Packages", j["name"])
        desc = one_line(j.get("description", ""), j["name"])
        docs = "Documentation~/index.md" if os.path.exists(os.path.join(pkg_dir, "Documentation~", "index.md")) else "README.md"
        packages.append({
            "name": j["name"],
            "displayName": j.get("displayName", j["name"]),
            "description": desc,
            "category": CATEGORY[j["name"]],
            "version": j["version"],
            "dependencies": deps,
            "gettingStarted": quick_start(pkg_dir, desc, re.sub(r"^AGES ", "", j.get("displayName", ""))),
            "docsPath": docs,
            "docsUrl": PUBLIC_DOCS + j["name"] + "/" + docs,
            "hasSamples": bool(j.get("samples")),
            "sampleMenu": sample_menu(pkg_dir, True) if j.get("samples") else sample_menu(pkg_dir),
        })
    return {"schema": 1, "packages": packages}


def meta_for(path):
    guid = hashlib.md5(("ages-hub-catalog:" + os.path.basename(path)).encode()).hexdigest()
    return ("fileFormatVersion: 2\nguid: %s\nTextScriptImporter:\n  externalObjects: {}\n  userData: \n"
            "  assetBundleName: \n  assetBundleVariant: \n" % guid)


def main():
    text = json.dumps(build(), indent=2, ensure_ascii=False) + "\n"
    if "--check" in sys.argv:
        cur = open(OUT, encoding="utf-8").read() if os.path.exists(OUT) else ""
        if cur != text:
            print("gen_hub_catalog: AgesCatalog.json is out of date; run: python3 -I scripts/gen_hub_catalog.py")
            return 1
        print("gen_hub_catalog: catalog is up to date")
        return 0
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    open(OUT, "w", encoding="utf-8").write(text)
    if not os.path.exists(OUT + ".meta"):
        open(OUT + ".meta", "w").write(meta_for(OUT))
    print("gen_hub_catalog: wrote %s (%d packages)" % (os.path.relpath(OUT, ROOT), text.count('"name"')))
    return 0


sys.exit(main())
