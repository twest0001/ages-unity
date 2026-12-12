#!/usr/bin/env bash
# Compiles every texgraph kernel with DXC (-WX) and checks that each catalogue
# kernel op has one. Unity's own compile (the package validator) is the final gate.
set -u
cd "$(dirname "$0")/.."
DXC="${DXC:-$HOME/tools/dxc/bin/dxc}"
KERNELS=Packages/com.twest.ages.texgraph/Shaders/Unity
CATALOG=native/systems/texgraph/include/ages/ages_tg_catalog.def
fail=0
[ -x "$DXC" ] || { echo "AGES-FAIL dxc not found at $DXC"; exit 1; }
for op in $(sed -n 's/^AGES_TG_OP(\([a-z_0-9]*\),.*/\1/p' "$CATALOG") import upload; do
    case "$op" in image|host_material) continue ;; esac
    [ -f "$KERNELS/tg_$op.compute" ] || { echo "AGES-FAIL missing tg_$op"; fail=1; }
done
for file in "$KERNELS"/*.compute; do
    name=$(basename "$file" .compute)
    if "$DXC" -T cs_6_0 -E CSMain -WX -I . "$file" -Fo /dev/null; then
        echo "AGES-PASS $name"
    else
        echo "AGES-FAIL $name"
        fail=1
    fi
done
exit $fail
