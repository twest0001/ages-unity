#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the music contracts with every compiler in ages-build: the public
# header as C11 and C++17 (-Wpadded -Werror), the sampler seam (synth.h) as C++17.
# Run:  distrobox enter ages-build -- bash native/tests/headers/check_music_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/music_headers_check.c
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/music/include -fsyntax-only"
WI="-Wall -Wextra -Werror -fno-exceptions -fno-rtti -Inative/include -Inative/systems/music/include \
-Inative/systems/music -x c++ -fsyntax-only"
fail=0
run() { echo "--- $*"; "$@" || fail=1; }
run gcc     -std=c11   $W $T
run g++     -std=c++17 $W -x c++ $T
run clang   -std=c11   $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11   $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
run g++     -std=c++17 $WI native/systems/music/src/synth.h
run clang++ -std=c++17 $WI native/systems/music/src/synth.h
run x86_64-w64-mingw32-g++ -std=c++17 $WI native/systems/music/src/synth.h
if [ "$fail" -eq 0 ]; then echo "AGES-PASS music headers"; else echo "AGES-FAIL music headers"; fi
exit "$fail"
