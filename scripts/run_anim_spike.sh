#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# Animation spike 0: build the stub, build a Linux player and run it.
#
# The player is built from a scratch project under native/build/ that holds only
# our own MIT code (core binding runtime, loader, spike scripts). It contains no
# Unreal-derived code, so the EULA build gate of com.twest.ages (an Editor script,
# left out here) does not apply to it. Never copy a system library in here.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
UNITY="${UNITY:-$HOME/Unity/Hub/Editor/6000.7.0f1/Editor/Unity}"
PROJ="$ROOT/native/build/spike_project"
LOGS="$ROOT/native/build/test_logs"
mkdir -p "$LOGS"

distrobox enter ages-build -- bash -c "cmake -S '$ROOT/native/tests/anim_spike' -B '$ROOT/native/build/anim_spike' -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build '$ROOT/native/build/anim_spike'"

core="$ROOT/Packages/com.twest.ages"
rm -rf "$PROJ/Assets" "$PROJ/Packages"
mkdir -p "$PROJ/Assets/AgesSamples/Animation" "$PROJ/Packages/com.twest.ages/Plugins/Linux/x86_64" "$PROJ/ProjectSettings"
cp "$ROOT/ProjectSettings/ProjectVersion.txt" "$PROJ/ProjectSettings/"
cp -r "$ROOT/Assets/AgesSamples/Animation/Spike" "$PROJ/Assets/AgesSamples/Animation/"
cp -r "$core/Runtime" "$core/Runtime.meta" "$core/package.json" "$PROJ/Packages/com.twest.ages/"
cp "$core/Plugins/Linux/x86_64/libages_loader.so"* "$PROJ/Packages/com.twest.ages/Plugins/Linux/x86_64/"
cat > "$PROJ/Packages/manifest.json" <<'JSON'
{ "dependencies": { "com.unity.modules.animation": "1.0.0" } }
JSON

# Pause above 95 C, resume below 90 C. Checked once the Unity lock is ours.
cool='t() { sensors | awk "/Tctl/ {gsub(/[^0-9.]/, \"\", \$2); print int(\$2); exit}"; }
if [ "$(t)" -gt 95 ]; then while [ "$(t)" -ge 90 ]; do sleep 15; done; fi'
unity() { flock /tmp/vg-unity.lock bash -c "$cool"'; exec nice -n 10 "$@"' unity "$@"; }
unity "$UNITY" -batchmode -nographics -projectPath "$PROJ" \
    -executeMethod Ages.Samples.AnimSpike.SpikeBuild.Build -logFile "$LOGS/spike_build.log" ||
    { grep -E 'AGES-FAIL|error CS|Error building' "$LOGS/spike_build.log" | sort -u | head -20; exit 1; }
unity "$PROJ/Build/spike.x86_64" -batchmode -nographics -logFile "$LOGS/spike_player.log" \
    -spikeLib "$ROOT/native/out/anim_spike/libages_animspike.so" -spikeOut "$LOGS/spike_results.md" ||
    { grep -E 'AGES-|Exception' "$LOGS/spike_player.log" | head -20; exit 1; }
grep -E 'AGES-(PASS|FAIL)' "$LOGS/spike_build.log" "$LOGS/spike_player.log" | sort -u
cat "$LOGS/spike_results.md"
