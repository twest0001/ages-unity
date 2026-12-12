#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/check_unloadable.sh [library.so ...]
# Binary checks from docs/ARCHITECTURE.md section 3 (default: the loader, counter and
# every system in native/out/linux-release), then source checks over native/:
# no engine names, epic/ headers stay inside, derived files carry their header.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if ! command -v readelf >/dev/null || ! command -v nm >/dev/null; then
    [[ -z ${AGES_IN_BOX:-} ]] || { echo "binutils missing in ages-build" >&2; exit 1; }
    exec distrobox enter ages-build -- env AGES_IN_BOX=1 "$ROOT/scripts/check_unloadable.sh" "$@"
fi

failures=0
fail() { echo "  FAIL $*"; failures=$((failures + 1)); }

libs=("$@")
if ((${#libs[@]} == 0)); then
    out="$ROOT/native/out/linux-release"
    libs=("$out/libages_loader.so" "$out/libages_counter.so" "$out/libages_counter_v2.so")
    for system in "$ROOT"/native/systems/*/; do
        [[ -f $system/CMakeLists.txt ]] && libs+=("$out/libages_$(basename "$system").so")
    done
fi

for lib in "${libs[@]}"; do
    name=$(basename "$lib")
    before=$failures
    if [[ ! -f $lib ]]; then fail "$name: not built (run scripts/build.sh)"; continue; fi

    # Capture first: "tool | grep -q" under pipefail can report no match when the
    # tool dies of SIGPIPE.
    dynamic=$(readelf -dW "$lib")
    dynsyms=$(readelf -W --dyn-syms "$lib")
    segments=$(readelf -lW "$lib")
    symbols=$(nm "$lib" 2>/dev/null || true)
    imports=$(nm -D --undefined-only "$lib")

    allowed='^(libc\.so\.6|libm\.so\.6)$'
    [[ $name == libages_loader.so ]] && allowed='^(libc\.so\.6|libm\.so\.6|libdl\.so\.2|libpthread\.so\.0)$'
    needed=$(sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' <<<"$dynamic")
    extra=$(grep -vE "$allowed" <<<"$needed" || true)
    [[ -z $extra ]] || fail "$name: unexpected NEEDED: $(tr '\n' ' ' <<<"$extra")"

    if grep -qw UNIQUE <<<"$dynsyms$symbols" || grep -qE ' u ' <<<"$symbols"; then fail "$name: GNU unique symbols"; fi
    if grep -qE '__cxa_atexit|__cxa_thread_atexit' <<<"$imports"; then
        fail "$name: registers destructors (__cxa_atexit / __cxa_thread_atexit)"
    fi
    if grep -qE '^\s*TLS\s' <<<"$segments"; then fail "$name: thread-local storage"; fi
    if grep -qE '_GLOBAL__sub_[ID]' <<<"$symbols"; then fail "$name: static constructors or destructors"; fi
    if grep -qw NODELETE <<<"$dynamic"; then fail "$name: marked NODELETE"; fi

    exports=$(nm -D --defined-only "$lib" | awk '{print $NF}')
    if [[ $name == libages_loader.so ]]; then
        bad=$(grep -v '^ages_loader_' <<<"$exports" || true)
        [[ -z $bad ]] || fail "$name: exports besides ages_loader_*: $(tr '\n' ' ' <<<"$bad")"
    else
        [[ $exports == ages_plugin_get ]] || fail "$name: must export only ages_plugin_get, has: $(tr '\n' ' ' <<<"$exports")"
    fi
    ((failures > before)) || echo "  ok   $name (NEEDED: $(tr '\n' ' ' <<<"$needed"))"
done

# ---- sources ------------------------------------------------------------------
cd "$ROOT"
mapfile -t sources < <(find native -type f -not -path 'native/out/*' -not -path 'native/build*' | sort)

# 1. Engine neutrality: nothing under native/ names an engine.
hits=$(grep -nIE 'Unity|UnityEngine|unity3d' "${sources[@]}" /dev/null || true)
[[ -z $hits ]] && echo "  ok   no engine names under native/" || fail "engine names under native/:"$'\n'"$hits"

# 2. epic/ headers stay inside. A system's own src/ and tests/ call into its own
#    epic/ and native/epic/; nothing else (core, loader, hosts, public headers,
#    other systems) may include an epic/ header.
include_epic='^[[:space:]]*#[[:space:]]*include[[:space:]]*["<]([^">]*/)?epic/'
bad=0
for file in "${sources[@]}"; do
    [[ $file != */epic/* ]] || continue
    lines=$(grep -nIE "$include_epic" "$file" || true)
    [[ -n $lines ]] || continue
    if [[ $file =~ ^native/systems/([^/]+)/(src|core|tests)/ ]]; then
        system=${BASH_REMATCH[1]}
        # Another system's folder in the path is not allowed.
        lines=$(grep -E "systems/|\.\./\.\./[a-z0-9_]+/epic/" <<<"$lines" | grep -vE "systems/$system/|native/epic/|\.\./\.\./\.\./epic/" || true)
        [[ -n $lines ]] || continue
    fi
    fail "$file includes an epic/ header: $lines"
    bad=1
done
# The compiler's own view, for what Track A builds (catches indirect includes).
build="$ROOT/native/build/linux-release"
if [[ -f $build/build.ninja ]] && command -v ninja >/dev/null; then
    deps=$(ninja -C "$build" -t deps | awk '/^[^ ]/{obj=$1} /^ /{ if (obj ~ /^(core|loader|hosts|tests)\// && $1 ~ /\/epic\//) print obj " " $1 }')
    [[ -z $deps ]] || { fail "objects outside systems/ depend on epic/ headers:"$'\n'"$deps"; bad=1; }
fi
((bad)) || echo "  ok   no epic/ include outside its system"

# 3. Every file in an epic/ or EpicDerived/ folder (but .meta and .asmdef, which
#    hold no ported text and cannot carry a comment) is marked as derived (5.9+),
#    keeps Epic's notice and carries no other licence.
count=0 bad=0
while IFS= read -r file; do
    count=$((count + 1))
    head=$(head -n 40 "$file")
    why=
    minor=$(sed -n 's/.*AGES: derived from Unreal Engine 5\.\([0-9]\+\).*/\1/p' <<<"$head" | head -n1)
    [[ -n $minor ]] || why="no 'AGES: derived from Unreal Engine 5.x' header"
    [[ -z $minor ]] || ((minor >= 9)) || why="derived from Unreal Engine 5.$minor (5.9 or newer only)"
    grep -q 'Unreal Engine EULA' <<<"$head" || why=${why:-"no EULA line"}
    grep -qE 'Copyright( \(c\))? Epic Games' <<<"$head" || why=${why:-"Epic's copyright notice is missing"}
    if grep -qE 'SPDX-License-Identifier: *(MIT|Apache|BSD|GPL|LGPL|Zlib)|GNU (Lesser )?General Public' "$file"; then
        why=${why:-"another licence on a derived file"}
    fi
    [[ -z $why ]] || { fail "$file: $why"; bad=1; }
done < <(find native Packages -type f \( -path '*/epic/*' -o -path '*/EpicDerived/*' \) \
            -not -name '*.meta' -not -name '*.asmdef' -not -path 'native/out/*' -not -path 'native/build*' | sort)
((bad)) || echo "  ok   $count derived files carry the header"

if ((failures)); then
    echo "AGES-FAIL check_unloadable: $failures problem(s)"
    exit 1
fi
echo "AGES-PASS check_unloadable"
