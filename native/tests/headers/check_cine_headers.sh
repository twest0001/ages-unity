#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the cine system headers with every compiler and language mode
# the ABI promises (ARCHITECTURE section 2). Run inside ages-build:
#   distrobox enter ages-build -- bash native/tests/headers/check_cine_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/cine_headers_check.c
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/cine/include -fsyntax-only"
fail=0
run() { echo "+ $*"; "$@" || fail=1; }
run gcc -std=c11 $W $T
run g++ -std=c++17 $W -x c++ $T
run clang -std=c11 $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11 $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
# Derived internal header (not part of the public ABI).
E=native/systems/cine/epic/internal
for lang in "gcc -std=c11 -x c" "g++ -std=c++17 -x c++" "clang -std=c11 -x c" "x86_64-w64-mingw32-gcc -std=c11 -x c"; do
  echo "+ $lang <ages_cine_epic.h>"
  printf '#include "ages/epic/ages_cine_epic.h"\nint ages_cine_epic_check(void);\nint ages_cine_epic_check(void) { return 0; }\n' \
    | $lang $W -I$E - || fail=1
done
if [ $fail = 0 ]; then echo "AGES-PASS cine headers"; else echo "AGES-FAIL cine headers"; exit 1; fi
