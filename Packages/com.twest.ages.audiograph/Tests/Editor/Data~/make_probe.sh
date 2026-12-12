#!/bin/bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Rebuild probe.agraph (after a catalogue or builder change). Needs the
# linux-release build of ages_audiograph; run inside ages-build.
set -e
here=$(cd "$(dirname "$0")" && pwd)
repo=$(git -C "$here" rev-parse --show-toplevel)
build=$repo/native/build/linux-release
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
ag=$repo/native/systems/audiograph
python3 -I - "$build/compile_commands.json" "$out/flags" <<'PY'
import json, shlex, sys
for entry in json.load(open(sys.argv[1])):
    if entry["file"].endswith("audiograph/src/catalog.cpp"):
        args = shlex.split(entry["command"])
        keep, skip = [args[0]], False
        for a in args[1:]:
            if skip: skip = False; continue
            if a in ("-o", "-c"): skip = True; continue
            keep.append(a)
        open(sys.argv[2], "w").write("\n".join(keep))
        break
PY
mapfile -t cc < "$out/flags"
"${cc[@]}" -I"$ag" -w -c "$here/make_probe.cpp" -o "$out/probe.o"
mapfile -t objects < <(find "$build/systems/audiograph/CMakeFiles/ages_audiograph_obj.dir" -name '*.o' | sort)
mapfile -t libs < <(find "$build" -name 'libages_core*.a')
"${cc[0]}" "$out/probe.o" "${objects[@]}" "${libs[@]}" -o "$out/make_probe" -lm -lpthread
"$out/make_probe" "$here/probe.agraph"
ls -l "$here/probe.agraph"
