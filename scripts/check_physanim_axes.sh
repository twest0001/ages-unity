#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# The phys axis and unit grep gate over physanim's ported code.
# Usage: scripts/check_physanim_axes.sh [dir...]
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
[ $# -gt 0 ] || set -- "$root/native/systems/physanim/epic"
exec "$root/scripts/check_phys_axes.sh" "$@"
