#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# Compile the materials shader library with the pinned DXC, to DXIL and SPIR-V,
# through a stub host adapter. Does not cover the URP adapter or passes.
#
#   bash scripts/check_materials_shaders.sh      (DXC=/path/to/dxc to override)
set -u -o pipefail
cd "$(dirname "$0")/.." || exit 2

DXC=${DXC:-$HOME/tools/dxc/bin/dxc}
LIB=Packages/com.twest.ages.materials/ShaderLibrary
SRC=native/systems/materials/tests/golden/sample_surface.hlsl

if [ ! -x "$DXC" ]; then
    echo "no DXC at $DXC"
    echo "AGES-FAIL materials shaders compile"
    exit 1
fi

fail=0
for target in dxil spirv; do
    flags=()
    [ "$target" = spirv ] && flags=(-spirv)
    "$DXC" -T ps_6_0 -E AgesMatSamplePixel -I "$LIB" "${flags[@]}" -Fo /dev/null "$SRC" || fail=1
done

if [ "$fail" = 0 ]; then echo "AGES-PASS materials shaders compile"; else echo "AGES-FAIL materials shaders compile"; fi
exit "$fail"
