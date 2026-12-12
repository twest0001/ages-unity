#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the face rig system headers with every compiler and language mode
# the ABI promises (ARCHITECTURE section 2). Run inside ages-build:
#   distrobox enter ages-build -- bash native/tests/headers/check_facerig_headers.sh
set -u
cd "$(dirname "$0")/../../.."
T=native/tests/headers/facerig_headers_check.c
W="-Wall -Wextra -Wpedantic -Wpadded -Werror -Inative/include -Inative/systems/facerig/include -fsyntax-only"
fail=0
run() { echo "+ $*"; "$@" || fail=1; }
run gcc -std=c11 $W $T
run g++ -std=c++17 $W -x c++ $T
run clang -std=c11 $W $T
run clang++ -std=c++17 $W -x c++ $T
run x86_64-w64-mingw32-gcc -std=c11 $W $T
run x86_64-w64-mingw32-g++ -std=c++17 $W -x c++ $T
# Derived internal header: C11 and C++17 too (not part of the public ABI).
E=native/systems/facerig/epic/internal
mkdir -p native/out; TMP=$(mktemp -d native/out/facerig_headers.XXXXXX); C=$TMP/ages_facerig_epic_check.c
if [ -f "$E/ages/epic/ages_facerig_epic.h" ]; then
  printf '#include "ages/epic/ages_facerig_epic.h"\nint ages_facerig_epic_check(void);\nint ages_facerig_epic_check(void) { return 0; }\n' > $C
  run gcc -std=c11 $W -I$E $C
  run g++ -std=c++17 $W -I$E -x c++ $C
  run clang -std=c11 $W -I$E $C
  run x86_64-w64-mingw32-gcc -std=c11 $W -I$E $C
fi
if [ $fail = 0 ]; then echo "AGES-PASS facerig headers"; else echo "AGES-FAIL facerig headers"; exit 1; fi
