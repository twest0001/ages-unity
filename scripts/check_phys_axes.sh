#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Grep gate of docs/systems/phys/DESIGN.md section 8.4. Under
# native/systems/phys/epic/ it fails on:
#   1. a literal axis vector, e.g. Vec3(0, 0, 1);
#   2. a height-as-Z read: ".z" or ".Z" with no ".y"/".Y" within two lines
#      (component-wise code names both; a lone Z read assumes an up axis);
#   3. any unit conversion (units, meters_per_unit).
# A line is accepted when it, or the line above it, carries "// AGES-AXIS-OK: <reason>".
# Usage: scripts/check_phys_axes.sh [dir...]
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
dirs=("$@")
[ ${#dirs[@]} -gt 0 ] || dirs=("$root/native/systems/phys/epic")

mapfile -t files < <(find "${dirs[@]}" -type f \( -name '*.c' -o -name '*.cpp' -o -name '*.h' -o -name '*.hpp' -o -name '*.inl' \) | sort)
if [ ${#files[@]} -eq 0 ]; then
    echo "check_phys_axes: no files under ${dirs[*]}" >&2
    exit 1
fi

failed=0
for file in "${files[@]}"; do
    awk -v file="${file#"$root"/}" '
        {
            raw[NR] = $0
            line = $0
            # drop comments (block comments are tracked across lines)
            if (in_block) {
                if (match(line, /\*\//)) { line = substr(line, RSTART + 2); in_block = 0 } else line = ""
            }
            gsub(/\/\*[^*]*\*\//, "", line)
            if (match(line, /\/\*/)) { line = substr(line, 1, RSTART - 1); in_block = 1 }
            sub(/\/\/.*/, "", line)
            code[NR] = line
        }
        function allowed(i) {
            # lead-owned contract header (read-only for the tracks): joint-frame axes
            if (file ~ /joint_settings\.hpp$/ && raw[i] ~ /static Vec3 (twist|swing1|swing2)_axis\(\)/) return 1
            return raw[i] ~ /AGES-AXIS-OK:[ \t]*[^ \t]/ || (i > 1 && raw[i - 1] ~ /^[ \t]*\/\/[ \t]*AGES-AXIS-OK:[ \t]*[^ \t]/)
        }
        function report(i, what) { printf "%s:%d: %s: %s\n", file, i, what, raw[i]; bad = 1 }
        END {
            zero = "(Real\\()?-?0(\\.0*)?f?\\)?"
            one  = "(Real\\()?-?1(\\.0*)?f?\\)?"
            sep  = "[ \t]*,[ \t]*"
            open = "(Vec3f?|TVec3<[A-Za-z_]+>|FVec3f?)[ \t]*[({][ \t]*"
            end  = "[ \t]*[)}]"
            axis[1] = open one sep zero sep zero end
            axis[2] = open zero sep one sep zero end
            axis[3] = open zero sep zero sep one end
            for (i = 1; i <= NR; ++i) {
                s = code[i]
                if (s ~ /meters_per_unit|[^A-Za-z_]Units[^A-Za-z_]|[^A-Za-z_]units(\.|->)|units\.hpp/ && !allowed(i))
                    report(i, "unit conversion under epic/")
                if ((s ~ axis[1] || s ~ axis[2] || s ~ axis[3]) && !allowed(i))
                    report(i, "literal axis vector")
                if (s ~ /\.[zZ]($|[^A-Za-z0-9_(])/ && !allowed(i)) {
                    near = 0
                    for (j = i - 2; j <= i + 2; ++j)
                        if (j >= 1 && j <= NR && code[j] ~ /\.[yY]($|[^A-Za-z0-9_(])/) near = 1
                    if (!near) report(i, "height read as Z")
                }
            }
            exit bad
        }
    ' "$file" || failed=1
done

if [ "$failed" -ne 0 ]; then
    echo "check_phys_axes: FAILED" >&2
    exit 1
fi
echo "AGES-PASS check_phys_axes (${#files[@]} files)"
