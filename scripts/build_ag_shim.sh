#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/build_ag_shim.sh [--sanitize]
#   Builds the permanent Unity audio shim AudioPluginAgesGraph for Linux and
#   Windows (MinGW) into Packages/com.twest.ages.audiograph/Plugins/, and runs the
#   fence test. --sanitize also runs the test under clang's thread and address
#   sanitizers. Re-runs itself inside the "ages-build" distrobox when needed.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

need=(gcc g++ x86_64-w64-mingw32-gcc x86_64-w64-mingw32-g++)
[[ ${1:-} != --sanitize ]] || need+=(clang)
for tool in "${need[@]}"; do
    if ! command -v "$tool" >/dev/null; then
        if [[ -n ${AGES_IN_BOX:-} ]]; then echo "build_ag_shim.sh: $tool is missing in ages-build" >&2; exit 1; fi
        exec distrobox enter ages-build -- env AGES_IN_BOX=1 "$ROOT/scripts/build_ag_shim.sh" "$@"
    fi
done

pkg="$ROOT/Packages/com.twest.ages.audiograph"
src="$pkg/Native~"
out="$ROOT/native/out/ag-shim"
mkdir -p "$out" "$pkg/Plugins/Linux/x86_64" "$pkg/Plugins/Windows/x86_64"

inc=(-I"$src/shim" -I"$src/third_party/unity" -I"$ROOT/native/include" -I"$ROOT/native/systems/audiograph/include")
c=(-std=c11 -O2 -ffp-contract=off -Wall -Wextra -Werror -fvisibility=hidden)
# Unity's header is C++ and not warning-clean; our file still is under -Wall.
cxx=(-std=c++17 -O2 -Wall -Werror -fvisibility=hidden -fno-exceptions -fno-rtti -fno-threadsafe-statics)

nice -n 10 gcc "${c[@]}" -fPIC "${inc[@]}" -c "$src/shim/ages_ag_shim.c" -o "$out/shim.o"
nice -n 10 g++ "${cxx[@]}" -fPIC "${inc[@]}" -c "$src/shim/unity_effect.cpp" -o "$out/effect.o"
nice -n 10 gcc -shared -s -Wl,--no-undefined -o "$pkg/Plugins/Linux/x86_64/libAudioPluginAgesGraph.so" \
    "$out/shim.o" "$out/effect.o"

nice -n 10 x86_64-w64-mingw32-gcc "${c[@]}" "${inc[@]}" -c "$src/shim/ages_ag_shim.c" -o "$out/shim.obj"
nice -n 10 x86_64-w64-mingw32-g++ "${cxx[@]}" "${inc[@]}" -c "$src/shim/unity_effect.cpp" -o "$out/effect.obj"
nice -n 10 x86_64-w64-mingw32-gcc -shared -s -static -o "$pkg/Plugins/Windows/x86_64/AudioPluginAgesGraph.dll" \
    "$out/shim.obj" "$out/effect.obj"

needed=$(readelf -d "$pkg/Plugins/Linux/x86_64/libAudioPluginAgesGraph.so" | grep NEEDED || true)
if grep -qvE 'libc\.so|libm\.so|^$' <<<"$needed"; then
    echo "AGES-FAIL ag shim dependencies: $needed" >&2; exit 1
fi

test_flags=(-std=c11 -O2 -ffp-contract=off -Wall -Wextra -Werror "${inc[@]}")
nice -n 10 gcc "${test_flags[@]}" "$src/shim/ages_ag_shim.c" "$src/tests/test_fence.c" -o "$out/test_fence" -lpthread -lm
nice -n 10 "$out/test_fence"

if [[ ${1:-} == --sanitize ]]; then
    for san in thread address,undefined; do
        nice -n 10 clang "${test_flags[@]}" -g "-fsanitize=$san" -fno-sanitize-recover=all \
            "$src/shim/ages_ag_shim.c" "$src/tests/test_fence.c" -o "$out/test_fence_san" -lpthread -lm
        echo "sanitizer: $san"
        nice -n 10 "$out/test_fence_san"
    done
fi
echo "built libAudioPluginAgesGraph.so and AudioPluginAgesGraph.dll"
