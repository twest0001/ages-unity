# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB facerig_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB facerig_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
ages_add_system(facerig SOURCES ${facerig_sources} TESTS ${facerig_tests})
target_include_directories(ages_facerig_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/internal")
# GCC 15 reports a plain local vector in the fuzz loop as freed at an offset.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties(tests/fuzz_blobs.cpp PROPERTIES COMPILE_OPTIONS -Wno-free-nonheap-object)
endif()
