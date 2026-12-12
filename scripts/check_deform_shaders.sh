#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile cooked deformer kernels (*.compute under the given folder, e.g. a
# project's Generated/) with DXC. A broken kernel must fail first, or a pass
# means nothing.
#   scripts/check_deform_shaders.sh <folder> [dxc]
set -u
dir=${1:?usage: check_deform_shaders.sh <folder> [dxc]}
dxc=${2:-$HOME/tools/dxc/bin/dxc}
[ -x "$dxc" ] || { echo "AGES-FAIL deform shaders: no dxc at $dxc"; exit 1; }
tmp=$(mktemp -d "${XDG_CACHE_HOME:-$HOME/.cache}/ages-deform-shaders.XXXXXX")
printf '[numthreads(1,1,1)] void AgesMain() { not_declared = 1; }\n' > "$tmp/broken.hlsl"
compile() { "$dxc" -T cs_6_0 -E AgesMain -Fo "$tmp/out.dxil" -x hlsl "$1"; }
if compile "$tmp/broken.hlsl" >/dev/null 2>&1; then
    echo "AGES-FAIL deform shaders: the broken kernel compiled"; rm -rf "$tmp"; exit 1
fi
count=0 fail=0
while IFS= read -r -d '' file; do
    count=$((count + 1))
    compile "$file" || { echo "failed: $file"; fail=1; }
done < <(find "$dir" -name '*.compute' -print0)
rm -rf "$tmp"
if [ $count = 0 ]; then echo "AGES-FAIL deform shaders: no .compute files in $dir"; exit 1; fi
if [ $fail = 0 ]; then echo "AGES-PASS deform shaders ($count)"; else echo "AGES-FAIL deform shaders"; exit 1; fi
