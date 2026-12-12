#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the gplay contract headers with every compiler in ages-build:
# gcc/clang (C11, C++17) and MinGW (C11, C++17), -Wpadded -Werror.
# Run:  distrobox enter ages-build -- bash native/tests/headers/check_gplay_headers.sh
# Our own code.
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/gplay_headers_check.c
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/gplay/include -Inative/systems/gplay/epic/include -include ages/epic/ages_gplay_defs.h -fsyntax-only"
fail=0
run() { echo "--- $*"; "$@" || fail=1; }
run gcc     -std=c11   $W $T
run g++     -std=c++17 $W -x c++ $T
run clang   -std=c11   $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11   $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
if [ "$fail" -eq 0 ]; then echo "AGES-PASS gplay headers"; else echo "AGES-FAIL gplay headers"; fi
exit "$fail"
