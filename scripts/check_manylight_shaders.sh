#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# Compile the manylight sampling, resolve and light-history kernels with the
# pinned DXC, to DXIL and SPIR-V, with a stub in place of the URP surface
# loader. Kernels that need URP includes are checked by the Unity import.
#
#   bash scripts/check_manylight_shaders.sh   (DXC=/path/to/dxc to override)
set -u -o pipefail
cd "$(dirname "$0")/.." || exit 2

DXC=${DXC:-$HOME/tools/dxc/bin/dxc}
PKG=Packages/com.twest.ages.manylight
if [ ! -x "$DXC" ]; then
    echo "no DXC at $DXC"
    echo "AGES-FAIL manylight shaders compile"
    exit 1
fi

tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
root=$PWD/$PKG

# $1 wrapper name, $2 kernel source under Shaders/EpicDerived/Sampling
wrap() {
    cat >"$tmp/$1.hlsl" <<WRAP
#include "$root/ShaderLibrary/ages_manylight_surface.hlsl"
AgesMLSurface AgesMLLoadSurface(uint2 pixel)
{
    AgesMLSurface s = (AgesMLSurface)0;
    s.positionCr = float3(pixel, 1.0);
    s.viewDepth = 1.0;
    s.normal = float3(0.0, 0.0, 1.0);
    s.roughness = 0.5;
    s.diffuseColor = 0.5;
    s.f0 = 0.04;
    s.layerMask = 0xFFFFu;
    s.valid = true;
    return s;
}
#include "$root/Shaders/EpicDerived/Sampling/$2"
WRAP
}
wrap sample AgesMLSampleLights.hlsl
wrap resolve AgesMLResolve.hlsl
wrap history AgesMLLightHistory.hlsl

compiled=0
failed=0
compile() { # wrapper entry
    local target
    for target in dxil spirv; do
        local flags=()
        [ "$target" = spirv ] && flags=(-spirv -fspv-target-env=vulkan1.1)
        compiled=$((compiled + 1))
        if ! "$DXC" -T cs_6_0 -E "$2" -HV 2018 -WX "${flags[@]}" "$tmp/$1.hlsl" -Fo "$tmp/out" >"$tmp/log" 2>&1; then
            failed=$((failed + 1))
            echo "FAIL $2 ($target)"
            sed 's/^/    /' "$tmp/log" | head -40
        fi
    done
}
compile sample SampleLights
compile resolve Resolve
compile history UpdateLightHash
compile history FilterLightHash

# DXC's view of the constant block must match the size the C header asserts.
cat >"$tmp/layout.hlsl" <<WRAP
#include "$root/ShaderLibrary/ages_manylight_constants.hlsl"
RWStructuredBuffer<uint4> Out;
[numthreads(1, 1, 1)]
void LayoutCS() { Out[0] = AgesML_Hash; }
WRAP
got=$("$DXC" -T cs_6_0 -E LayoutCS -HV 2018 -WX "$tmp/layout.hlsl" -Fo "$tmp/out" -Fc "$tmp/layout.txt" >"$tmp/log" 2>&1 &&
    sed -n 's/.*} AgesManyLightConstants;.*Size:[ \t]*\([0-9]*\).*/\1/p' "$tmp/layout.txt")
if [ "$got" != 416 ]; then
    failed=$((failed + 1))
    echo "FAIL constant block size: DXC says '${got}', the header says 416"
    head -20 "$tmp/log"
fi

echo "$compiled compiles, $failed failures"
if [ $failed -eq 0 ]; then
    echo "AGES-PASS manylight shaders compile"
else
    echo "AGES-FAIL manylight shaders compile"
    exit 1
fi
