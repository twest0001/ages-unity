# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
add_library(ages_core STATIC
    src/blob.cpp
    src/dmath.cpp
    src/handle_pool.cpp
    src/hash_map.cpp
    src/host.cpp
    src/tag_table.cpp)
ages_apply_flags(ages_core)
target_include_directories(ages_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${AGES_NATIVE_DIR}/include")
