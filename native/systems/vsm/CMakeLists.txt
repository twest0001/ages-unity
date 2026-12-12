# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
ages_add_system(vsm
    SOURCES
        src/vsm_config.cpp
        src/vsm_debug.cpp
        src/vsm_frame.cpp
        src/vsm_objects.cpp
        src/vsm_plugin.cpp
        src/vsm_state.cpp
    TESTS
        tests/test_vsm_clipmap.cpp
        tests/test_vsm_cache.cpp
        tests/test_vsm_invalidation.cpp
        tests/test_vsm_jobs.cpp
        tests/test_vsm_state.cpp
        tests/fuzz_vsm_state.cpp
        tests/test_vsm_feedback.cpp
        tests/swap_refusal.cpp)

# The clipmap and mip maths use log2, pow, sin/cos and tan (libm is one of the
# two libraries a system may need).
if(NOT WIN32)
    target_link_libraries(ages_vsm PRIVATE m)
endif()

# ages_vsm_schema2: the same library with state schema 2 (state_load reads only
# 2, the descriptor claims 1..2), for tests/swap_refusal.cpp. Relinked from the
# release objects except the two files that name the schema.
if(AGES_BUILD_TESTS)
    add_library(ages_vsm_schema2_obj OBJECT src/vsm_plugin.cpp src/vsm_state.cpp)
    ages_apply_flags(ages_vsm_schema2_obj)
    target_link_libraries(ages_vsm_schema2_obj PRIVATE ages_vsm_obj)
    target_compile_definitions(ages_vsm_schema2_obj PRIVATE AGES_VSM_TEST_STATE_SCHEMA=2u)
    add_library(ages_vsm_schema2 SHARED
        "$<FILTER:$<TARGET_OBJECTS:ages_vsm_obj>,EXCLUDE,[/\\\\](vsm_plugin|vsm_state)\\.cpp\\.o(bj)?$>"
        $<TARGET_OBJECTS:ages_vsm_schema2_obj>)
    ages_apply_shared_link(ages_vsm_schema2)
    set_target_properties(ages_vsm_schema2 PROPERTIES NO_SONAME ON)
    target_link_libraries(ages_vsm_schema2 PRIVATE ages_core)
    if(TARGET ages_epic)
        target_link_libraries(ages_vsm_schema2 PRIVATE ages_epic)
    endif()
    if(NOT WIN32)
        target_link_libraries(ages_vsm_schema2 PRIVATE m)
    endif()

    target_link_libraries(ages_vsm_swap_refusal PRIVATE ages_loader)
    set_target_properties(ages_vsm_swap_refusal PROPERTIES BUILD_RPATH "${AGES_OUT_DIR}")
    add_dependencies(ages_vsm_swap_refusal ages_vsm ages_vsm_schema2)
    target_compile_definitions(ages_vsm_swap_refusal PRIVATE
        AGES_VSM_LIB_V1="$<TARGET_FILE:ages_vsm>" AGES_VSM_LIB_SCHEMA2="$<TARGET_FILE:ages_vsm_schema2>"
        AGES_VSM_STAGING="${CMAKE_CURRENT_BINARY_DIR}/staging_swap_refusal")
endif()
