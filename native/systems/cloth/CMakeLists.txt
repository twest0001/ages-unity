# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# The "cloth" system. Everything under epic/ is compiled in by ages_add_system
# (Tracks A, B and C each own their folders there); src/ is listed here by glob so
# tracks can add files and delete A's stubs without editing this file.
# Tracks B and C append their tests from tests/collision.cmake and tests/mesh.cmake.
file(GLOB CLOTH_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

set(CLOTH_CORE_TESTS "")
file(GLOB CLOTH_A_TESTS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/cloth_core_*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/cloth_solver_*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/cloth_space_invariance.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/cloth_perf.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/cloth_api_*.cpp")
list(APPEND CLOTH_CORE_TESTS ${CLOTH_A_TESTS})

set(CLOTH_COLLISION_TESTS "")
set(CLOTH_MESH_TESTS "")
include(tests/collision.cmake OPTIONAL)
include(tests/mesh.cmake OPTIONAL)

ages_add_system(cloth
    SOURCES ${CLOTH_SOURCES}
    TESTS ${CLOTH_CORE_TESTS} ${CLOTH_COLLISION_TESTS} ${CLOTH_MESH_TESTS})

if(TARGET ages_cloth_obj)
    # Our own headers (units.hpp, asset_view.hpp, colliders_api.hpp, cmath.hpp) are
    # included by name from src/, tests/ and epic/.
    target_include_directories(ages_cloth_obj PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}/epic/include")
    foreach(test_source IN LISTS CLOTH_CORE_TESTS)
        get_filename_component(stem "${test_source}" NAME_WE)
        if(TARGET ages_cloth_${stem})
            target_sources(ages_cloth_${stem} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests/parallel_host.cpp")
        endif()
    endforeach()
endif()
