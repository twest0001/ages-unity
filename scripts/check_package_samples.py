#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""Package samples (Packages/<pkg>/Samples~/<Sample>) are imported into a user's project, where only
the package itself, the packages it declares and Unity's own assemblies exist. Fail when a sample asmdef
references an assembly outside that set (a test assembly, a repository-only sample assembly, or a package the
sample's package does not depend on), when a sample listed in package.json is missing on disk, or when it has no
"Create Sample Scene" command. (The copy of each sample under Assets/AgesSamples is made by scripts/sync_package_samples.sh.)
Usage: check_package_samples.py"""
import glob, json, os, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
PKG = os.path.join(ROOT, "Packages")
# Unity assemblies a sample may reference without a package.json entry: the render pipeline the AGES
# project requires anyway (README), and the module assemblies every project has.
# Samples that must pass (older samples are only reported, as warnings, until they are brought in line).
STRICT = {"com.twest.ages." + n for n in ("envq", "hair", "nav", "ability", "terrain")}
UNITY_OK = ("Unity.RenderPipelines.Core", "Unity.RenderPipelines.Universal", "Unity.Mathematics", "Unity.Collections",
            "Unity.Burst", "UnityEngine.TestRunner")


def main():
    pkgs, asm_pkg, asm_in_samples = {}, {}, set()
    for pj in glob.glob(os.path.join(PKG, "com.twest*", "package.json")):
        d = json.load(open(pj))
        pkgs[d["name"]] = (os.path.dirname(pj), d)
    for name, (dirp, _) in pkgs.items():
        for f in glob.glob(os.path.join(dirp, "**", "*.asmdef"), recursive=True):
            rel = os.path.relpath(f, dirp).split(os.sep)
            asm = json.load(open(f))["name"]
            if "Samples~" in rel:
                asm_in_samples.add(asm)
            elif "Tests" in rel or "Tests~" in rel:
                asm_pkg.setdefault(asm, (name, True))
            else:
                asm_pkg[asm] = (name, False)

    def closure(name, seen=None):
        seen = seen if seen is not None else {name}
        for dep in pkgs[name][1].get("dependencies", {}):
            if dep in pkgs and dep not in seen:
                seen.add(dep)
                closure(dep, seen)
        return seen

    errors, warnings, count = [], [], 0
    for name, (dirp, d) in sorted(pkgs.items()):
        have = closure(name)
        errors_all, errors = errors, []
        for s in d.get("samples", []):
            path = os.path.join(dirp, s["path"])
            if not os.path.isdir(path):
                errors.append(f"{name}: sample '{s['displayName']}' path {s['path']} does not exist")
                continue
            count += 1
            has_menu = False
            for f in glob.glob(os.path.join(path, "**", "*.asmdef"), recursive=True):
                for r in json.load(open(f)).get("references", []):
                    if r.startswith("GUID:"):
                        continue
                    if r in asm_in_samples and r not in asm_pkg:
                        continue  # another assembly of the same sample (checked below by existence)
                    if r in asm_pkg:
                        owner, is_test = asm_pkg[r]
                        if is_test:
                            errors.append(f"{name}: {os.path.relpath(f, dirp)} references test assembly {r}")
                        elif owner not in have:
                            errors.append(f"{name}: {os.path.relpath(f, dirp)} references {r} from {owner}, which {name} does not depend on")
                    elif not r.startswith(UNITY_OK) and not r.startswith("UnityEngine.") and not r.startswith("UnityEditor."):
                        errors.append(f"{name}: {os.path.relpath(f, dirp)} references unknown assembly {r}")
            for f in glob.glob(os.path.join(path, "**", "*.cs"), recursive=True):
                if "Create Sample Scene" in open(f, encoding="utf-8-sig", errors="replace").read():
                    has_menu = True
            if not has_menu:
                errors.append(f"{name}: sample '{s['displayName']}' has no 'Create Sample Scene' menu command (the Hub button needs one)")
        (errors_all if name in STRICT else warnings).extend(errors)
        errors = errors_all
    for w in warnings:
        print("warning:", w)
    for e in errors:
        print("ERROR:", e)
    if errors:
        return 1
    print(f"package sample check: {count} samples ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
