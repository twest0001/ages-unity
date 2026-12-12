#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-checks the envq contract headers with gcc, clang and MinGW, C11 and C++17,
# and the internal seam header (src/seam.hpp) as C++17.
# Run inside ages-build: distrobox enter ages-build -- bash native/tests/headers/check_envq_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/envq_headers_check.c
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/envq/include -Inative/systems/envq/epic/include -include ages/epic/ages_envq_defs.h -fsyntax-only"
fail=0
run() { echo "+ $*"; "$@" || fail=1; }
run gcc -std=c11 $W $T
run g++ -std=c++17 $W -x c++ $T
run clang -std=c11 $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11 $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
# The internal A/B seam (C++ only), against ages_core.
S="-std=c++17 -Wall -Wextra -Wpedantic -Werror -fno-exceptions -fno-rtti -Inative/include -Inative/core/include -Inative/systems/envq/include -fsyntax-only -x c++ native/systems/envq/src/seam.hpp"
run g++ $S
run clang++ $S
run x86_64-w64-mingw32-g++ $S
if [ $fail -eq 0 ]; then echo "AGES-PASS envq headers"; else echo "AGES-FAIL envq headers"; exit 1; fi
