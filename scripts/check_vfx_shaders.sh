#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# Compile the vfx compute kernels with the pinned DXC, once to DXIL and once to
# SPIR-V. The draw shaders include URP headers and are checked by Unity instead.
#   bash scripts/check_vfx_shaders.sh      (DXC=/path/to/dxc to override)
set -u -o pipefail
cd "$(dirname "$0")/.." || exit 2

DXC=${DXC:-$HOME/tools/dxc/bin/dxc}
FILE=Packages/com.twest.ages.vfx/Shaders/Unity/Resources/AgesVfxSimulate.compute

if [ ! -x "$DXC" ]; then
    echo "no DXC at $DXC"
    echo "AGES-FAIL vfx shaders compile"
    exit 1
fi

fail=0
out=$(mktemp) || exit 2
trap 'rm -f "$out"' EXIT
for entry in AgesVfxSimulate AgesVfxSimulateMesh; do
    "$DXC" -T cs_6_0 -E "$entry" -I . -Fo "$out" "$FILE" || { echo "  failed: $entry (dxil)"; fail=1; }
    "$DXC" -T cs_6_0 -E "$entry" -I . -spirv -fvk-use-dx-layout -Fo "$out" "$FILE" || { echo "  failed: $entry (spirv)"; fail=1; }
done
if [ $fail = 0 ]; then echo "AGES-PASS vfx shaders compile"; else echo "AGES-FAIL vfx shaders compile"; exit 1; fi
