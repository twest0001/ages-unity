#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/sync_cloth_sample.sh
#   Mirrors the package sample (Packages/com.twest.ages.cloth/Samples~/ClothSample, which Unity
#   does not compile) into the project at Assets/AgesSamples/Cloth, where the cloth validator
#   and the demo scenes find it. Run it after editing the sample; the copy is committed so a
#   fresh checkout needs no manual step. Unity's .meta files in the copy are kept.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
from="$ROOT/Packages/com.twest.ages.cloth/Samples~/ClothSample"
to="$ROOT/Assets/AgesSamples/Cloth"
mkdir -p "$to"
(cd "$from" && find . -type f ! -name '*.meta' -print0) | while IFS= read -r -d '' f; do
    mkdir -p "$to/$(dirname "$f")"
    cmp -s "$from/$f" "$to/$f" || cp -f "$from/$f" "$to/$f"
done
# Files removed from the package sample are removed from the copy.
(cd "$to" && find . -type f ! -name '*.meta' -print0) | while IFS= read -r -d '' f; do
    [[ -f "$from/$f" ]] || { rm -f "$to/$f" "$to/$f.meta"; }
done
echo "cloth sample mirrored to Assets/AgesSamples/Cloth"
