# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# ages_add_system compiles epic/** by itself. Runtime sources and tests are
# globbed so the simulation and net tracks add files without editing this.
file(GLOB_RECURSE move_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB move_tests CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/core_*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/sim_*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/net_*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/swap_refusal.cpp")

ages_add_system(move SOURCES ${move_sources} tests/contract_check.c TESTS ${move_tests})

target_include_directories(ages_move_obj PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/epic/include")
if(AGES_BUILD_TESTS)
    foreach(test_source IN LISTS move_tests)
        get_filename_component(stem "${test_source}" NAME_WE)
        target_include_directories(ages_move_${stem} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/epic/include")
    endforeach()
endif()

# ages_move_schema2: the same library with state schema 2 (state_load reads only
# 2, the descriptor claims 1..2), for tests/swap_refusal.cpp. Relinked from the
# release objects except the two files that name the schema.
if(AGES_BUILD_TESTS)
    add_library(ages_move_schema2_obj OBJECT src/plugin.cpp src/state.cpp)
    ages_apply_flags(ages_move_schema2_obj)
    target_link_libraries(ages_move_schema2_obj PRIVATE ages_move_obj)
    target_include_directories(ages_move_schema2_obj PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/epic/include")
    target_compile_definitions(ages_move_schema2_obj PRIVATE AGES_MOVE_TEST_STATE_SCHEMA=2u)
    add_library(ages_move_schema2 SHARED
        "$<FILTER:$<TARGET_OBJECTS:ages_move_obj>,EXCLUDE,[/\\\\]src[/\\\\](plugin|state)\\.cpp\\.o(bj)?$>"
        $<TARGET_OBJECTS:ages_move_schema2_obj>)
    ages_apply_shared_link(ages_move_schema2)
    set_target_properties(ages_move_schema2 PROPERTIES NO_SONAME ON)
    target_link_libraries(ages_move_schema2 PRIVATE ages_core)
    if(TARGET ages_epic)
        target_link_libraries(ages_move_schema2 PRIVATE ages_epic)
    endif()

    target_link_libraries(ages_move_swap_refusal PRIVATE ages_loader)
    set_target_properties(ages_move_swap_refusal PROPERTIES BUILD_RPATH "${AGES_OUT_DIR}")
    add_dependencies(ages_move_swap_refusal ages_move ages_move_schema2)
    target_compile_definitions(ages_move_swap_refusal PRIVATE
        AGES_MOVE_LIB_V1="$<TARGET_FILE:ages_move>" AGES_MOVE_LIB_SCHEMA2="$<TARGET_FILE:ages_move_schema2>"
        AGES_MOVE_STAGING="${CMAKE_CURRENT_BINARY_DIR}/staging_swap_refusal")
endif()
