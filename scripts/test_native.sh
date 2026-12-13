#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/test_native.sh : build, then run every native acceptance check and print
# one AGES-PASS / AGES-FAIL line per item. Exits non-zero if anything fails.
# Windows binaries are built and inspected, not run. Logs: native/build/test_logs/.
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if ! command -v cmake >/dev/null; then
    [[ -z ${AGES_IN_BOX:-} ]] || { echo "cmake missing in ages-build" >&2; exit 1; }
    exec distrobox enter ages-build -- env AGES_IN_BOX=1 "$ROOT/scripts/test_native.sh" "$@"
fi

cd "$ROOT"
logs=native/build/test_logs
mkdir -p "$logs"
rm -rf native/build/linux-*/tests/staging_*
failed=0

item() {  # <name> <command...>
    local name=$1 log
    shift
    log="$logs/$(tr -c 'A-Za-z0-9' '_' <<<"$name").log"
    if "$@" >"$log" 2>&1; then
        echo "AGES-PASS $name"
    else
        echo "AGES-FAIL $name (see $log)"
        tail -n 30 "$log" | sed 's/^/    /'
        failed=1
    fi
}

# Which package each system's bindings and binaries go to (gen_bindings.py SYSTEMS).
package_map() {
    local pair got
    for pair in sobj=com.twest.ages.smartobjects hsm=com.twest.ages.hsm vsm=com.twest.ages.shadows \
        phys=com.twest.ages.physics geom=com.twest.ages.geom tags=com.twest.ages pcg=com.twest.ages.pcg \
        replay=com.twest.ages.replay sky=com.twest.ages.sky vehicle=com.twest.ages.vehicles newsys=com.twest.ages.newsys \
        gi=com.twest.ages.gi physanim=com.twest.ages.physanim manylight=com.twest.ages.manylight audiomod=com.twest.ages.audiomod \
        facerig=com.twest.ages.facerig gplay=com.twest.ages.gplay destruct=com.twest.ages.destruct water=com.twest.ages.water \
        wind=com.twest.ages.wind sdf=com.twest.ages.sdf vfx=com.twest.ages.vfx uiflow=com.twest.ages.uiflow input=com.twest.ages.input camera=com.twest.ages.camera cine=com.twest.ages.cine ik=com.twest.ages.ik; do
        got=$(python3 scripts/gen_bindings.py --package "${pair%%=*}")
        [[ $got == "${pair#*=}" ]] || { echo "${pair%%=*}: got $got, want ${pair#*=}"; return 1; }
    done
}
item "system package map" package_map
item "vehicle frame gate" scripts/check_vehicle_frame.sh
item "build linux release" scripts/build.sh linux release
item "build linux debug (ASan+UBSan)" scripts/build.sh linux debug
item "audio graph shim: build and fence test" scripts/build_ag_shim.sh
rel=native/out/linux-release
cd_ctest() { (cd native && ctest --preset "$@"); }

# 1. v1 -> v2 and v2 -> v2 swaps match the run without swaps.
item "1 swaptest counter v1 v2 (10000 frames, swap every 100)" \
    "$rel/ages_host_cli" swaptest counter v1 v2 --frames 10000 --every 100
grep -E 'swaps|every swap|no-swap|swapped|MATCH' "$logs"/1_swaptest*.log | sed 's/^/    /'
# 2. Every injected failure is refused at the right stage; the old image keeps running.
item "2 swap failure injection" cd_ctest linux-release -R '^ages_loader_(swap|keep|host)$'
(cd native/build/linux-release/tests && ./ages_test_loader swap "$ROOT/$rel" "$PWD/staging_show") 2>&1 | grep refused | sed 's/^ */    /'
# 3. 100k mutated blobs under the sanitizers.
item "3 fuzz smoke, 100k blobs under ASan+UBSan" cd_ctest linux-debug -R '^ages_fuzz_blob$' -V
grep -h 'fuzz:' "$logs"/3_fuzz*.log | sed 's/^[0-9]*: /    /'
# 4. Unload hygiene and provenance.
item "4 check_unloadable (binaries and sources)" scripts/check_unloadable.sh
sed 's/^/    /' "$logs"/4_check*.log
item "4a no build machine paths in shipped binaries" scripts/check_package_paths.sh
item "4b animation axis gate" scripts/check_anim_axes.sh
item "move axis gate" scripts/check_move_axes.sh
item "sky axes and units" bash scripts/check_sky_axes.sh
item "physanim axis gate" scripts/check_physanim_axes.sh
item "face rig headers" bash native/tests/headers/check_facerig_headers.sh
item "destruct axis gate" bash scripts/check_destruct_axes.sh
item "wind axes and units" bash scripts/check_wind_axes.sh
item "sdf axes and units" bash scripts/check_sdf_axes.sh
item "sslight axes and units" bash scripts/check_sslight_axes.sh
item "sslight shader constants" python3 -I scripts/check_sslight_constants.py
item "virtual geometry builder: meshoptimizer material checks" "Packages/com.twest.virtualgeometry/Native~/run_tests.sh"
# 5. Core unit tests (GCC release and clang sanitizer builds).
item "5 core unit tests, release" cd_ctest linux-release -R '^ages_core_unit$'
item "5 core unit tests, ASan+UBSan" cd_ctest linux-debug -R '^ages_core_unit$'

