#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/check_cloth_axes.sh [dir] : axis and unit gate for the ported cloth code
# (docs/systems/cloth/DESIGN.md section 8.4). Nothing under epic/ may write a
# literal axis vector, use a UE axis constant, read a .Z height or convert units.
# A line with a reason to do it anyway carries "// AGES-AXIS-OK: <reason>".
# Comment text is not checked (line comments only).
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
dir=${1:-$ROOT/native/systems/cloth/epic}

mapfile -t files < <(find "$dir" -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' \) | sort)
if ((${#files[@]} == 0)); then
    echo "AGES-FAIL check_cloth_axes: no sources under $dir"
    exit 1
fi

awk '
{
    if ($0 ~ /AGES-AXIS-OK:[ \t]*[^ \t]/) next
    code = $0
    sub(/\/\/.*/, "", code)
    if (code ~ /^[ \t]*\/?\*/) next
    zero = "[ \t]*-?0(\\.0*)?f?[ \t]*"
    one = "[ \t]*-?1(\\.0*)?f?[ \t]*"
    axis = "[({](" one "," zero "," zero "|" zero "," one "," zero "|" zero "," zero "," one ")[})]"
    why = ""
    if (code ~ axis) why = "literal axis vector"
    else if (code ~ /(Up|Forward|Right|XAxis|YAxis|ZAxis)Vector/) why = "UE axis constant"
    else if (code ~ /(\.|->)Z([^A-Za-z0-9_]|$)/) why = "height read"
    else if (code ~ /(meters_per_unit|units\.k|inv_k|length_in|length_out|vec_in|vec_out)/) why = "unit conversion"
    if (why != "") { printf "%s:%d: %s: %s\n", FILENAME, FNR, why, $0; bad++ }
}
END { exit bad ? 1 : 0 }
' "${files[@]}"

if (($?)); then
    echo "AGES-FAIL check_cloth_axes: use Units::up in src/, or mark the line // AGES-AXIS-OK: <reason>"
    exit 1
fi
echo "AGES-PASS check_cloth_axes (${#files[@]} files)"
