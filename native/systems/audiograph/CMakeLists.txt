# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# The audiograph system (docs/systems/audiograph/DESIGN.md). epic/**/*.cpp is compiled in
# by ages_add_system. Tests: DSP and op tests are globbed, so adding a file adds a test.
file(GLOB AG_GLOBBED_TESTS CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_dsp_*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ops_*.cpp")

ages_add_system(audiograph
    SOURCES
        src/plugin.cpp
        src/catalog.cpp
        src/ops_core.cpp
        src/amath.cpp
        src/buffers.cpp
        src/runtime_helpers.cpp
        src/graph_blob.cpp
        src/plan.cpp
        src/graphs.cpp
        src/arena.cpp
        src/instance.cpp
        src/render.cpp
        src/listener.cpp
        src/state.cpp
    TESTS
        tests/test_skeleton.cpp
        tests/test_amath.cpp
        tests/test_render.cpp
        tests/test_state.cpp
        tests/test_listener.cpp
        tests/test_blob.cpp
        tests/fuzz_blob.cpp
        tests/test_realtime.cpp
        tests/test_concurrency.cpp
        tests/bench_render.cpp
        tests/swap_refusal.cpp
        ${AG_GLOBBED_TESTS})

target_include_directories(ages_audiograph_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/include")

# Offline renderer for the M1 golden hashes.
add_executable(ages_ag_render tools/ages_ag_render.cpp)
ages_apply_flags(ages_ag_render)
target_link_libraries(ages_ag_render PRIVATE ages_audiograph_obj ages_core)
set_target_properties(ages_ag_render PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${AGES_OUT_DIR}")
if(NOT WIN32)
    target_link_libraries(ages_ag_render PRIVATE m)
else()
    target_link_options(ages_ag_render PRIVATE -static)
endif()

if(AGES_BUILD_TESTS)
    add_test(NAME ages_audiograph_golden_m1
        COMMAND ages_ag_render --check "${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
endif()

# test_realtime counts heap calls made from inside render_range.
if(AGES_BUILD_TESTS AND NOT WIN32)
    target_link_options(ages_audiograph_test_realtime PRIVATE
        "LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=aligned_alloc")
endif()

if(AGES_BUILD_TESTS AND CMAKE_NM AND NOT WIN32)
    add_test(NAME ages_audiograph_no_libm
        COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DLIB=$<TARGET_FILE:ages_audiograph>
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_no_libm.cmake")
endif()

# ages_audiograph_schema2: the same library with state schema 2 (state_load reads
# only 2, the descriptor claims 1..2), for tests/swap_refusal.cpp. Relinked from
# the release objects except the two files that name the schema.
if(AGES_BUILD_TESTS)
    add_library(ages_audiograph_schema2_obj OBJECT src/plugin.cpp src/state.cpp)
    ages_apply_flags(ages_audiograph_schema2_obj)
    target_link_libraries(ages_audiograph_schema2_obj PRIVATE ages_audiograph_obj)
    target_compile_definitions(ages_audiograph_schema2_obj PRIVATE AGES_AG_TEST_STATE_SCHEMA=2u)
    add_library(ages_audiograph_schema2 SHARED
        "$<FILTER:$<TARGET_OBJECTS:ages_audiograph_obj>,EXCLUDE,[/\\\\](plugin|state)\\.cpp\\.o(bj)?$>"
        $<TARGET_OBJECTS:ages_audiograph_schema2_obj>)
    ages_apply_shared_link(ages_audiograph_schema2)
    set_target_properties(ages_audiograph_schema2 PROPERTIES NO_SONAME ON)
    target_link_libraries(ages_audiograph_schema2 PRIVATE ages_core)
    if(TARGET ages_epic)
        target_link_libraries(ages_audiograph_schema2 PRIVATE ages_epic)
    endif()

    target_link_libraries(ages_audiograph_swap_refusal PRIVATE ages_loader)
    set_target_properties(ages_audiograph_swap_refusal PROPERTIES BUILD_RPATH "${AGES_OUT_DIR}")
    add_dependencies(ages_audiograph_swap_refusal ages_audiograph ages_audiograph_schema2)
    target_compile_definitions(ages_audiograph_swap_refusal PRIVATE
        AGES_AG_LIB_V1="$<TARGET_FILE:ages_audiograph>" AGES_AG_LIB_SCHEMA2="$<TARGET_FILE:ages_audiograph_schema2>"
        AGES_AG_STAGING="${CMAKE_CURRENT_BINARY_DIR}/staging_swap_refusal")
endif()
