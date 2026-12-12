#!/usr/bin/env bash
# Exports a git ref (default: main) into a clean folder for the public repository, without the internal
# working notes, and runs scripts/release_check.sh on it. Creates no repository remote and pushes nothing.
#   scripts/public_snapshot.sh [<out-dir>] [<ref>]     default out-dir: ../ages-unity-public (must not exist or be empty)
set -eu
cd "$(dirname "$0")/.."
ROOT=$(pwd)
OUT=${1:-"$ROOT/../ages-unity-public"}
REF=${2:-main}

# Per-system build status notes and porting work files stay private.
EXCLUDE=(
    docs/dev/status
    docs/dev/geom
    UnityProjects
)

if [ -e "$OUT" ] && [ -n "$(ls -A "$OUT" 2>/dev/null)" ]; then echo "public_snapshot: $OUT is not empty" >&2; exit 2; fi
mkdir -p "$OUT"
git archive "$REF" | tar -x -C "$OUT"
for pat in "${EXCLUDE[@]}"; do
    # shellcheck disable=SC2086
    rm -rf $OUT/$pat
done
echo "public_snapshot: exported $REF to $OUT without: ${EXCLUDE[*]}"

# release_check scans git's file list, so give the export its own throwaway git index.
cd "$OUT"
git init -q
git add -A >/dev/null 2>&1
checker=scripts/release_check.sh
[ -f "$checker" ] || checker="$ROOT/scripts/release_check.sh"
bash "$checker"
