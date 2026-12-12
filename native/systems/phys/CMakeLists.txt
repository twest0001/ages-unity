# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# The phys system: ages_phys (plugin) and ages_physcore (the collision layer as a
# static library for later systems). Track B owns this file.
#
# Tests register themselves by file name:
#   Track A  tests/core_*.cpp, tests/fuzz_*.cpp                      -> PHYS_CORE_TESTS
#   Track B  tests/solver_*.cpp, space_invariance.cpp, api_validation.cpp -> PHYS_SOLVER_TESTS
#   Track C  tests/joint_*.cpp, query_*.cpp, ccd_*.cpp, char_query_*.cpp -> PHYS_JOINT_TESTS

file(GLOB PHYS_CORE_TESTS CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    tests/core_*.cpp tests/fuzz_*.cpp)
file(GLOB PHYS_SOLVER_TESTS CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    tests/solver_*.cpp tests/space_invariance*.cpp tests/api_validation.cpp)
file(GLOB PHYS_JOINT_TESTS CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    tests/joint_*.cpp tests/query_*.cpp tests/ccd_*.cpp tests/char_query_*.cpp)

file(GLOB PHYS_SOURCES CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" src/*.cpp)

ages_add_system(phys
    SOURCES ${PHYS_SOURCES}
    TESTS ${PHYS_CORE_TESTS} ${PHYS_SOLVER_TESTS} ${PHYS_JOINT_TESTS})

target_include_directories(ages_phys_obj PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/core"
    "${CMAKE_CURRENT_SOURCE_DIR}/src")

file(GLOB_RECURSE PHYS_CORE_SOURCES CONFIGURE_DEPENDS epic/core/*.cpp)
add_library(ages_physcore STATIC ${PHYS_CORE_SOURCES})
ages_apply_flags(ages_physcore)
set_target_properties(ages_physcore PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(ages_physcore PUBLIC
    "${AGES_NATIVE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/core"
    "${AGES_NATIVE_DIR}")
target_link_libraries(ages_physcore PUBLIC ages_core)

# The editor's Pile demo and the showcase's physics beat as native benches (not a ctest: it never fails on time).
if(AGES_BUILD_TESTS)
    add_executable(ages_phys_bench_pile_bowl tests/bench_pile_bowl.cpp)
    ages_apply_flags(ages_phys_bench_pile_bowl)
    target_link_libraries(ages_phys_bench_pile_bowl PRIVATE ages_phys_obj ages_core Threads::Threads)
    add_executable(ages_phys_bench_showcase_drop tests/bench_showcase_drop.cpp)
    ages_apply_flags(ages_phys_bench_showcase_drop)
    target_link_libraries(ages_phys_bench_showcase_drop PRIVATE ages_phys_obj ages_core Threads::Threads)
endif()

# ages_phys_schema2: the same library with state schema 2 (state_load reads only 2,
# the descriptor claims 1..2), for tests/swap_refusal.cpp: a hot swap to a library
# with an incompatible state format must be refused and keep the old image.
# Relinked from the release objects except the two files that name the schema.
if(AGES_BUILD_TESTS)
    add_library(ages_phys_schema2_obj OBJECT src/plugin.cpp src/state.cpp)
    ages_apply_flags(ages_phys_schema2_obj)
    target_link_libraries(ages_phys_schema2_obj PRIVATE ages_phys_obj)
    target_compile_definitions(ages_phys_schema2_obj PRIVATE AGES_PHYS_TEST_STATE_SCHEMA=2u)
    add_library(ages_phys_schema2 SHARED
        "$<FILTER:$<TARGET_OBJECTS:ages_phys_obj>,EXCLUDE,[/\\\\]src[/\\\\](plugin|state)\\.cpp\\.o(bj)?$>"
        $<TARGET_OBJECTS:ages_phys_schema2_obj>)
    ages_apply_shared_link(ages_phys_schema2)
    set_target_properties(ages_phys_schema2 PROPERTIES NO_SONAME ON)
    target_link_libraries(ages_phys_schema2 PRIVATE ages_core)
    if(TARGET ages_epic)
        target_link_libraries(ages_phys_schema2 PRIVATE ages_epic)
    endif()

    add_executable(ages_phys_swap_refusal tests/swap_refusal.cpp)
    ages_apply_flags(ages_phys_swap_refusal)
    target_include_directories(ages_phys_swap_refusal PRIVATE
        "${AGES_NATIVE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(ages_phys_swap_refusal PRIVATE ages_loader)
    set_target_properties(ages_phys_swap_refusal PROPERTIES BUILD_RPATH "${AGES_OUT_DIR}")
    add_dependencies(ages_phys_swap_refusal ages_phys ages_phys_schema2)
    target_compile_definitions(ages_phys_swap_refusal PRIVATE
        AGES_PHYS_LIB_V1="$<TARGET_FILE:ages_phys>" AGES_PHYS_LIB_SCHEMA2="$<TARGET_FILE:ages_phys_schema2>"
        AGES_PHYS_STAGING="${CMAKE_CURRENT_BINARY_DIR}/staging_swap_refusal")
    add_test(NAME ages_phys_swap_refusal COMMAND ages_phys_swap_refusal WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
