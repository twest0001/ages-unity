#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the physanim contract headers with gcc, clang (C11, C++17) and
# MinGW, -Wpadded -Werror for the public one; then the derived internal header.
# Run:  distrobox enter ages-build -- bash native/tests/headers/check_physanim_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/physanim_headers_check.c
X=native/systems/physanim/tests/headers/physanim_epic_headers_check.cpp
I="-Inative/include -Inative/core/include -Inative/systems/phys/include -Inative/systems/physanim/include"
W="-Wall -Wextra -Wpedantic -Wpadded -Werror $I -fsyntax-only"
WX="-Wall -Wextra -Werror $I -Inative/systems/physanim/epic/internal -fno-exceptions -fno-rtti -fsyntax-only"
fail=0
run() { echo "--- $*"; "$@" || fail=1; }
run gcc     -std=c11   $W $T
run g++     -std=c++17 $W -x c++ $T
run clang   -std=c11   $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11   $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
run g++     -std=c++17 $WX $X
run clang++ -std=c++17 $WX $X
run x86_64-w64-mingw32-g++ -std=c++17 $WX $X
if [ "$fail" -eq 0 ]; then echo "AGES-PASS physanim headers"; else echo "AGES-FAIL physanim headers"; fi
exit "$fail"
