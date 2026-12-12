#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/sync_package_samples.sh
#   The importable package samples (Packages/<pkg>/Samples~/<Sample>, which Unity does not compile)
#   are mirrored into the project at Assets/AgesSamples/<Name>, where the validators and demo
#   scenes find them. Run it after editing a sample; the copy is committed. Files that exist only
#   in the project copy (recorders, tests) are left alone; Unity's .meta files in the copy are kept.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# package : sample folder : Assets/AgesSamples folder
for entry in \
    "envq:EnvQuerySample:EnvQuery" \
    "hair:HairSample:Hair" \
    "nav:NavSample:Nav" \
    "ability:AbilityArenaSample:AbilityArena" \
    "terrain:TerrainSample:Terrain"; do
    IFS=: read -r pkg sample name <<<"$entry"
    from="$ROOT/Packages/com.twest.ages.$pkg/Samples~/$sample"
    to="$ROOT/Assets/AgesSamples/$name"
    [[ -d "$from" ]] || continue
    mkdir -p "$to"
    (cd "$from" && find . -type f ! -name '*.meta' -print0) | while IFS= read -r -d '' f; do
        mkdir -p "$to/$(dirname "$f")"
        cmp -s "$from/$f" "$to/$f" || cp -f "$from/$f" "$to/$f"
    done
done
echo "package samples mirrored into Assets/AgesSamples"
