#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the move contract headers with every compiler in ages-build:
# gcc/clang (C11, C++17) and MinGW (C11, C++17), -Wpadded -Werror. Then, when
# scripts/gen_bindings.py is present (dev/ages-fs-C-unity) or GEN_BINDINGS
# points to it, parse both headers with it and compile and run its layout dump.
# Run:  distrobox enter ages-build -- bash native/tests/headers/check_move_headers.sh
# Our own code.
set -u
cd "$(dirname "$0")/../../.."
T=native/systems/move/tests/contract_check.c
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/move/include \
-Inative/systems/move/epic/include -fsyntax-only"
fail=0
run() { echo "--- $*"; "$@" || fail=1; }
run gcc     -std=c11   $W $T
run g++     -std=c++17 $W -x c++ $T
run clang   -std=c11   $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11   $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
GB="${GEN_BINDINGS:-scripts/gen_bindings.py}"
if [ -f "$GB" ]; then
    OUT="${TMPDIR:-/tmp}/ages_move_layout"
    mkdir -p "$OUT"
    run python3 native/tests/headers/parse_move_headers.py "$GB" "$OUT"
    run gcc -std=c11 -Wall -Werror -Inative/include -Inative/systems/move/include \
        -Inative/systems/move/epic/include -Inative/include/ages -Inative/systems/move/include/ages \
        -Inative/systems/move/epic/include/ages/epic "$OUT/layout_dump.c" -o "$OUT/layout_dump"
    run "$OUT/layout_dump" > "$OUT/layout.txt"
    echo "layout entries: $(wc -l < "$OUT/layout.txt")"
else
    echo "(gen_bindings.py not found: parse step skipped)"
fi
if [ "$fail" -eq 0 ]; then echo "AGES-PASS move headers"; else echo "AGES-FAIL move headers"; fi
exit "$fail"
