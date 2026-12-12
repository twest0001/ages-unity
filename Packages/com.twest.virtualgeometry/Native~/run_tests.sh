#!/bin/sh
# Builds and runs the native checks of the builder's meshoptimizer calls (tests/vg_material_tests.cpp).
# Output: native/build/vg/ in the repository. Prints AGES-PASS / AGES-FAIL lines; exit code = failures.
set -e
cd "$(dirname "$0")"
out=../../../native/build/vg
mkdir -p "$out"
${CXX:-g++} -O2 -std=c++17 -Wall -Wextra -Wno-unused-parameter tests/vg_material_tests.cpp meshoptimizer/src/*.cpp -o "$out/vg_material_tests"
exec "$out/vg_material_tests"
