#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the animation contract headers with every compiler in ages-build:
# gcc/clang (C11, C++17) and MinGW (C11, C++17), -Wpadded -Werror. The derived
# settings headers are compiled through each system's tests/contract_check.c.
# Run:  distrobox enter ages-build -- bash native/tests/headers/check_anim_headers.sh
# Our own code.
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/anim_headers_check.c
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/anim/include \
-Inative/systems/retarget/include -Inative/systems/motion/include -fsyntax-only"
fail=0
run() { echo "--- $*"; "$@" || fail=1; }
run gcc     -std=c11   $W $T
run g++     -std=c++17 $W -x c++ $T
run clang   -std=c11   $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11   $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
for sys in retarget motion; do
    C=native/systems/$sys/tests/contract_check.c
    E="$W -Inative/systems/$sys/epic/include"
    run gcc     -std=c11   $E $C
    run g++     -std=c++17 $E -x c++ $C
    run clang   -std=c11   $E $C
    run clang++ -std=c++17 $E -x c++ $C
    run x86_64-w64-mingw32-gcc -std=c11   $E $C
    run x86_64-w64-mingw32-g++ -std=c++17 $E -x c++ $C
done
if [ "$fail" -eq 0 ]; then echo "AGES-PASS anim headers"; else echo "AGES-FAIL anim headers"; fi
exit "$fail"
