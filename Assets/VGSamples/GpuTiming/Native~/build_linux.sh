#!/bin/sh
# Builds ../Plugins/Linux/x86_64/libvggputiming.so. Needs Vulkan headers (set VULKAN_INCLUDE if they are not in /usr/include)
# and Unity's PluginAPI headers (set UNITY_PLUGIN_API if the editor is elsewhere).
set -e
cd "$(dirname "$0")"
api=${UNITY_PLUGIN_API:-$HOME/Unity/Hub/Editor/6000.7.0f1/Editor/Data/PluginAPI}
g++ -shared -fPIC -O2 -std=c++11 -fno-exceptions -fno-rtti -fvisibility=hidden -static-libgcc -Wl,--no-undefined -s \
    -I"$api" ${VULKAN_INCLUDE:+-I"$VULKAN_INCLUDE"} vg_gputiming.cpp -o ../Plugins/Linux/x86_64/libvggputiming.so
