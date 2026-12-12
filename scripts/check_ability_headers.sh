#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile-check the ability-system contract headers (ages_tags, ages_ability,
# ages_ability_calc and their epic/ defs) as C11 and C++17 with gcc, clang and
# MinGW, -Wall -Wextra -Werror -pedantic -Wpadded. Each header is compiled alone
# (self-contained) and all together. Run inside the ages-build container:
#   distrobox enter ages-build -- scripts/check_ability_headers.sh
# Prints AGES-PASS / AGES-FAIL.
set -u
cd "$(dirname "$0")/.."
INC=(-Inative/include -Inative/epic/tags/include -Inative/systems/ability/epic/include)
HDRS=()
for h in ages/ages_tags.h ages/epic/ages_tags_defs.h ages/ages_ability.h ages/ages_ability_calc.h ages/epic/ages_ability_defs.h; do
  for d in native/include native/epic/tags/include native/systems/ability/epic/include; do
    [ -f "$d/$h" ] && HDRS+=("$h")
  done
done
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
fail=0
WARN=(-Wall -Wextra -Werror -pedantic -Wpadded -Wno-unused-function)
run() { # compiler std lang file
  if ! "$1" -std="$2" -x "$3" "${INC[@]}" "${WARN[@]}" -fsyntax-only "$4" 2>"$tmp/err"; then
    echo "AGES-FAIL $1 $2 $4"; cat "$tmp/err"; fail=1
  fi
}
all="$tmp/all.c"; : > "$all"
for h in "${HDRS[@]}"; do
  f="$tmp/$(echo "$h" | tr '/.' '__').c"
  printf '#include "%s"\n#include "%s"\nint ages_header_check_%s;\n' "$h" "$h" "$(basename "$f" .c)" > "$f"
  echo "#include \"$h\"" >> "$all"
  for cc in gcc clang x86_64-w64-mingw32-gcc; do
    run "$cc" c11 c "$f"
  done
  for cxx in g++ clang++ x86_64-w64-mingw32-g++; do
    run "$cxx" c++17 c++ "$f"
  done
done
echo "int ages_header_check_all;" >> "$all"
for cc in gcc clang x86_64-w64-mingw32-gcc; do run "$cc" c11 c "$all"; done
for cxx in g++ clang++ x86_64-w64-mingw32-g++; do run "$cxx" c++17 c++ "$all"; done
if [ $fail -eq 0 ]; then echo "AGES-PASS ability headers: ${#HDRS[@]} headers x 6 compilers"; else echo "AGES-FAIL ability headers"; fi
exit $fail
