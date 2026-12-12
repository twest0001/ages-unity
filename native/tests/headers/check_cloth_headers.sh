#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the cloth contract headers with every compiler in ages-build:
# gcc/clang (C11, C++17) and MinGW (C11, C++17), -Wpadded -Werror, for both the
# public header and the derived config header; then the internal C++ contract
# headers (C++17 only).
# Run:  distrobox enter ages-build -- bash native/tests/headers/check_cloth_headers.sh
# Our own code.
set -u
cd "$(dirname "$0")/../../.."
T=native/systems/cloth/tests/headers/cloth_headers_check.c
X=native/systems/cloth/tests/headers/cloth_epic_headers_check.cpp
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/cloth/include -Inative/systems/cloth/epic/include -fsyntax-only"
WX="-Wall -Wextra -Werror -Inative/include -Inative/core/include -Inative/systems/cloth/include -Inative/systems/cloth/epic/include -fno-exceptions -fno-rtti -fsyntax-only"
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
if [ "$fail" -eq 0 ]; then echo "AGES-PASS cloth headers"; else echo "AGES-FAIL cloth headers"; fi
exit "$fail"
