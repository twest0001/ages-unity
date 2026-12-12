# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Adds the vendored xatlas to ages_geom_obj. Include from the geom CMakeLists.
# NDEBUG also in debug builds: a failed assert would abort the host process.
# Sanitizer builds: upstream's embedded OpenNL calls destructors through a
# mismatched function pointer type.
target_sources(ages_geom_obj PRIVATE "${CMAKE_CURRENT_LIST_DIR}/xatlas.cpp")
set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/xatlas.cpp" PROPERTIES
    COMPILE_OPTIONS "-w;$<$<CXX_COMPILER_ID:Clang>:-fno-sanitize=function>"
    COMPILE_DEFINITIONS "XA_MULTITHREADED=0;NDEBUG")
target_include_directories(ages_geom_obj SYSTEM PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
