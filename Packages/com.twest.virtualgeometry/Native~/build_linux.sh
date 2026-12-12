#!/bin/sh
# Builds the Editor-only plugin Editor/Plugins/Linux/x86_64/libvgmeshopt.so
set -e
cd "$(dirname "$0")"
out=../Editor/Plugins/Linux/x86_64
mkdir -p "$out"
g++ -shared -fPIC -O3 -DNDEBUG -std=c++11 -fno-exceptions -fno-rtti -fvisibility=hidden \
    '-DMESHOPTIMIZER_API=__attribute__((visibility("default")))' -static-libgcc -Wl,--no-undefined -s \
    meshoptimizer/src/*.cpp -o "$out/libvgmeshopt.so"
