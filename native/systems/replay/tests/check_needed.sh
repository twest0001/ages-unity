#!/bin/sh
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Fails if the shared library needs anything but libc/libm (ARCHITECTURE section 3, unload
# hygiene) or has GNU-unique / atexit / thread-exit symbols. AGES own code.
set -eu
lib="$1"
bad=$(readelf -d "$lib" | awk '/NEEDED/ {print $5}' | tr -d '[]' | grep -vE '^(libc\.so\.6|libm\.so\.6|ld-linux-x86-64\.so\.2)$' || true)
if [ -n "$bad" ]; then echo "AGES-FAIL replay_needed: unexpected NEEDED: $bad"; exit 1; fi
if readelf -Ws "$lib" | grep -qE 'UNIQUE|__cxa_atexit|__cxa_thread_atexit'; then
  echo "AGES-FAIL replay_needed: unique/atexit symbols"; exit 1
fi
echo "AGES-PASS replay_needed"
