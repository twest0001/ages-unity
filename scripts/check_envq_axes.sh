#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/check_envq_axes.sh [dir]
# The envq port may not assume which axis is up: in native/systems/envq/epic/
# (or `dir`) reading .z, naming a source-engine axis vector or writing a literal
# axis vector needs "// AGES-AXIS-OK: <reason>" on the same line.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
dir="${1:-$ROOT/native/systems/envq/epic}"
if [[ ! -d $dir ]]; then echo "AGES-FAIL envq axes: no folder $dir"; exit 1; fi

zero='-?0(\.0*)?f?'
one='-?1(\.0*)?f?'
sep='[[:space:]]*,[[:space:]]*'
open='[({][[:space:]]*'
shut='[[:space:]]*[})]'
pattern="\\.z\\b|\\.Z\\b|\\bUpVector\\b|\\bZAxisVector\\b"
pattern+="|$open$one$sep$zero$sep$zero$shut"
pattern+="|$open$zero$sep$one$sep$zero$shut"
pattern+="|$open$zero$sep$zero$sep$one$shut"

files=$(find "$dir" -type f \( -name '*.h' -o -name '*.hpp' -o -name '*.c' -o -name '*.cpp' \) | sort)
hits=""
if [[ -n $files ]]; then
    # grep exits 1 when nothing matches.
    hits=$(printf '%s\n' "$files" | xargs -d '\n' grep -nHE "$pattern" | grep -v 'AGES-AXIS-OK:' || true)
fi
if [[ -n $hits ]]; then
    printf '%s\n' "$hits"
    echo "AGES-FAIL envq axes"
    exit 1
fi
echo "AGES-PASS envq axes"
