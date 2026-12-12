#!/usr/bin/env bash
# Rewrites personal paths and branch prefixes in tracked text files so they pass scripts/release_check.sh.
# Idempotent. Run from anywhere; run it again after merging other branches.
set -eu
cd "$(dirname "$0")/.."
git ls-files -z | while IFS= read -r -d '' f; do
    case "$f" in */third_party/*|*LICENSE-UnrealEngine-EULA.md|scripts/release_check.sh|scripts/scrub_release_text.sh) continue ;; esac
    [ -f "$f" ] || continue
    grep -I -q -P '(/home/|/var/home/|(?<![\w.@/-])[Tt]west[0-9]*(?![\w.-]))' "$f" 2>/dev/null || continue
    perl -pi -e 's{/var/home/[a-z]+/}{~/}g; s{/home/[a-z]+/}{~/}g; s{(?<![\w.@/-])[Tt]west[0-9]*/}{dev/}g' "$f"
done
echo "scrub_release_text: done"
