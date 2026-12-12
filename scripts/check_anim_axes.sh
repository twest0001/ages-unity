#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/check_anim_axes.sh [dir ...] : the grep gate of docs/systems/animation/DESIGN.md
# section 8.5. In ported animation code, every use of an axis must go through
# ages::anim::Space. This fails on any line that reads a .x/.y/.z component or writes a
# literal axis vector, unless the line carries "AGES-AXIS-OK: <reason>" (bone-local data).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

dirs=("$@")
if ((${#dirs[@]} == 0)); then
    dirs=("$ROOT/native/systems/retarget/epic" "$ROOT/native/systems/motion/epic" "$ROOT/native/epic/anim" "$ROOT/native/systems/animgraph/epic")
fi

files=()
for dir in "${dirs[@]}"; do
    [[ -d $dir ]] || continue
    while IFS= read -r -d '' f; do files+=("$f"); done \
        < <(find "$dir" -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' -o -name '*.c' -o -name '*.inl' \) -print0 | sort -z)
done

if ((${#files[@]} == 0)); then
    echo "AGES-PASS check_anim_axes (no ported animation sources)"
    exit 0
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
        if (code ~ /(\.|->)[xyzXYZ]([^A-Za-z0-9_]|$)/ && code !~ /#[ \t]*include/) why = "component read"
        num0 = "[ \t]*-?0(\\.0*)?f?[ \t]*"
        num1 = "[ \t]*-?1(\\.0*)?f?[ \t]*"
        if (code ~ ("[({]" num1 "," num0 "," num0 "[)}]") ||
            code ~ ("[({]" num0 "," num1 "," num0 "[)}]") ||
            code ~ ("[({]" num0 "," num0 "," num1 "[)}]")) why = "literal axis vector"
        if (code ~ /(UpVector|ForwardVector|RightVector|[XYZ]AxisVector|EAxis::[XYZ])/) why = "engine axis constant"
        if (why != "" && $0 !~ /AGES-AXIS-OK: [^ ]/) {
            printf "%s:%d: %s: %s\n", FILENAME, FNR, why, $0
            bad++
        }
    }
    END { exit bad > 0 ? 1 : 0 }
' "${files[@]}"; then
    echo "AGES-PASS check_anim_axes (${#files[@]} files)"
else
    echo "AGES-FAIL check_anim_axes"
    exit 1
fi
