# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# ages_portcore: the subset of Unreal Engine's Core API that ported geometry code
# uses, written from scratch (our code). Systems that port such code add this
# directory and link the target; system libraries also link ages_portcore_abi
# (operator new/delete for -nostdlib++), tests do not.
add_library(ages_portcore STATIC src/runtime.cpp)
ages_apply_flags(ages_portcore)
target_include_directories(ages_portcore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${AGES_NATIVE_DIR}/include"
    "${AGES_NATIVE_DIR}/core/include")
target_link_libraries(ages_portcore PUBLIC ages_core)

add_library(ages_portcore_abi OBJECT src/cxxabi_stubs.cpp)
ages_apply_flags(ages_portcore_abi)
target_link_libraries(ages_portcore_abi PUBLIC ages_portcore)