# 6. Windows release: builds, imports only system DLLs, exports only the entry points.
windows_check() {
    scripts/build.sh windows release || return 1
    local out=native/out/win-release bad=0 dll imports exports extra
    for dll in ages_loader.dll ages_counter.dll; do
        [[ -f $out/$dll ]] || { echo "missing $out/$dll"; return 1; }
    done
    for dll in "$out"/ages_*.dll; do
        imports=$(x86_64-w64-mingw32-objdump -p "$dll" | awk '/DLL Name:/{print $3}' | sort -u)
        extra=$(grep -viE '^(kernel32\.dll|msvcrt\.dll|ucrtbase\.dll|api-ms-win-.*\.dll)$' <<<"$imports")
        exports=$(x86_64-w64-mingw32-objdump -p "$dll" |
                  awk '/\[Ordinal\/Name Pointer\] Table/{t=1; next} t && /^[[:space:]]*\[/{print $NF; next} /^[[:space:]]*$/{t=0}')
        echo "$(basename "$dll"): imports $(tr '\n' ' ' <<<"$imports")"
        [[ -z $extra ]] || { echo "  unexpected imports: $extra"; bad=1; }
        if [[ $dll == */ages_loader.dll ]]; then
            grep -qv '^ages_loader_' <<<"$exports" && { echo "  unexpected exports: $exports"; bad=1; }
        elif [[ $exports != ages_plugin_get ]]; then
            echo "  unexpected exports: $exports"
            bad=1
        fi
    done
    return $bad
}
item "6 windows release: system DLL imports only" windows_check
grep -h ': imports' "$logs"/6_windows*.log | sort -u | sed 's/^/    /'

# Everything ctest knows, including the systems' own tests.
item "all ctest, release" cd_ctest linux-release
# Accepted speed warnings (not failures): sobj query speed, the audiograph render
# bench (audiograph DESIGN section 15, known gap 1), the first 10k effects_apply
# into fresh memory (ability DESIGN section 14) and any timing budget missed on a
# busy machine (native/tests/perf_budget.hpp) print WARNING lines in the release log.
grep -h 'WARNING:' native/build/linux-release/Testing/Temporary/LastTest.log | sed 's/^ */    /'
item "all ctest, ASan+UBSan" cd_ctest linux-debug
# Each system with a CLI scenario: swap between two copies of itself under load.
for name in $("$rel/ages_host_cli" list 2>/dev/null | sort -u); do
    [[ $name != counter && -f $rel/libages_$name.so ]] || continue
    item "swaptest $name (5000 frames, swap every 50)" \
        "$rel/ages_host_cli" swaptest "$name" "$rel/libages_$name.so" "$rel/libages_$name.so" --frames 5000 --every 50
done
# Known gap, still counted as a failure: nav saves neither the tiles built at run
# time (NVTL) nor the Detour crowd state, so a swap is not bit-exact yet
# (docs/systems/nav/DESIGN.md, Hot-swap).
if grep -q MISMATCH "$logs"/swaptest_nav_*.log 2>/dev/null; then
    echo "    known gap: nav swap needs the NVTL tile chunk and the Detour crowd state (nav DESIGN.md, Hot-swap)"
fi
# A system's further scenarios are reached by file stem.
item "swaptest hero_arena (ability_abilities, 5000 frames, swap every 50)" \
    "$rel/ages_host_cli" swaptest ability_abilities "$rel/libages_ability.so" "$rel/libages_ability.so" --frames 5000 --every 50

if ((failed)); then echo "AGES-FAIL native: some items failed"; else echo "AGES-PASS native: all items passed"; fi
exit $failed
