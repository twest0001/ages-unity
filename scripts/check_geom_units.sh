#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Review aid for DESIGN §8.2: lists floating-point literals that a geom port added
# or changed against the UE original without an `// AGES-UNITS: <reason>` mark on
# the same line or the line above. A listed literal is a candidate, not an error:
# only the reviewer knows whether it is a distance. Needs the UE source cache
# (UE_SRC, default ~/src/ue59). Exits 0 whatever it lists.
set -eu
cd "$(dirname "$0")/.."
src=${UE_SRC:-$HOME/src/ue59}
dir=native/systems/geom/epic

if [ ! -d "$src/Engine" ]; then
    echo "check_geom_units: no UE source at $src (set UE_SRC); skipped"
    exit 0
fi

files=0
listed=0
while IFS= read -r file; do
    original=$(sed -n 's/^\/\/ Original: \([^[:space:]]*\).*/\1/p' "$file" | head -n 1)
    [ -n "$original" ] || continue
    if [ ! -f "$src/$original" ]; then
        echo "check_geom_units: $file: original not in the cache: $original"
        continue
    fi
    files=$((files + 1))
    found=$({ diff --strip-trailing-cr "$src/$original" "$file" || true; } | awk -v file="$file" '
        # Puts the nonzero floating literals of a line of code into lit[1..n].
        function literals(s, lit,    n, t, before) {
            if (s ~ /^[ \t]*(\*|\/\*)/) return 0
            gsub(/"([^"\\]|\\.)*"/, "\"\"", s)
            sub(/\/\/.*/, "", s)
            n = 0
            s = " " s
            while (match(s, /([0-9]+\.[0-9]*([eE][-+]?[0-9]+)?|\.[0-9]+([eE][-+]?[0-9]+)?|[0-9]+[eE][-+]?[0-9]+)/)) {
                before = substr(s, RSTART - 1, 1)
                t = substr(s, RSTART, RLENGTH) + 0
                s = " " substr(s, RSTART + RLENGTH)
                if (before !~ /[A-Za-z0-9_]/ && t != 0) lit[++n] = t
            }
            return n
        }
        /^[0-9]/ {  # hunk header, e.g. 12a13,15
            split("", removed)
            right = $0
            sub(/^[0-9,]+[acd]/, "", right)
            split(right, range, ",")
            line = range[1] - 1
            marked = 0
            next
        }
        /^< / {
            n = literals(substr($0, 3), lit)
            for (i = 1; i <= n; i++) removed[lit[i]]++
            next
        }
        /^>/ {
            line++
            text = substr($0, 3)
            n = literals(text, lit)
            fresh = 0
            for (i = 1; i <= n; i++) {
                if (removed[lit[i]] > 0) removed[lit[i]]--
                else fresh = 1
            }
            if (fresh && !marked && text !~ /AGES-UNITS/) {
                sub(/^[ \t]+/, "", text)
                printf "%s:%d: %s\n", file, line, text
            }
            marked = text ~ /AGES-UNITS/
        }
    ')
    if [ -n "$found" ]; then
        printf '%s\n' "$found"
        listed=$((listed + $(printf '%s\n' "$found" | wc -l)))
    fi
done < <(find "$dir" -type f \( -name '*.h' -o -name '*.hpp' -o -name '*.cpp' -o -name '*.inl' \) | LC_ALL=C sort)

echo "check_geom_units: $files ported files compared, $listed unmarked literal change(s) to review"
