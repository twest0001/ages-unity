#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/check_sslight_axes.sh [dir ...] : the grep gate of docs/systems/sslight/DESIGN.md
# section 7. Ported sslight code works in our view space and in the host's units, so this
# fails on any line of a derived file that has a CM_ name, a factor of 100, a literal axis
# vector or an engine axis name, unless the line carries "AGES-AXIS-OK: <reason>".
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

dirs=("$@")
if ((${#dirs[@]} == 0)); then
    dirs=("$ROOT/native/systems/sslight/epic" "$ROOT/Packages/com.twest.ages.sslight/Shaders/EpicDerived")
fi

files=()
for dir in "${dirs[@]}"; do
    [[ -d $dir ]] || continue
    while IFS= read -r -d '' f; do files+=("$f"); done \
        < <(find "$dir" -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' -o -name '*.c' \
            -o -name '*.hlsl' -o -name '*.compute' \) -print0 | sort -z)
done

if ((${#files[@]} == 0)); then
    echo "AGES-FAIL check_sslight_axes (no files)"
    exit 1
fi

if awk '
    FNR == 1 { in_block = 0 }
    {
        line = $0
        # Strip comments so that prose does not trip the gate; the marker is read from $0.
        code = ""
        while (length(line) > 0) {
            if (in_block) {
                end = index(line, "*/")
                if (end == 0) { line = ""; break }
                line = substr(line, end + 2); in_block = 0
                continue
            }
            block = index(line, "/*"); eol = index(line, "//")
            if (eol > 0 && (block == 0 || eol < block)) { code = code substr(line, 1, eol - 1); break }
            if (block > 0) { code = code substr(line, 1, block - 1); line = substr(line, block + 2); in_block = 1; continue }
            code = code line; break
        }
        why = ""
        if (code ~ /(^|[^A-Za-z0-9])CM_/) why = "centimetre constant"
        if (code ~ /(^|[^A-Za-z0-9_.])100(\.0*)?f?([^A-Za-z0-9_.]|$)/) why = "factor of 100"
        num0 = "[ \t]*-?0(\\.0*)?f?[ \t]*"
        num1 = "[ \t]*-?1(\\.0*)?f?[ \t]*"
        if (code ~ ("[({]" num1 "," num0 "," num0 "[)}]") ||
            code ~ ("[({]" num0 "," num1 "," num0 "[)}]") ||
            code ~ ("[({]" num0 "," num0 "," num1 "[)}]")) why = "literal axis vector"
        if (code ~ /(UpVector|ForwardVector|RightVector|[XYZ]AxisVector)/) why = "engine axis name"
        if (why != "" && $0 !~ /AGES-AXIS-OK: [^ ]/) {
            printf "%s:%d: %s: %s\n", FILENAME, FNR, why, $0
            bad++
        }
    }
    END { exit bad > 0 ? 1 : 0 }
' "${files[@]}"; then
    echo "AGES-PASS check_sslight_axes (${#files[@]} files)"
else
    echo "AGES-FAIL check_sslight_axes"
    exit 1
fi
