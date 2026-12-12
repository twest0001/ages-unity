#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the audiomod contracts with every compiler in ages-build:
# the public C header with gcc/clang/MinGW (C11 and C++17, -Wpadded -Werror), and
# the track seam (am_internal.hpp) as C++17 with -Werror.
# Run:  distrobox enter ages-build -- bash native/tests/headers/check_audiomod_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/audiomod_headers_check.c
I=native/systems/audiomod/src/am_internal.hpp
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/audiomod/include -fsyntax-only"
WI="-Wall -Wextra -Werror -fno-exceptions -fno-rtti -Inative/include -Inative/core/include \
-Inative/systems/audiomod/include -Inative/systems/audiomod -fsyntax-only"
fail=0
run() { echo "--- $*"; "$@" || fail=1; }
run gcc     -std=c11   $W $T
run g++     -std=c++17 $W -x c++ $T
run clang   -std=c11   $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11   $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
run g++     -std=c++17 $WI -x c++ $I
run clang++ -std=c++17 $WI -x c++ $I
run x86_64-w64-mingw32-g++ -std=c++17 $WI -x c++ $I
if [ "$fail" -eq 0 ]; then echo "AGES-PASS audiomod headers"; else echo "AGES-FAIL audiomod headers"; fi
exit "$fail"
