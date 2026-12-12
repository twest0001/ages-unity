#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/check_move_axes.sh [dir] : axis gate for the ported movement code
# (docs/systems/move/DESIGN.md section 8). The host chooses the up, forward and
# right axes, so ported code must not read vector components or write literal
# axis vectors: every axis goes through sim::Space. A line that has a reason to
# do it anyway carries "// AGES-AXIS-OK: <reason>". Comments are not checked.
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
dir=${1:-$ROOT/native/systems/move/epic}

mapfile -t files < <(find "$dir" -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' -o -name '*.inl' \) | sort)
if ((${#files[@]} == 0)); then
    echo "AGES-FAIL check_move_axes: no sources under $dir"
    exit 1
fi

awk '
function code_only(line,   out, i, n, two) {
    # Drop // and /* */ comments; in_block carries across lines.
    out = ""
    n = length(line)
    for (i = 1; i <= n; i++) {
        two = substr(line, i, 2)
        if (in_block) {
            if (two == "*/") { in_block = 0; i++ }
            continue
        }
        if (two == "/*") { in_block = 1; i++; continue }
        if (two == "//") break
        out = out substr(line, i, 1)
    }
    return out
}
FNR == 1 { in_block = 0 }
{
    code = code_only($0)
    if ($0 ~ /AGES-AXIS-OK:[ \t]*[^ \t]/) next
    why = ""
    zero = "[ \t]*-?0(\\.0*)?f?[ \t]*"
    one = "[ \t]*-?1(\\.0*)?f?[ \t]*"
    axis = "[({](" one "," zero "," zero "|" zero "," one "," zero "|" zero "," zero "," one ")[})]"
    if (code ~ /(\.|->)[xyzXYZ]([^A-Za-z0-9_]|$)/) why = "component read"
    else if (code ~ /(Up|Forward|Right|XAxis|YAxis|ZAxis)Vector/) why = "UE axis constant"
    else if (code ~ axis) why = "literal axis vector"
    if (why != "") { printf "%s:%d: %s: %s\n", FILENAME, FNR, why, $0; bad++ }
}
END { exit bad ? 1 : 0 }
' "${files[@]}"

if (($?)); then
    echo "AGES-FAIL check_move_axes: use sim::Space, or mark the line // AGES-AXIS-OK: <reason>"
    exit 1
fi
echo "AGES-PASS check_move_axes (${#files[@]} files)"
