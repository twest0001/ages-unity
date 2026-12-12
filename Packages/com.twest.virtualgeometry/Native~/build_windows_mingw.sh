#!/bin/sh
# Cross-builds Editor/Plugins/Windows/x86_64/vgmeshopt.dll with MinGW-w64
set -e
cd "$(dirname "$0")"
out=../Editor/Plugins/Windows/x86_64
mkdir -p "$out"
x86_64-w64-mingw32-g++ -shared -O3 -DNDEBUG -std=c++11 -fno-exceptions -fno-rtti '-DMESHOPTIMIZER_API=__declspec(dllexport)' \
    -static -s meshoptimizer/src/*.cpp -o "$out/vgmeshopt.dll"
