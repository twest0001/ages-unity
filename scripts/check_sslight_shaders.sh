#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# Compile every sslight compute kernel with the pinned DXC, to DXIL and SPIR-V,
# and check that DXC's constant block has the size the C header asserts.
#
#   bash scripts/check_sslight_shaders.sh [-v]     (DXC=/path/to/dxc to override)
#
# Kernels are the "#pragma kernel" lines of the package's *.compute files. Each is
# also built with the optional defines in VARIANTS.
set -u -o pipefail
cd "$(dirname "$0")/.." || exit 2

DXC=${DXC:-$HOME/tools/dxc/bin/dxc}
PKG=Packages/com.twest.ages.sslight
VARIANTS=("" "AGES_SSLIGHT_MOTION_VECTORS=1" "AGES_SSLIGHT_BEND_EARLY_OUT=1")
VERBOSE=0
[ "${1:-}" = "-v" ] && VERBOSE=1

if [ ! -x "$DXC" ]; then
    echo "no DXC at $DXC"
    echo "AGES-FAIL sslight shaders compile"
    exit 1
fi

tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
compiled=0
failed=0

while IFS= read -r file; do
    while read -r entry; do
        for variant in "${VARIANTS[@]}"; do
            for target in dxil spirv; do
                flags=()
                [ "$target" = spirv ] && flags=(-spirv -fspv-target-env=vulkan1.1)
                [ -n "$variant" ] && flags+=(-D "$variant")
                compiled=$((compiled + 1))
                if ! "$DXC" -T cs_6_0 -E "$entry" -HV 2018 -WX "${flags[@]}" "$file" -Fo "$tmp/out" >"$tmp/log" 2>&1; then
                    failed=$((failed + 1))
                    echo "FAIL $file $entry ($target) $variant"
                    sed 's/^/    /' "$tmp/log" | head -40
                elif [ $VERBOSE = 1 ]; then
                    echo "ok   $file $entry ($target) $variant"
                fi
            done
        done
    done < <(tr -d '\r' <"$file" | sed -n 's/^#pragma kernel[ \t]\{1,\}\([A-Za-z0-9_]*\).*/\1/p')
done < <(find "$PKG/Shaders" -name '*.compute' | sort)

cat >"$tmp/layout.hlsl" <<'HLSL'
#include "ages_sslight_constants.hlsl"
RWStructuredBuffer<uint4> Out;
[numthreads(1, 1, 1)]
void LayoutCS() { Out[0] = AgesSS_SssInfo; }
HLSL
got=$("$DXC" -T cs_6_0 -E LayoutCS -HV 2018 -WX -I "$PKG/ShaderLibrary" "$tmp/layout.hlsl" -Fo "$tmp/out" -Fc "$tmp/layout.txt" >"$tmp/log" 2>&1 &&
    sed -n 's/.*} AgesSslight;.*Size:[ \t]*\([0-9]*\).*/\1/p' "$tmp/layout.txt")
want=$(sed -n 's/^AGES_ASSERT_SIZE(ages_sslight_gpu_constants, \([0-9]*\));.*/\1/p' native/systems/sslight/include/ages/ages_sslight.h)
if [ -z "$want" ] || [ "$got" != "$want" ]; then
    failed=$((failed + 1))
    echo "FAIL constant block size: DXC says '${got}', header says '${want}'"
    head -20 "$tmp/log"
fi

echo "$compiled compiles, $failed failures (constant block $got bytes)"
if [ $failed -eq 0 ] && [ $compiled -gt 0 ]; then
    echo "AGES-PASS sslight shaders compile"
else
    echo "AGES-FAIL sslight shaders compile"
    exit 1
fi
