#!/usr/bin/env python3
"""Fail when an AGES asmdef references an assembly that comes from a Unity
package its package.json does not declare (directly, or through an AGES
package it depends on).  A reference is exempt when the asmdef is guarded by
defineConstraints, or lists the providing package in versionDefines (the
optional-integration pattern) and every C# file of that assembly that uses
the package's namespace sits under an #if of the define.  Usage: check_package_deps.py [Packages dir]"""
import glob, json, os, sys

# assembly name (prefix match on dotted segments) -> UPM packages that provide it
UNITY_ASM = {
    "Unity.Burst": ["com.unity.burst"],
    "Unity.Collections": ["com.unity.collections"],
    "Unity.Mathematics": ["com.unity.mathematics"],
    "Unity.InputSystem": ["com.unity.inputsystem"],
    "Unity.Netcode.Runtime": ["com.unity.netcode.gameobjects"],
    "Unity.Netcode.Components": ["com.unity.netcode.gameobjects"],
    "Unity.NetCode": ["com.unity.netcode"],
    "Unity.Entities": ["com.unity.entities"],
    "Unity.Transforms": ["com.unity.entities"],
    "Unity.Splines": ["com.unity.splines"],
    "Unity.Addressables": ["com.unity.addressables"],
    "Unity.ResourceManager": ["com.unity.addressables"],
    "Unity.RenderPipelines.Core": ["com.unity.render-pipelines.universal", "com.unity.render-pipelines.core"],
    "Unity.RenderPipelines.Universal": ["com.unity.render-pipelines.universal"],
    "Unity.RenderPipelines.HighDefinition": ["com.unity.render-pipelines.high-definition"],
    "Unity.TextMeshPro": ["com.unity.ugui"],
    "UnityEngine.UI": ["com.unity.ugui"],
    "UnityEngine.TestRunner": ["com.unity.test-framework"],
    "UnityEditor.TestRunner": ["com.unity.test-framework"],
    "Unity.Timeline": ["com.unity.timeline"],
    "Unity.VisualEffectGraph": ["com.unity.visualeffectgraph"],
}

# namespaces whose use must sit under #if <define> when the reference is optional
NS = {
    "Unity.InputSystem": ["UnityEngine.InputSystem", "UnityEngine.InputSystem.", "UnityEditor.InputSystem"],
    "Unity.Splines": ["UnityEngine.Splines", "UnityEditor.Splines"],
    "Unity.Addressables": ["UnityEngine.AddressableAssets", "UnityEditor.AddressableAssets"],
    "Unity.Addressables.Editor": ["UnityEditor.AddressableAssets"],
    "Unity.ResourceManager": ["UnityEngine.ResourceManagement"],
    "Unity.Netcode.Runtime": ["Unity.Netcode"],
    "Unity.NetCode": ["Unity.NetCode"],
    "Unity.Entities": ["Unity.Entities"],
    "Unity.Transforms": ["Unity.Transforms"],
}

def unguarded_files(asmdef_path, asm, defines):
    """C# files in the asmdef's folder (not nested asmdef folders) using asm's namespace without #if <define> first."""
    base = os.path.dirname(asmdef_path)
    bad = []
    for dp, dn, fn in os.walk(base):
        if dp != base and any(x.endswith(".asmdef") for x in os.listdir(dp)):
            dn[:] = []; continue
        for n in fn:
            if not n.endswith(".cs"):
                continue
            guard_seen = False
            for line in open(os.path.join(dp, n), encoding="utf-8-sig", errors="replace"):
                t = line.strip()
                if t.startswith("#if") and any(d in t for d in defines):
                    guard_seen = True
                if t.startswith("using ") and any(t[6:].startswith(ns) or t[13:].startswith(ns) for ns in NS.get(asm, [])):
                    if not guard_seen:
                        bad.append(os.path.relpath(os.path.join(dp, n), base)); break
    return bad

def provider(asm):
    parts = asm.split(".")
    for n in range(len(parts), 0, -1):
        k = ".".join(parts[:n])
        if k in UNITY_ASM:
            return UNITY_ASM[k]
    return None

def main(root):
    pkgs = {}
    ages_asm = {}
    for pj in glob.glob(os.path.join(root, "com.twest*", "package.json")):
        d = json.load(open(pj))
        pkgs[d["name"]] = (os.path.dirname(pj), d.get("dependencies", {}))
    for name, (dirp, _) in pkgs.items():
        for f in glob.glob(os.path.join(dirp, "**", "*.asmdef"), recursive=True):
            ages_asm[json.load(open(f))["name"]] = name

    def closure(name, seen=None):
        seen = seen if seen is not None else set()
        for dep in pkgs[name][1]:
            if dep not in seen:
                seen.add(dep)
                if dep in pkgs:
                    closure(dep, seen)
        return seen

    errors, unknown = [], set()
    for name, (dirp, deps) in sorted(pkgs.items()):
        have = closure(name)
        for f in glob.glob(os.path.join(dirp, "**", "*.asmdef"), recursive=True):
            rel = os.path.relpath(f, dirp)
            if "Samples~" in rel or "Tests" in rel.split(os.sep):
                continue  # samples/tests are not part of the package's compiled surface
            d = json.load(open(f))
            vdefs = {v["name"] for v in d.get("versionDefines", [])}
            guarded = bool(d.get("defineConstraints"))
            for r in d.get("references", []):
                if r in ages_asm or r.startswith("GUID:"):
                    continue
                prov = provider(r)
                if prov is None:
                    unknown.add(r); continue
                if guarded or any(p in have for p in prov):
                    continue
                if any(p in vdefs for p in prov) and r in NS:
                    defs = [v["define"] for v in d.get("versionDefines", []) if v["name"] in prov]
                    bad = unguarded_files(f, r, defs)
                    if bad:
                        errors.append(f"{name}: {rel} treats {r} as optional (versionDefines) but {bad[0]} uses it without #if {defs[0]}")
                    continue
                errors.append(f"{name}: {rel} references {r} (needs {prov[0]}) but package.json does not declare it")
    for u in sorted(unknown):
        print(f"warning: unmapped assembly reference {u}; add it to UNITY_ASM in check_package_deps.py")
    for e in errors:
        print("ERROR:", e)
    if errors:
        return 1
    print(f"package dependency check: {len(pkgs)} packages ok")
    return 0

if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Packages")))
