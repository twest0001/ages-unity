# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Adds the vendored MikkTSpace to ages_geom_obj. Include from the geom CMakeLists.
# Sanitizer builds: upstream shifts a 32-bit value by 32 (the tangent sort's
# random step) and casts NaN to int on coincident points (then clamps the index).
target_sources(ages_geom_obj PRIVATE "${CMAKE_CURRENT_LIST_DIR}/mikktspace.c")
set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/mikktspace.c" PROPERTIES
    COMPILE_OPTIONS "-w;-include;${CMAKE_CURRENT_LIST_DIR}/ages_mikktspace_alloc.h;-fno-sanitize=shift;-fno-sanitize=float-cast-overflow")
target_include_directories(ages_geom_obj SYSTEM PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
