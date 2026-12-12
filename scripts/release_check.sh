#!/usr/bin/env bash
# Release gate for a public AGES release. Fails (exit 1) when a shipped file or package breaks a rule.
# Shipped files = tracked files plus untracked ones that are not ignored. Run from anywhere.
#   scripts/release_check.sh          all checks
# Fix package legal files with: python3 -I scripts/sync_package_legal.py
set -u
cd "$(dirname "$0")/.."
fails=0
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }
ok() { echo "ok:   $*"; }

DISCLOSURE='Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.'
EULA=LICENSE-UnrealEngine-EULA.md

list=$(mktemp); trap 'rm -f "$list" "$list.scan" "$list.tm" "$list.user"' EXIT
git ls-files -co --exclude-standard -z | tr '\0' '\n' | while IFS= read -r f; do [ -f "$f" ] && printf '%s\n' "$f"; done > "$list"

# Text files to scan: not the EULA copies, not vendored third-party code, not this script.
grep -v -E '(^|/)LICENSE-UnrealEngine-EULA\.md(\.meta)?$|/third_party/|^scripts/release_check\.sh$|~/meshoptimizer/|\.(png|jpg|jpeg|gif|mp4|so|dll|dylib|a|lib|exe|pdb|bin|ttf|otf|wav|ogg|fbx|asset|unity|anim)$' "$list" > "$list.scan"

scan() { # label, extended-regex (PCRE), file list
    local label=$1 re=$2 files=$3 hits
    hits=$(tr '\n' '\0' < "$files" | xargs -0 -r grep -I -n -P -H -- "$re" 2>/dev/null | cut -c1-200 | head -40)
    if [ -n "$hits" ]; then fail "$label"; echo "$hits" | sed 's/^/        /'; else ok "$label"; fi
}

# 1. Home paths and the username (the package prefix com.twest. is the company name, not a user).
grep -v -E '^(native/CMakeLists\.txt|scripts/check_package_paths\.sh|scripts/scrub_release_text\.sh)$' "$list.scan" > "$list.user"
scan "no home path or username" '(/home/[a-z][a-z0-9_-]*/|/var/home/|/Users/[A-Za-z]|[A-Za-z]:\\Users\\|(?<![\w.@/-])[Tt]west(?![\w.-]))' "$list.user"

# 2. Secrets
scan "no secret-looking strings" '(AKIA[0-9A-Z]{16}|gh[pousr]_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{30,}|xox[abprs]-[A-Za-z0-9-]{10,}|sk-[A-Za-z0-9]{32,}|-----BEGIN [A-Z ]*PRIVATE KEY-----|(?i:api[_-]?key|secret|passwd|password|auth[_-]?token|access[_-]?token)["'"'"']?\s*[:=]\s*["'"'"'][A-Za-z0-9/+_=.-]{16,}["'"'"'])' "$list.scan"

# 2b. Webhook addresses of chat services and playtest endpoint files (they come from the developer's own config, never the repository)
scan "no webhook address" '(?i)(discord(app)?\.com/api/webhooks/\d+/[\w-]{10,}|hooks\.slack\.com/services/[\w/-]{10,})' "$list.scan"
if grep -E '(^|/)ages-playtest[^/]*\.json$' "$list" | grep -q .; then fail "playtest endpoint file is tracked"; else ok "no playtest endpoint file tracked"; fi

# 3. Banned licence wording (EULA files and third_party excluded above)
scan "no banned licence wording" '(?i)clean[ -]?room|royalty[ -]?free' "$list.scan"

# 4. Unreal feature trademarks used as a product or feature name outside epic/ and EpicDerived/
# Not scanned: epic/ and EpicDerived/, and design, provenance and working notes that name the upstream code they
# describe (docs/SOURCES.md, dev/, systems/*/{DESIGN,EDITOR,REPORT}) plus two
# test files that hold the banned-name list itself. Path-like uses (Experimental/Chaos, Chaos/Public) are attribution.
grep -v -E '(^|/)(epic|EpicDerived)/|^docs/SOURCES\.md$|^docs/dev/|^docs/systems/[^/]+/(DESIGN|EDITOR|REPORT)\.md$|^Assets/AgesSamples/Geometry/Editor/GeometryValidation\.cs$|^Packages/com\.twest\.ages\.ability/Tests/Editor/AbilityEditorTests\.cs$' "$list.scan" > "$list.tm"
scan "no Unreal feature trademark as a name" '(?<![/\w])(Lumen|Nanite|Niagara|MetaSounds?|MegaLights?|MetaHuman|Chaos)(?![/\w])' "$list.tm"

# 5. Packages
epic_sha=$(sha256sum "$EULA" | cut -d' ' -f1)
for p in Packages/com.twest.*/; do
    n=$(basename "$p"); bad=""
    [ -f "$p/README.md" ] || bad="$bad no-README"
    [ -f "$p/LICENSE.md" ] || [ -f "$p/LICENSE" ] || bad="$bad no-LICENSE"
    [ -f "$p/README.md" ] && ! grep -q -F "$DISCLOSURE" "$p/README.md" && bad="$bad README-lacks-disclosure"
    lic="$p/LICENSE.md"; [ -f "$lic" ] || lic="$p/LICENSE"
    [ -f "$lic" ] && ! grep -q -F "No representations or warranties" "$lic" && bad="$bad LICENSE-lacks-warranty-disclaimer"
    derived=0
    find "$p" \( -name EpicDerived -o -name epic \) -type d 2>/dev/null | grep -q . && derived=1
    # Every other package ships native libraries built from or linking Epic-derived code (or depends on one that does).
    case "$n" in com.twest.ages.editor|com.twest.virtualgeometry|com.twest.ages.sockets|com.twest.ages.props|com.twest.ages.neighborhood|com.twest.ages.credits|com.twest.ages.assetfetch|com.twest.ages.clips|com.twest.ages.playtest) ;; *) derived=1 ;; esac
    if [ $derived = 1 ]; then
        if [ ! -f "$p/$EULA" ]; then bad="$bad no-EULA-copy"
        elif [ "$(sha256sum "$p/$EULA" | cut -d' ' -f1)" != "$epic_sha" ]; then bad="$bad EULA-copy-differs-from-root"; fi
        [ -f "$p/$EULA.meta" ] || bad="$bad no-EULA-meta"
    fi
    [ -f "$p/package.json" ] || bad="$bad no-package.json"
    if [ -n "$bad" ]; then fail "package $n:$bad"; fi
