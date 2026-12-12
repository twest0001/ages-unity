#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the vt system headers with every compiler and language mode the
# ABI promises (ARCHITECTURE section 2). Run inside ages-build:
#   distrobox enter ages-build -- bash native/tests/headers/check_vt_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/vt_headers_check.c
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/vt/include -fsyntax-only"
fail=0
run() { echo "+ $*"; "$@" || fail=1; }
run gcc -std=c11 $W $T
run g++ -std=c++17 $W -x c++ $T
run clang -std=c11 $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11 $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
# Derived internal header: C11 and C++17 too (not part of the public ABI).
# Without -Wpadded: it holds plain internal structs with pointers.
E=native/systems/vt/epic/internal
W="-Wall -Wextra -Wpedantic -Werror -Inative/include -Inative/systems/vt/include -I$E -fsyntax-only"
H='#include "ages/epic/ages_vt_epic.h"'
run gcc -std=c11 $W -x c - <<<"$H"
run g++ -std=c++17 $W -x c++ - <<<"$H"
run clang -std=c11 $W -x c - <<<"$H"
run x86_64-w64-mingw32-gcc -std=c11 $W -x c - <<<"$H"
if [ $fail = 0 ]; then echo "AGES-PASS vt headers"; else echo "AGES-FAIL vt headers"; exit 1; fi
