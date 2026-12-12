#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the input system headers with every compiler and language mode
# the ABI promises (ARCHITECTURE section 2). Run inside ages-build:
#   distrobox enter ages-build -- bash native/tests/headers/check_input_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/input_headers_check.c
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/input/include -fsyntax-only"
fail=0
run() { echo "+ $*"; "$@" || fail=1; }
run gcc -std=c11 $W $T
run g++ -std=c++17 $W -x c++ $T
run clang -std=c11 $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11 $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
# The derived internal header is C++ only and not part of the ABI (no -Wpadded).
E="-std=c++17 -Wall -Wextra -Werror -Inative/include -Inative/core/include -Inative/systems/input/include -Inative/systems/input -fsyntax-only"
C='#include "epic/internal/ages/epic/ages_input_epic.h"'
for cxx in g++ clang++ x86_64-w64-mingw32-g++; do
  echo "+ $cxx $E (derived header)"
  printf '%s\n' "$C" | $cxx $E -x c++ - || fail=1
done
if [ $fail = 0 ]; then echo "AGES-PASS input headers"; else echo "AGES-FAIL input headers"; exit 1; fi
