#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# Compile every sky shader entry point with the pinned DXC, once to DXIL and once
# to SPIR-V. Runs on the host or inside ages-build.
#
#   bash scripts/check_sky_shaders.sh [-v]      (DXC=/path/to/dxc to override)
#
# Entry points are discovered in *.hlsl under Shaders/EpicDerived and
# ShaderLibrary:
#   compute  the function after [numthreads(...)]
#   pixel    the function after a line "// AGES-ENTRY ps"
#   vertex   the function after a line "// AGES-ENTRY vs"
# A line "// AGES-VARIANT NAME=1 OTHER=0" anywhere in a file compiles all of its
# entry points a further time with those defines (one line per variant).
set -u -o pipefail
cd "$(dirname "$0")/.." || exit 2

DXC=${DXC:-$HOME/tools/dxc/bin/dxc}
PKG=Packages/com.twest.ages.sky
VERBOSE=0
[ "${1:-}" = "-v" ] && VERBOSE=1

if [ ! -x "$DXC" ]; then
    echo "no DXC at $DXC"
    echo "AGES-FAIL sky shaders compile"
    exit 1
fi

tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT

# Prints "<stage> <name>" for each entry point of a file.
entries() {
    awk '
        /^[ \t]*\/\/[ \t]*AGES-ENTRY[ \t]+(ps|vs)/ { match($0, /AGES-ENTRY[ \t]+(ps|vs)/); stage = substr($0, RSTART + RLENGTH - 2, 2); next }
        /^[ \t]*\/\// { next }
        /^[ \t]*\[numthreads/ { stage = "cs" }
        stage != "" {
            line = $0
            while (match(line, /^[ \t]*\[[^]]*(\([^)]*\))?[^]]*\]/)) line = substr(line, RLENGTH + 1)
            if (line ~ /^[ \t]*(#|\/\/|$)/) next
            if (match(line, /[A-Za-z_][A-Za-z0-9_]*[ \t]*\(/)) {
                name = substr(line, RSTART, RLENGTH); sub(/[ \t]*\($/, "", name)
                print stage, name
                stage = ""
            }
        }
    ' "$1"
}

compiled=0
failed=0

compile() { # file stage entry label defines...
    local file=$1 stage=$2 entry=$3 label=$4 target
    shift 4
    local args=()
    for d in "$@"; do args+=(-D "$d"); done
    for target in dxil spirv; do
        local flags=()
        [ "$target" = spirv ] && flags=(-spirv -fspv-target-env=vulkan1.1)
        compiled=$((compiled + 1))
        if ! "$DXC" -T "${stage}_6_0" -E "$entry" -HV 2018 -WX -I . -I "$PKG/ShaderLibrary" \
            "${flags[@]}" "${args[@]}" "$file" -Fo "$tmp/out" >"$tmp/log" 2>&1; then
            failed=$((failed + 1))
            echo "FAIL $file $entry ($target)$label"
            sed 's/^/    /' "$tmp/log" | head -40
        elif [ $VERBOSE = 1 ]; then
            echo "ok   $file $entry ($target)$label"
        fi
    done
}

roots=()
for r in "$PKG/Shaders/EpicDerived" "$PKG/ShaderLibrary"; do [ -d "$r" ] && roots+=("$r"); done

while IFS= read -r file; do
    list=$(entries "$file")
    [ -n "$list" ] || continue
    mapfile -t variants < <(sed -n 's|^[ \t]*//[ \t]*AGES-VARIANT[ \t]\{1,\}||p' "$file")
    while read -r stage entry; do
        compile "$file" "$stage" "$entry" ""
        for v in "${variants[@]}"; do
            # shellcheck disable=SC2086
            compile "$file" "$stage" "$entry" " [$v]" $v
        done
    done <<<"$list"
done < <(find "${roots[@]}" -name '*.hlsl' | sort)

# DXC's own view of the constant block must match the size the C header asserts.
cat >"$tmp/layout.hlsl" <<'EOF'
#include "Generated/ages_sky_constants.g.hlsl"
RWStructuredBuffer<uint4> Out;
[numthreads(1, 1, 1)]
void LayoutCS() { Out[0] = AgesSky.local_fog.counts + uint4(AGES_SKY_GPU_LAYOUT_SIZE, 0, 0, 0); }
EOF
want=$(sed -n 's/^#define AGES_SKY_GPU_LAYOUT_SIZE //p' "$PKG/ShaderLibrary/Generated/ages_sky_constants.g.hlsl")
got=$("$DXC" -T cs_6_0 -E LayoutCS -HV 2018 -WX -I "$PKG/ShaderLibrary" "$tmp/layout.hlsl" -Fo "$tmp/out" -Fc "$tmp/layout.txt" >"$tmp/log" 2>&1 &&
    sed -n 's/.*} AgesSkyConstants;.*Size:[ \t]*\([0-9]*\).*/\1/p' "$tmp/layout.txt")
if [ -z "$want" ] || [ "$got" != "$want" ]; then
    failed=$((failed + 1))
    echo "FAIL constant block size: DXC says '${got}', header says '${want}'"
    head -20 "$tmp/log"
fi

echo "$compiled compiles, $failed failures (constant block $got bytes)"
if [ $failed -eq 0 ] && [ $compiled -gt 0 ]; then
    echo "AGES-PASS sky shaders compile"
else
    echo "AGES-FAIL sky shaders compile"
    exit 1
fi
