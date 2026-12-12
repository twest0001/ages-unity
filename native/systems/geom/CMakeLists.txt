# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# ages_geom: geometry processing (docs/systems/geom/DESIGN.md).
if(NOT TARGET ages_portcore)
    add_subdirectory("${AGES_NATIVE_DIR}/portcore" "${CMAKE_BINARY_DIR}/portcore")
endif()

file(GLOB AGES_GEOM_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
# epic/**/*.cpp is added by ages_add_system.
ages_add_system(geom SOURCES ${AGES_GEOM_SOURCES})

# Ported code (epic/) keeps Unreal's unused parameters and the like. Its headers
# are SYSTEM includes (their warnings are silenced for every includer) and its
# .cpp files get the same warnings disabled per file; our own code stays strict.
target_include_directories(ages_geom_obj SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/GeometryCore/Public"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/GeometryCore/Private"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/DynamicMesh/Public"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/GeometryAlgorithms/Public")
target_link_libraries(ages_geom_obj PUBLIC ages_portcore)

file(GLOB_RECURSE AGES_GEOM_EPIC CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/epic/*.cpp")
set_source_files_properties(${AGES_GEOM_EPIC} PROPERTIES COMPILE_OPTIONS
    "-Wno-unused-parameter;-Wno-unused-function;-Wno-unused-variable;-Wno-unused-but-set-variable;-Wno-sign-compare;-Wno-missing-field-initializers;-Wno-switch;-Wno-reorder;-Wno-parentheses;-Wno-type-limits;$<$<CXX_COMPILER_ID:GNU>:-Wno-class-memaccess>;$<$<CXX_COMPILER_ID:GNU>:-Wno-template-id-cdtor>;$<$<CXX_COMPILER_ID:GNU>:-Wno-maybe-uninitialized>;$<$<CXX_COMPILER_ID:GNU>:-Wno-stringop-overflow>;-Wno-comment;$<$<CXX_COMPILER_ID:GNU>:-Wno-sequence-point>;$<$<CXX_COMPILER_ID:GNU>:-Wno-array-bounds>;$<$<CXX_COMPILER_ID:Clang>:-Wno-unsequenced>;$<$<CXX_COMPILER_ID:Clang>:-Wno-unused-lambda-capture>;$<$<CXX_COMPILER_ID:Clang>:-Wno-c++20-extensions>")
# GCC false positive in the inlined triangle clipper (IntrTriangle2Triangle2).
set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/src/spatial.cpp" PROPERTIES COMPILE_OPTIONS
    "$<$<CXX_COMPILER_ID:GNU>:-Wno-array-bounds>;$<$<CXX_COMPILER_ID:GNU>:-Wno-stringop-overflow>")

# Surface ops (track C): third-party code and per-file options.
include("${CMAKE_CURRENT_SOURCE_DIR}/surface.cmake" OPTIONAL)

# operator new/delete for the -nostdlib++ library (tests keep libstdc++'s).
target_sources(ages_geom PRIVATE $<TARGET_OBJECTS:ages_portcore_abi>)
target_link_libraries(ages_geom PRIVATE ages_portcore $<$<NOT:$<PLATFORM_ID:Windows>>:m>)
if(NOT WIN32)
    target_link_options(ages_geom PRIVATE "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map")
    set_property(TARGET ages_geom APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/exports.map")
endif()

# Tests: tests/test_<name>.cpp -> ctest ages_geom_<name>; tests/fuzz_<name>.cpp ->
# ages_geom_fuzz_<name>.
if(AGES_BUILD_TESTS)
    file(GLOB AGES_GEOM_TESTS CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz_*.cpp")
    foreach(test_source IN LISTS AGES_GEOM_TESTS)
        get_filename_component(stem "${test_source}" NAME_WE)
        string(REGEX REPLACE "^test_" "" short "${stem}")
        set(exe ages_geom_${short})
        add_executable(${exe} "${test_source}")
        ages_apply_flags(${exe})
        target_link_libraries(${exe} PRIVATE ages_geom_obj ages_portcore ages_core Threads::Threads)
        add_test(NAME ${exe} COMMAND ${exe} WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endforeach()
endif()
