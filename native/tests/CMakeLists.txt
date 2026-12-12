# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Core and loader tests, and the toy "counter" plugin built in several variants.

# A counter object library (for static linking) and the shared library the loader opens.
function(ages_counter_variant target)
    add_library(${target}_obj OBJECT counter/counter.cpp)
    ages_apply_flags(${target}_obj)
    target_compile_definitions(${target}_obj PRIVATE ${ARGN})
    target_include_directories(${target}_obj PUBLIC counter)
    target_link_libraries(${target}_obj PUBLIC ages_core)

    add_library(${target} SHARED $<TARGET_OBJECTS:${target}_obj>)
    ages_apply_shared_link(${target})
    set_target_properties(${target} PROPERTIES NO_SONAME ON)
    target_link_libraries(${target} PRIVATE ages_core)
endfunction()

ages_counter_variant(ages_counter AGES_COUNTER_VERSION=1)
ages_counter_variant(ages_counter_v2 AGES_COUNTER_VERSION=2)
ages_counter_variant(ages_counter_badabi AGES_COUNTER_ABI_MAJOR=99u)
ages_counter_variant(ages_counter_badname AGES_COUNTER_NAME="gizmo")
set(AGES_TEST_PLUGINS ages_counter ages_counter_v2 ages_counter_badabi ages_counter_badname)
if(NOT WIN32)
    # Cannot be unloaded: proves the loader's unload check really checks.
    ages_counter_variant(ages_counter_nodelete AGES_COUNTER_VERSION=2)
    target_link_options(ages_counter_nodelete PRIVATE -Wl,-z,nodelete)
    list(APPEND AGES_TEST_PLUGINS ages_counter_nodelete)
endif()

add_executable(ages_test_core core/test_core.cpp)
ages_apply_flags(ages_test_core)
target_link_libraries(ages_test_core PRIVATE ages_core)
# ages::dmath must give these exact bits with every compiler and OS.
target_compile_definitions(ages_test_core PRIVATE AGES_DMATH_HASH=0xb5036b2af3cf5c4eull)
add_test(NAME ages_core_unit COMMAND ages_test_core)

add_executable(ages_test_parallel cli/test_parallel.c "${AGES_NATIVE_DIR}/hosts/cli/parallel.c")
ages_apply_flags(ages_test_parallel)
target_compile_definitions(ages_test_parallel PRIVATE _GNU_SOURCE)
target_include_directories(ages_test_parallel PRIVATE "${AGES_NATIVE_DIR}/include" "${AGES_NATIVE_DIR}/hosts/cli")
target_link_libraries(ages_test_parallel PRIVATE Threads::Threads)
set_target_properties(ages_test_parallel PROPERTIES LINKER_LANGUAGE C)
add_test(NAME ages_cli_parallel COMMAND ages_test_parallel)

add_executable(ages_fuzz_blob core/fuzz_blob.cpp)
ages_apply_flags(ages_fuzz_blob)
target_link_libraries(ages_fuzz_blob PRIVATE ages_counter_v2_obj ages_core)
add_test(NAME ages_fuzz_blob COMMAND ages_fuzz_blob 100000)

add_executable(ages_test_loader loader/test_loader.cpp)
ages_apply_flags(ages_test_loader)
target_include_directories(ages_test_loader PRIVATE counter)
target_link_libraries(ages_test_loader PRIVATE ages_loader ages_core)
set_target_properties(ages_test_loader PROPERTIES BUILD_RPATH "${AGES_OUT_DIR}")
add_dependencies(ages_test_loader ${AGES_TEST_PLUGINS})

foreach(mode swap keep host hostv1)
    add_test(NAME ages_loader_${mode}
        COMMAND ages_test_loader ${mode} "${AGES_OUT_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/staging_${mode}")
endforeach()

add_test(NAME ages_run_counter
    COMMAND ages_host_cli run "$<TARGET_FILE:ages_counter>" --frames 1000)
# A system name stands for its library beside the program.
add_test(NAME ages_run_counter_by_name COMMAND ages_host_cli run counter --frames 1000)
set_tests_properties(ages_run_counter_by_name PROPERTIES PASS_REGULAR_EXPRESSION "run counter: 1000 frames")
add_test(NAME ages_swaptest_counter
    COMMAND ages_host_cli swaptest counter v1 v2 --frames 10000 --every 100)

# Hot swaps of the animation libraries to an image with an incompatible state
# format are refused (loader/anim_swap_refusal.cpp). The <sys>_schema2 images
# come from ages_add_schema2_variant in each system's folder.
if(TARGET ages_anim_schema2 AND TARGET ages_motion_schema2 AND TARGET ages_retarget_schema2)
    add_executable(ages_test_anim_swap_refusal loader/anim_swap_refusal.cpp)
    ages_apply_flags(ages_test_anim_swap_refusal)
    target_include_directories(ages_test_anim_swap_refusal PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(ages_test_anim_swap_refusal PRIVATE ages_loader ages_core)
    set_target_properties(ages_test_anim_swap_refusal PROPERTIES BUILD_RPATH "${AGES_OUT_DIR}")
    add_dependencies(ages_test_anim_swap_refusal ages_anim ages_motion ages_retarget
        ages_anim_schema2 ages_motion_schema2 ages_retarget_schema2)
    add_test(NAME ages_anim_swap_refusal
        COMMAND ages_test_anim_swap_refusal "${CMAKE_CURRENT_BINARY_DIR}/staging_anim_swap_refusal"
                anim "$<TARGET_FILE:ages_anim>" "$<TARGET_FILE:ages_anim_schema2>"
                motion "$<TARGET_FILE:ages_motion>" "$<TARGET_FILE:ages_motion_schema2>"
                retarget "$<TARGET_FILE:ages_retarget>" "$<TARGET_FILE:ages_retarget_schema2>")
endif()
