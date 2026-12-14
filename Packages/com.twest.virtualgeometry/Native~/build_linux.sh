#!/bin/sh
# Builds the Editor-only plugin Editor/Plugins/Linux/x86_64/libvgmeshopt.so
set -e
cd "$(dirname "$0")"
out=../Editor/Plugins/Linux/x86_64
mkdir -p "$out"
g++ -shared -fPIC -O3 -DNDEBUG -std=c++11 -fno-exceptions -fno-rtti -fno-math-errno -fvisibility=hidden \
    '-DMESHOPTIMIZER_API=__attribute__((visibility("default")))' -static-libgcc -Wl,--no-undefined -s \
    meshoptimizer/src/*.cpp -o "$out/libvgmeshopt.so"
# Keep the plugin loadable on older Linux machines: a newer glibc on the build
# machine must not leak into the symbol versions the plugin asks for.
max=$(objdump -T "$out/libvgmeshopt.so" | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' | sort -uV | tail -1)
if [ "$(printf '%s\n2.28\n' "$max" | sort -V | tail -1)" != "2.28" ]; then
    echo "libvgmeshopt.so needs glibc $max; it must load on glibc 2.28" >&2
    exit 1
fi
