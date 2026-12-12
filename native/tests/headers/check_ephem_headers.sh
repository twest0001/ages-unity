#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the ephem headers with every compiler and language mode the ABI
# promises (ARCHITECTURE section 2). Run inside ages-build:
#   distrobox enter ages-build -- bash native/tests/headers/check_ephem_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/ephem_headers_check.c
W="-Wall -Wextra -Wpedantic -Werror -Inative/include -Inative/systems/ephem/include -fsyntax-only"
fail=0
run() { echo "+ $*"; "$@" || fail=1; }
run gcc -std=c11 -Wpadded $W $T
run g++ -std=c++17 -Wpadded $W -x c++ $T
run clang -std=c11 -Wpadded $W $T
run clang++ -std=c++17 -Wpadded $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11 -Wpadded $W $T
run x86_64-w64-mingw32-g++ -std=c++17 -Wpadded $W -x c++ $T
# The derived internal header: not part of the ABI, so padding is allowed.
E=native/systems/ephem/epic/internal
TMP=$(mktemp -d "${XDG_CACHE_HOME:-$HOME/.cache}/ephem-headers.XXXXXX"); C=$TMP/ages_ephem_epic_check.c
printf '#include "ages/epic/ages_ephem_epic.h"\nint ages_ephem_epic_check(void);\nint ages_ephem_epic_check(void) { return 0; }\n' > "$C"
run gcc -std=c11 $W -I$E "$C"
run g++ -std=c++17 $W -I$E -x c++ "$C"
run clang -std=c11 $W -I$E "$C"
run x86_64-w64-mingw32-gcc -std=c11 $W -I$E "$C"
rm -f "$C"; rmdir "$TMP"
if [ $fail = 0 ]; then echo "AGES-PASS ephem headers"; else echo "AGES-FAIL ephem headers"; exit 1; fi
