#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# scripts/check_package_paths.sh [file ...]
#   Fails if any shipped binary (default: every .so and .dll under Packages/)
#   holds a build machine path: /home/, /var/home/, or the user name as a word
#   (so "com.<name>" package ids do not count). Run by build.sh --install and
#   test_native.sh. Re-runs itself inside the "ages-build" distrobox when
#   `strings` is missing.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if ! command -v strings >/dev/null; then
    [[ -z ${AGES_IN_BOX:-} ]] || { echo "check_package_paths.sh: strings missing in ages-build" >&2; exit 1; }
    exec distrobox enter ages-build -- env AGES_IN_BOX=1 "$ROOT/scripts/check_package_paths.sh" "$@"
fi

cd "$ROOT"
if (($#)); then
    files=("$@")
else
    mapfile -t files < <(find Packages -type f \( -name '*.so' -o -name '*.dll' \) | sort)
fi
user=$(id -un)
pattern="/home/|/var/home/|(^|[^.[:alnum:]_-])${user}([^.[:alnum:]_-]|$)"

bad=0
for f in "${files[@]}"; do
    hits=$(strings -a "$f" | grep -E "$pattern" || true)
    if [[ -n $hits ]]; then
        echo "  FAIL $f: $(wc -l <<<"$hits") build machine path(s), e.g. $(head -n 1 <<<"$hits")"
        bad=1
    fi
done
if ((bad)); then
    echo "AGES-FAIL package paths: rebuild with scripts/build.sh <target> release --install"
    exit 1
fi
echo "AGES-PASS package paths: ${#files[@]} binaries hold no /home/, /var/home/ or user name"
