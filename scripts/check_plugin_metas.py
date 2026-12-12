#!/usr/bin/env python3
"""Checks (and with --fix repairs) the .meta import settings of the packaged native libraries.

Every library under Packages/*/Plugins/{Linux,Windows}/x86_64 must ship a PluginImporter meta that
enables only its own platform. Packages installed from git live in Library/PackageCache, which Unity
cannot write, so a bare "guid only" meta would leave the Hub's Project setup warning forever.
Only the loader and the Unity audio plugin shim load in the Editor.
"""
import glob, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIX = "--fix" in sys.argv


def editor_library(name):
    base = os.path.splitext(name)[0]
    return base.endswith("ages_loader") or "AudioPluginAgesGraph" in base


def expected(path):
    windows = path.endswith(".dll")
    editor = editor_library(os.path.basename(path))
    out = ["fileFormatVersion: 2", "guid: {guid}", "PluginImporter:", "  externalObjects: {}", "  serializedVersion: 3",
           "  iconMap: {}", "  executionOrder: {}", "  defineConstraints: []", "  isPreloaded: 0", "  isOverridable: 1",
           "  isExplicitlyReferenced: 0", "  validateReferences: 1", "  platformData:"]
    if not windows:
        out += ["    Android:", "      enabled: 0", "      settings:", "        Is16KbAligned: false"]
    out += ["    Any:", "      enabled: 0", "      settings: {}", "    Editor:", "      enabled: %d" % editor, "      settings:"]
    if editor:
        out += ["        CPU: x86_64", "        DefaultValueInitialized: true", "        OS: %s" % ("Windows" if windows else "Linux")]
    else:
        out += ["        DefaultValueInitialized: true"]
    if windows:
        out += ["    Win:", "      enabled: 0", "      settings:", "        CPU: None", "    Win64:", "      enabled: 1",
                "      settings:", "        CPU: x86_64", "    WindowsStoreApps:", "      enabled: 0", "      settings:", "        CPU: x64"]
    else:
        out += ["    Linux64:", "      enabled: 1", "      settings:", "        CPU: x86_64"]
    out += ["  userData: ", "  assetBundleName: ", "  assetBundleVariant: ", ""]
    return "\n".join(out)


def problems(path, text):
    windows = path.endswith(".dll")
    if "PluginImporter:" not in text:
        return "no import settings (only a guid)"
    flags = dict(re.findall(r"^    (\w+):\n      enabled: (\d)", text, re.M))
    mine, other = ("Win64", "Linux64") if windows else ("Linux64", "Win64")
    if flags.get("Any") != "0": return "enabled for any platform"
    if flags.get(mine) != "1": return mine + " is not enabled"
    if flags.get(other, "0") != "0": return other + " is enabled"
    if flags.get("OSXUniversal", "0") != "0" or flags.get("Win", "0") != "0": return "enabled for another platform"
    if flags.get("Editor") != str(int(editor_library(os.path.basename(path)))): return "wrong Editor setting"
    if "CPU: x86_64" not in text: return "CPU is not x86_64"
    return None


bad = 0
for lib in sorted(glob.glob(os.path.join(ROOT, "Packages", "com.twest.ages*", "Plugins", "*", "x86_64", "*"))):
    if lib.endswith(".meta") or not lib.endswith((".so", ".dll")): continue
    meta = lib + ".meta"
    text = open(meta).read() if os.path.exists(meta) else ""
    why = problems(lib, text) if text else "missing .meta"
    if not why: continue
    rel = os.path.relpath(lib, ROOT)
    if FIX:
        m = re.search(r"^guid: (\w+)", text, re.M)
        import uuid
        guid = m.group(1) if m else uuid.uuid4().hex
        open(meta, "w").write(expected(lib).replace("{guid}", guid))
        print("fixed %s (%s)" % (rel, why))
    else:
        print("%s: %s" % (rel, why)); bad += 1
if bad:
    print("run python3 -I scripts/check_plugin_metas.py --fix")
sys.exit(1 if bad else 0)
