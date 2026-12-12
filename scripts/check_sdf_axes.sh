#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# The sdf axis and unit gate (docs/systems/sdf/DESIGN.md). Ported code
# was written for Z-up centimetres, so every place that could still assume either
# must say why it is right: "AGES-AXIS-OK: <reason>" on the same line.
#
#   bash scripts/check_sdf_axes.sh [directory...]
#
# With no argument it scans the sdf derived folders.
set -u -o pipefail
cd "$(dirname "$0")/.." || exit 2

dirs=("$@")
if [ ${#dirs[@]} -eq 0 ]; then
    dirs=(Packages/com.twest.ages.sdf/Shaders/EpicDerived native/systems/sdf/epic)
fi

# Matched against the code of each line with comments removed; the annotation is
# read from the whole line.
tmp=$(mktemp) || exit 2
trap 'rm -f "$tmp"' EXIT
cat >"$tmp" <<'AWK'
BEGIN {
    pattern = "[.]z([^A-Za-z0-9_]|$)"                                                   # third component
    pattern = pattern "|float3[(][ \t]*0[.0f]*[ \t]*,[ \t]*0[.0f]*[ \t]*,[ \t]*-?1"    # axis literal
    pattern = pattern "|CENTIMETERS_TO_METERS|METERS_TO_CENTIMETERS"
    pattern = pattern "|100000|0[.]00001|UpVector"
}
FNR == 1 { block = 0 }
{
    rest = $0; code = ""
    while (rest != "") {
        if (block) {
            end = index(rest, "*/")
            if (!end) break
            rest = substr(rest, end + 2); block = 0
            continue
        }
        line = index(rest, "//"); start = index(rest, "/*")
        if (start && (!line || start < line)) { code = code substr(rest, 1, start - 1) " "; rest = substr(rest, start + 2); block = 1; continue }
        if (line) { code = code substr(rest, 1, line - 1); break }
        code = code rest; break
    }
    if (code !~ pattern) next
    if ($0 ~ /AGES-AXIS-OK:[ \t]*[^ \t*\/]/) { ok++; next }
    print FILENAME ":" FNR ":" $0
    bad++
}
END { print "#" ok + 0 " " bad + 0 }
AWK

scan=()
for d in "${dirs[@]}"; do [ -d "$d" ] && scan+=("$d"); done
if [ ${#scan[@]} -eq 0 ]; then
    echo "nothing to scan: ${dirs[*]}"
    echo "AGES-FAIL sdf axes"
    exit 1
fi

mapfile -t files < <(find "${scan[@]}" -type f \( -name '*.hlsl' -o -name '*.usf' -o -name '*.compute' -o -name '*.c' -o -name '*.cpp' -o -name '*.h' \) | sort)
out=$(awk -f "$tmp" "${files[@]}" </dev/null)
read -r ok bad < <(printf '%s\n' "$out" | sed -n 's/^#//p')
if [ "${bad:-1}" != 0 ]; then
    printf '%s\n' "$out" | grep -v '^#'
    echo "${bad:-?} line(s) need AGES-AXIS-OK"
    echo "AGES-FAIL sdf axes"
    exit 1
fi
echo "$ok annotated line(s) in ${scan[*]}"
echo "AGES-PASS sdf axes"
