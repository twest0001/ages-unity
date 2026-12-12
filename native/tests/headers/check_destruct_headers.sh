#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the destruct headers with every compiler and language mode the ABI
# promises. Run inside ages-build:
#   distrobox enter ages-build -- bash native/tests/headers/check_destruct_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/destruct_headers_check.c
S=native/systems/destruct
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -I$S/include -I$S/src -fsyntax-only"
fail=0
run() { echo "+ $*"; "$@" || fail=1; }
run gcc -std=c11 $W $T
run g++ -std=c++17 $W -x c++ $T
run clang -std=c11 $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11 $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
# The internal epic header (C++ only; its structs are not ABI, so no -Wpadded).
E="-Wall -Wextra -Werror -Inative/include -Inative/core/include -I$S/include -I$S/epic/internal -fsyntax-only -x c++ -"
for cxx in g++ clang++ x86_64-w64-mingw32-g++; do
    echo "+ $cxx (epic header)"
    echo '#include "ages/epic/ages_destruct_epic.h"' | $cxx -std=c++17 $E || fail=1
done
if [ $fail = 0 ]; then echo "AGES-PASS destruct headers"; else echo "AGES-FAIL destruct headers"; exit 1; fi
