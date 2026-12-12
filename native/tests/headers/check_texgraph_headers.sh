#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the texgraph headers and run the catalogue check. Run inside
# ages-build:  distrobox enter ages-build -- bash native/tests/headers/check_texgraph_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/texgraph_headers_check.c
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/texgraph/include"
fail=0
run() { echo "+ $*"; "$@" || fail=1; }
run gcc -std=c11 $W -fsyntax-only $T
run g++ -std=c++17 $W -fsyntax-only -x c++ $T
run clang -std=c11 $W -fsyntax-only $T
run clang++ -std=c++17 $W -fsyntax-only -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11 $W -fsyntax-only $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -fsyntax-only -x c++ $T
mkdir -p native/out
run gcc -std=c11 -Inative/include -Inative/systems/texgraph/include $T -o native/out/texgraph_catalog_check
run native/out/texgraph_catalog_check
if [ $fail = 0 ]; then echo "AGES-PASS texgraph headers"; else echo "AGES-FAIL texgraph headers"; exit 1; fi
