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
    "com.twest.ages.facerig": "Animation",
    "com.twest.ages.hair": "Animation",
    "com.twest.ages.custom": "Animation",
    "com.twest.ages.deform": "Rendering",
    "com.twest.ages.gi": "Rendering",
    "com.twest.ages.manylight": "Rendering",
    "com.twest.ages.materials": "Rendering",
    "com.twest.ages.post": "Rendering",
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
    "com.twest.ages.netcode": "Netcode",
    "com.twest.ages.ability.netcode": "Netcode",
    "com.twest.ages.move.netcode": "Netcode",
    "com.twest.ages.replay": "Netcode",
    "com.twest.ages.geom": "Tools",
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
        packages.append({
            "name": j["name"],
            "displayName": j.get("displayName", j["name"]),
            "description": one_line(j.get("description", ""), j["name"]),
            "category": CATEGORY[j["name"]],
            "version": j["version"],
            "dependencies": deps,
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
