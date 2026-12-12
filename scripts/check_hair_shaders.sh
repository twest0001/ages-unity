#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# Compile the hair HLSL includes with the pinned DXC, once to DXIL and once to
# SPIR-V, through a small harness that declares the buffers they expect. The
# .shader pass itself needs Unity's include files and is compiled by Unity.
#
#   bash scripts/check_hair_shaders.sh [-v]      (DXC=/path/to/dxc to override)
set -u -o pipefail
cd "$(dirname "$0")/.." || exit 2

DXC=${DXC:-$HOME/tools/dxc/bin/dxc}
PKG=$PWD/Packages/com.twest.ages.hair
VERBOSE=0
[ "${1:-}" = "-v" ] && VERBOSE=1

if [ ! -x "$DXC" ]; then
    echo "no DXC at $DXC"
    echo "AGES-FAIL hair shaders compile"
    exit 1
fi

# Scratch stays in the (ignored) build folder.
mkdir -p native/out || exit 2
tmp=$(mktemp -d native/out/hair_shaders.XXXXXX) || exit 2
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/harness.hlsl" <<'HLSL'
#include "ShaderLibrary/ages_hair_layout.hlsl"

StructuredBuffer<AgesHairPoint> _HairPoints;
StructuredBuffer<AgesHairInterp> _HairInterp;
StructuredBuffer<AgesHairGuideDelta> _HairDeltas;
StructuredBuffer<AgesHairRoot> _HairRoots;
StructuredBuffer<AgesHairTriangle> _HairTriangles;
StructuredBuffer<float3> _HairRestVertices;
StructuredBuffer<float3> _HairVertices;
uint _HairPointsPerGuide;
uint _HairBound;

#include "Shaders/EpicDerived/ages_hair_interpolate.hlsl"
#include "Shaders/EpicDerived/ages_hair_bsdf.hlsl"

float4 Vert(uint id : SV_VertexID) : SV_Position
{
    return float4(AgesHairStrandPoint(id / 8, id), 1);
}

float4 Frag(float4 position : SV_Position, float3 tangent : TEXCOORD0, float3 view : TEXCOORD1) : SV_Target
{
    AgesHairSurface s;
    s.baseColor = 0.2;
    s.roughness = 0.35;
    s.specular = 0.5;
    s.scatter = 1;
    s.backlit = 1;
    s.area = 0;
    return float4(AgesHairShading(s, float3(0, 1, 0), view, tangent, 1, true), 1);
}
HLSL

fails=0
total=0
compile() { # <profile> <entry> [dxc args...]
    local profile=$1 entry=$2
    shift 2
    total=$((total + 1))
    local out
    if out=$("$DXC" -T "$profile" -E "$entry" -I "$PKG" -HV 2021 -Fo "$tmp/out.bin" "$@" "$tmp/harness.hlsl" 2>&1); then
        [ "$VERBOSE" = 1 ] && echo "ok   $profile $entry $*"
    else
        echo "FAIL $profile $entry $*"
        echo "$out"
        fails=$((fails + 1))
    fi
}

for target in "" "-spirv"; do
    compile vs_6_0 Vert $target
    compile ps_6_0 Frag $target
done

if [ "$fails" = 0 ]; then
    echo "AGES-PASS hair shaders compile ($total compiles)"
else
    echo "AGES-FAIL hair shaders compile ($fails of $total)"
    exit 1
fi
