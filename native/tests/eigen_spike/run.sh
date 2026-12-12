#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Eigen link spike: build and run, then print what the library needs.
#   distrobox enter ages-build -- bash native/tests/eigen_spike/run.sh [g++|clang++|x86_64-w64-mingw32-g++]
# With MinGW the DLL is only linked and its imports listed.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$(cd "$here/../.." && pwd)
cxx=${1:-g++}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

inc=(-I "$native/include" -I "$native/core/include" -I "$native/portcore/include"
     -isystem "$native/third_party/eigen")
flags=(-std=c++17 -O2 -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -ffp-contract=off -fno-math-errno
       -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -Wextra -Werror -DEIGEN_MPL2_ONLY -DEIGEN_NO_DEBUG)
link=(-shared -nostdlib++ -static-libgcc -Wl,-z,defs -Wl,--exclude-libs,ALL)
# -Walloc-size-larger-than is a GCC false positive inside Eigen once inlined.
[[ $cxx == *clang* ]] || flags+=(-fno-gnu-unique -Wno-alloc-size-larger-than)
if [[ $cxx == *mingw* ]]; then
    flags+=(-D__USE_MINGW_ANSI_STDIO=1)
    link=(-shared -nostdlib++ -static-libgcc)
fi

objs=()
for src in "$here/spike.cpp" "$native/portcore/src/runtime.cpp" "$native/portcore/src/cxxabi_stubs.cpp" "$native"/core/src/*.cpp; do
    obj="$out/$(basename "$src" .cpp).o"
    "$cxx" "${flags[@]}" "${inc[@]}" -c "$src" -o "$obj"
    objs+=("$obj")
done
if [[ $cxx == *mingw* ]]; then
    "$cxx" "${flags[@]}" "${link[@]}" "${objs[@]}" -o "$out/eigen_spike.dll"
    echo "--- DLL imports"; "${cxx%g++}objdump" -p "$out/eigen_spike.dll" | grep 'DLL Name'
    echo "AGES-PASS eigen spike (link only)"
    exit 0
fi
"$cxx" "${flags[@]}" "${link[@]}" "${objs[@]}" -o "$out/libeigen_spike.so" -lm
"$cxx" -std=c++17 -O1 "${inc[@]}" "$here/spike_main.cpp" -o "$out/spike_main" -ldl

echo "--- NEEDED"; readelf -d "$out/libeigen_spike.so" | grep NEEDED
echo "--- undefined symbols"; nm -u -C "$out/libeigen_spike.so" | awk '{$1=$1};1'
echo "--- std::, operator new/delete or __cxa_ left undefined (expect only __cxa_finalize)"
nm -u -C "$out/libeigen_spike.so" | grep -E 'std::|operator new|operator delete|__cxa_|_Zn|_Zd' || true
echo "--- static constructors, guards, unique symbols (expect none)"
nm -C "$out/libeigen_spike.so" | grep -E '_GLOBAL__sub_I|__cxa_guard|__cxa_atexit| u ' || true
"$out/spike_main" "$out/libeigen_spike.so"
