#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/build.sh [linux|windows|all] [debug|release] [--install]
#   Default: linux release. Output goes to native/out/<preset>/.
#   --install also copies the libraries into the Unity-facing packages that exist
#   (Packages/com.twest.ages*/Plugins/<os>/x86_64/), stripped of symbols and debug
#   info, then fails if any shipped binary holds a build machine path
#   (scripts/check_package_paths.sh). It also runs scripts/build_ag_shim.sh, so the
#   audio graph shim is rebuilt with the libraries.
# Re-runs itself inside the "ages-build" distrobox when the tools are missing.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

target=linux config=release install=0
for arg in "$@"; do
    case "$arg" in
        linux|windows|all) target=$arg ;;
        debug|release) config=$arg ;;
        --install) install=1 ;;
        *) echo "usage: $0 [linux|windows|all] [debug|release] [--install]" >&2; exit 2 ;;
    esac
done

need=(cmake ninja)
if [[ $target != windows ]]; then
    if [[ $config == debug ]]; then need+=(clang clang++); else need+=(gcc g++); fi
fi
[[ $target == linux ]] || need+=(x86_64-w64-mingw32-gcc x86_64-w64-mingw32-g++)
((install)) && need+=(python3 strings)
((install)) && [[ $target != windows ]] && need+=(strip)
((install)) && [[ $target != linux ]] && need+=(x86_64-w64-mingw32-strip)
for tool in "${need[@]}"; do
    if ! command -v "$tool" >/dev/null; then
        if [[ -n ${AGES_IN_BOX:-} ]]; then echo "build.sh: $tool is missing in ages-build" >&2; exit 1; fi
        exec distrobox enter ages-build -- env AGES_IN_BOX=1 "$ROOT/scripts/build.sh" "$@"
    fi
done

# Wait out a hot CPU: pause above 95 C, resume below 90 C.
tctl() {
    local d
    for d in /sys/class/hwmon/hwmon*; do
        if [[ $(cat "$d/name" 2>/dev/null) == k10temp ]]; then
            echo $(($(cat "$d/temp1_input") / 1000))
            return
        fi
    done
    echo 0
}
wait_cool() {
    if (($(tctl) > 95)); then
        echo "build.sh: CPU at $(tctl) C, waiting until below 90 C"
        while (($(tctl) >= 90)); do sleep 15; done
    fi
}

presets=()
[[ $target == windows ]] || presets+=("linux-$config")
[[ $target == linux ]] || presets+=("win-$config")

cd "$ROOT/native"
for preset in "${presets[@]}"; do
    wait_cool
    cmake --preset "$preset"
    nice -n 10 cmake --build --preset "$preset"

    ((install)) || continue
    if [[ $preset == win-* ]]; then os=Windows pre='' ext=dll strip=x86_64-w64-mingw32-strip
    else os=Linux pre=lib ext=so strip=strip; fi
    copy_into() {  # <package> <library base name>
        local from="out/$preset/$pre$2.$ext" package="$ROOT/Packages/$1"
        [[ -d $package && -f $from ]] || return 0
        mkdir -p "$package/Plugins/$os/x86_64"
        # Shipped copies carry no symbol table or debug info; out/ keeps both for
        # the checks and for debugging.
        "$strip" --strip-unneeded -o "$package/Plugins/$os/x86_64/$pre$2.$ext" "$from"
        echo "installed $from -> Packages/$1/Plugins/$os/x86_64/ (stripped)"
    }
    copy_into com.twest.ages ages_loader
    for system in systems/*/; do
        [[ -d $system ]] || continue
        name=$(basename "$system")
        copy_into "$(python3 "$ROOT/scripts/gen_bindings.py" --package "$name")" "ages_$name"
    done
done

# The audio graph package loads a permanent Unity audio plugin (the shim) that must match
# its header; build it with the libraries so no manual step is left. It builds both OSes.
if ((install)) && [[ -f "$ROOT/scripts/build_ag_shim.sh" && -d "$ROOT/Packages/com.twest.ages.audiograph/Native~" ]]; then
    AGES_IN_BOX=${AGES_IN_BOX:-} "$ROOT/scripts/build_ag_shim.sh"
fi

if ((install)); then "$ROOT/scripts/check_package_paths.sh"; fi