done
[ $fails = 0 ] && ok "all packages have README, LICENSE, disclosure, disclaimer and the EULA where required"

# 5b. The Hub's system catalog is generated from the package.json files
python3 -I scripts/gen_hub_catalog.py --check >/dev/null 2>&1 && ok "Hub catalog matches the packages" || fail "Hub catalog out of date: run python3 -I scripts/gen_hub_catalog.py"

# 6. Root files and the core API
for f in README.md RELEASE-NOTES.md THIRD-PARTY-NOTICES.md NOTICE.md LICENSE "$EULA"; do
    [ -f "$f" ] || fail "missing root file $f"
done
for f in README.md RELEASE-NOTES.md; do grep -q -F "$DISCLOSURE" "$f" 2>/dev/null || fail "$f lacks the fork disclosure"; done
grep -q -F "ages_loader_about" native/include/ages/ages_loader.h || fail "ages_loader_about missing from the loader header"
grep -q -F "$DISCLOSURE" native/loader/src/loader.cpp || fail "ages_loader_about output lacks the disclosure"
grep -q -F "$DISCLOSURE" Packages/com.twest.ages/Runtime/AgesCore.cs || fail "AgesCore.ForkDisclosure lacks the disclosure"
grep -q -F 'ages-disclosure' Packages/com.twest.ages.editor/Editor/Windows/AgesWindow.cs || fail "AgesWindow header disclosure missing"

# 7. Every Unity package an asmdef references is declared in that package's package.json
if out=$(python3 -I scripts/check_package_deps.py 2>&1); then ok "asmdef references match declared package dependencies"; else fail "undeclared Unity package dependency"; echo "$out" | sed 's/^/        /'; fi
if out=$(python3 -I scripts/check_asset_roots.py 2>&1); then ok "no AGES code writes a default asset path at the Assets root"; else fail "asset written at the Assets root"; echo "$out" | sed 's/^/        /'; fi
if out=$(python3 -I scripts/check_package_samples.py 2>&1); then ok "package samples import cleanly (asmdef references, scene command)"; else fail "package sample problem"; echo "$out" | sed 's/^/        /'; fi
if out=$(python3 -I scripts/check_menu_paths.py 2>&1); then ok "menu paths follow the AGES menu rules"; else fail "menu path rule broken"; echo "$out" | sed 's/^/        /'; fi
if out=$(python3 -I scripts/check_ui_spelling.py 2>&1); then ok "UI text uses US spelling"; else fail "British spelling in UI text (python3 -I scripts/check_ui_spelling.py --fix)"; echo "$out" | head -10 | sed 's/^/        /'; fi
if out=$(python3 -I scripts/check_plugin_metas.py 2>&1); then ok "packaged library .meta files carry correct import settings"; else fail "packaged library .meta import settings wrong"; echo "$out" | sed 's/^/        /'; fi

# A package file without its .meta is ignored by Unity when the package comes from git (the code silently goes missing).
nometa=$(grep -E '^Packages/[^/]+/.*\.(cs|asmdef|shader|compute|hlsl|cginc|uxml|uss|json|md|inputactions)$' "$list" | grep -v -E '~/' | while IFS= read -r f; do grep -qxF "$f.meta" "$list" || echo "$f"; done | head -20)
if [ -z "$nometa" ]; then ok "every package code file has its .meta file"; else fail "package file without a .meta file (Unity ignores it in git packages)"; echo "$nometa" | sed 's/^/        /'; fi

# A package icon whose .meta has no texture importer block cannot be completed by Unity in a read-only git package, and the
# Add Component list then throws InvalidCastException in AssetPreview.GetMiniThumbnail.
noimp=$(grep -E '^Packages/[^/]+/.*\.png\.meta$' "$list" | while IFS= read -r m; do grep -q '^TextureImporter:' "$m" || echo "$m"; done | head -20)
if [ -z "$noimp" ]; then ok "every package png .meta has its texture importer block"; else fail "package png .meta without a TextureImporter block"; echo "$noimp" | sed 's/^/        /'; fi

# A .meta file whose file or folder is not shipped makes Unity warn on install (git cannot hold empty folders).
orphans=$(grep -E '^Packages/.*\.meta$' "$list" | while IFS= read -r m; do t=${m%.meta}; [ -e "$t" ] || echo "$m"; done | head -20)
if [ -z "$orphans" ]; then ok "every package .meta file has its file or folder"; else fail ".meta file without a file or folder"; echo "$orphans" | sed 's/^/        /'; fi

echo
if [ $fails = 0 ]; then echo "release_check: PASS"; else echo "release_check: $fails check(s) FAILED"; exit 1; fi
