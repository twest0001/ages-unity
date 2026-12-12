#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile every virtual-texture shader entry point with DXC, to DXIL and SPIR-V.
#   scripts/check_vt_shaders.sh [path-to-dxc]
set -u
cd "$(dirname "$0")/.."
DXC=${1:-$HOME/tools/dxc/bin/dxc}
SRC=Packages/com.twest.ages.vt/ShaderLibrary/Tests/ages_vt_test.hlsl
fail=0
for entry in ps:PSSample ps:PSFeedback vs:VSTable ps:PSTable ps:PSPack; do
    stage=${entry%%:*}
    name=${entry#*:}
    for target in "" "-spirv"; do
        echo "+ $name ${target:-dxil}"
        # shellcheck disable=SC2086
        "$DXC" -T "${stage}_6_0" -E "$name" -WX $target "$SRC" -Fo /dev/null || fail=1
    done
done
python3 scripts/gen_vt_hlsl.py --check || fail=1
if [ $fail = 0 ]; then echo "AGES-PASS vt shaders"; else echo "AGES-FAIL vt shaders"; exit 1; fi
