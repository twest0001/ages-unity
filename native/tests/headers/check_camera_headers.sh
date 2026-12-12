#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the camera system headers with every compiler and language mode
# the ABI promises (ARCHITECTURE section 2). Run inside ages-build:
#   distrobox enter ages-build -- bash native/tests/headers/check_camera_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/camera_headers_check.c
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/camera/include -fsyntax-only"
fail=0
run() { echo "+ $*"; "$@" || fail=1; }
run gcc -std=c11 $W $T
run g++ -std=c++17 $W -x c++ $T
run clang -std=c11 $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11 $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
# Derived internal header: padding is not part of any ABI there.
E=native/systems/camera/epic/internal
D="-Wall -Wextra -Wpedantic -Werror -Inative/include -Inative/systems/camera/include -I$E -fsyntax-only"
H=$E/ages/epic/ages_camera_epic.h
run gcc -std=c11 $D -x c -include $H /dev/null
run g++ -std=c++17 $D -x c++ -include $H /dev/null
if [ $fail = 0 ]; then echo "AGES-PASS camera headers"; else echo "AGES-FAIL camera headers"; exit 1; fi
