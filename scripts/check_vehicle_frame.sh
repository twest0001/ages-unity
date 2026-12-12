#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/check_vehicle_frame.sh : the host's axes and units stay in the frame
# adapter (docs/systems/vehicle/DESIGN.md section 8.2). Nothing under epic/ may
# know about them, and src/ reads them only in frame.hpp and frame.cpp.
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT/native/systems/vehicle" || exit 1
bad=0

if [[ -d epic ]]; then
    hits=$(grep -rnE 'ages_space|meters_per_unit|handedness|frame\.hpp' epic || true)
    if [[ -n $hits ]]; then
        echo "epic/ reads the host's space:"
        echo "$hits"
        bad=1
    fi
fi
# Code only: // comments may describe the conversion. "space." and "space->" are
# member reads.
hits=$(find src -type f ! -name frame.hpp ! -name frame.cpp -print0 |
       xargs -0 awk '{ line = $0; sub(/\/\/.*/, "", line) }
                     line ~ /meters_per_unit|space(\.|->)[a-z_]/ { print FILENAME ":" FNR ": " $0 }')
if [[ -n $hits ]]; then
    echo "src/ reads the host's space outside frame.*:"
    echo "$hits"
    bad=1
fi

if ((bad)); then
    echo "AGES-FAIL vehicle frame gate"
    exit 1
fi
echo "AGES-PASS vehicle frame gate"
