#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Static checks of the post shaders that need no Unity: generated constants are
# current, and every derived file carries its header. Compilation is checked by
# Ages.Post.Editor.AgesPostValidators.RunAll.
set -u
cd "$(dirname "$0")/.."
P=Packages/com.twest.ages.post
fail=0
python3 -I scripts/gen_post_hlsl.py --check || fail=1
for f in "$P"/Shaders/EpicDerived/*.hlsl; do
  grep -q '^// AGES: derived from Unreal Engine 5.9.0' "$f" && grep -q 'Copyright Epic Games' "$f" ||
    { echo "missing derived-file header: $f"; fail=1; }
done
if [ $fail = 0 ]; then echo "AGES-PASS post shaders (static)"; else echo "AGES-FAIL post shaders (static)"; exit 1; fi
