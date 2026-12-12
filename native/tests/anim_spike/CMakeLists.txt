# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Spike 0 stub library. Builds on its own, so the main project needs no line for it:
#   cmake -S native/tests/anim_spike -B native/build/anim_spike -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build native/build/anim_spike
# Output: native/out/anim_spike/libages_animspike.so
cmake_minimum_required(VERSION 3.28)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(ages_anim_spike LANGUAGES C CXX)
    set(AGES_NATIVE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")
    list(APPEND CMAKE_MODULE_PATH "${AGES_NATIVE_DIR}/cmake")
    set(AGES_OUT_DIR "${AGES_NATIVE_DIR}/out/anim_spike")
    include(AgesFlags)
endif()

add_library(ages_animspike SHARED spike.c)
ages_apply_flags(ages_animspike)
ages_apply_shared_link(ages_animspike)
set_target_properties(ages_animspike PROPERTIES NO_SONAME ON)
target_include_directories(ages_animspike PRIVATE "${AGES_NATIVE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}")
if(NOT WIN32)
    target_link_libraries(ages_animspike PRIVATE m)
endif()
