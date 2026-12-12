#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the materials headers with every compiler and language mode the
# ABI promises (ARCHITECTURE section 2). Run inside ages-build:
#   distrobox enter ages-build -- bash native/tests/headers/check_materials_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/materials_headers_check.c
I="-Inative/include -Inative/systems/materials/include"
W="-Wall -Wextra -Wpedantic -Wpadded -Werror $I -fsyntax-only"
fail=0
run() { echo "+ $*"; "$@" || fail=1; }
run gcc -std=c11 $W $T
run g++ -std=c++17 $W -x c++ $T
run clang -std=c11 $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11 $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
# The internal IR seam: C++17, without -Wpadded (not part of the ABI).
run g++ -std=c++17 -Wall -Wextra -Werror $I -fsyntax-only -x c++ native/systems/materials/include/ages/materials/ir.hpp
if [ $fail = 0 ]; then echo "AGES-PASS materials headers"; else echo "AGES-FAIL materials headers"; exit 1; fi
