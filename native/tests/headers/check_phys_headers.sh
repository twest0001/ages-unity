#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the phys contract headers with every compiler in ages-build:
# gcc/clang (C11, C++17) and MinGW (C11, C++17), -Wpadded -Werror; then the
# derived internal C++ contract headers (C++17 only).
# When the move system's header is present (native/systems/move/include, or
# AGES_MOVE_INCLUDE=<dir>), also checks the character query provider layout.
# Run:  distrobox enter ages-build -- bash native/tests/headers/check_phys_headers.sh
# Our own code.
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/phys_headers_check.c
X=native/tests/headers/phys_epic_headers_check.cpp
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/phys/include -fsyntax-only"
WX="-Wall -Wextra -Werror -Inative/include -Inative/core/include -Inative/systems/phys/include -Inative/systems/phys/epic/include -fno-exceptions -fno-rtti -fsyntax-only"
fail=0
run() { echo "--- $*"; "$@" || fail=1; }
run gcc     -std=c11   $W $T
run g++     -std=c++17 $W -x c++ $T
run clang   -std=c11   $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11   $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
if [ -f "$X" ]; then
  run g++     -std=c++17 $WX $X
  run clang++ -std=c++17 $WX $X
  run x86_64-w64-mingw32-g++ -std=c++17 $WX $X
fi
M=native/tests/headers/phys_move_compat_check.c
MI="${AGES_MOVE_INCLUDE:-native/systems/move/include}"
if [ -f "$MI/ages/ages_move.h" ]; then
  WM="-Wall -Wextra -Wpedantic -Werror -Inative/include -I${AGES_MOVE_INCLUDE_EXTRA:-native/include} -Inative/systems/phys/include -I$MI -fsyntax-only"
  run gcc     -std=c11   $WM $M
  run clang++ -std=c++17 $WM -x c++ $M
  run x86_64-w64-mingw32-gcc -std=c11 $WM $M
else
  echo "--- skip phys/move provider layout check (no $MI/ages/ages_move.h)"
fi
if [ "$fail" -eq 0 ]; then echo "AGES-PASS phys headers"; else echo "AGES-FAIL phys headers"; fi
exit "$fail"
