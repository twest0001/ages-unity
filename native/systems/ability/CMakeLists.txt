# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# The ability system. Sources and tests are globbed, so tracks add files without
# editing this. Ported tag code comes in through ages_epic (native/epic).
file(GLOB ability_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB ability_tests CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/epic/tests/*.cpp")
ages_add_system(ability SOURCES ${ability_sources} TESTS ${ability_tests})

# ages_add_system compiles everything under epic/ into the library: take the
# tests and the CLI scenario assets back out.
get_target_property(ability_all ages_ability_obj SOURCES)
list(FILTER ability_all EXCLUDE REGEX "/epic/(tests|cli)/")
set_property(TARGET ages_ability_obj PROPERTY SOURCES ${ability_all})

target_include_directories(ages_ability_obj PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/include"
    "${AGES_NATIVE_DIR}/systems/tags/include"
    "${AGES_NATIVE_DIR}/epic/tags/include")

# The effects_arena scenario (plain C, public API only), for the tests here and
# for ages_host_cli. Its assets use the derived layouts, so they live in epic/cli.
add_library(ages_ability_arena OBJECT cli/arena_script.c epic/cli/arena_assets.c)
ages_apply_flags(ages_ability_arena)
target_include_directories(ages_ability_arena PUBLIC "${AGES_NATIVE_DIR}" "${AGES_NATIVE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/epic/include")
if(AGES_BUILD_TESTS)
    foreach(test_source IN LISTS ability_tests)
        get_filename_component(stem "${test_source}" NAME_WE)
        target_link_libraries(ages_ability_${stem} PRIVATE ages_ability_arena)
    endforeach()
endif()
# hosts/cli is configured after the systems.
function(ages_ability_link_cli)
    if(TARGET ages_host_cli)
        target_link_libraries(ages_host_cli PRIVATE ages_ability_arena)
    endif()
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL ages_ability_link_cli)

# ages_ability_schema2: the same library with state schema 2 (state_load reads
# only 2, the descriptor claims 1..2), for tests/swap_refusal.cpp. Relinked from
# the release objects except the two files that name the schema.
if(AGES_BUILD_TESTS)
    add_library(ages_ability_schema2_obj OBJECT src/plugin.cpp src/state_io.cpp)
    ages_apply_flags(ages_ability_schema2_obj)
    target_link_libraries(ages_ability_schema2_obj PRIVATE ages_ability_obj)
    target_compile_definitions(ages_ability_schema2_obj PRIVATE AGES_AB_TEST_STATE_SCHEMA=2u)
    add_library(ages_ability_schema2 SHARED
        "$<FILTER:$<TARGET_OBJECTS:ages_ability_obj>,EXCLUDE,[/\\\\](plugin|state_io)\\.cpp\\.o(bj)?$>"
        $<TARGET_OBJECTS:ages_ability_schema2_obj>)
    ages_apply_shared_link(ages_ability_schema2)
    set_target_properties(ages_ability_schema2 PROPERTIES NO_SONAME ON)
    target_link_libraries(ages_ability_schema2 PRIVATE ages_core ages_epic)

    target_link_libraries(ages_ability_swap_refusal PRIVATE ages_loader)
    set_target_properties(ages_ability_swap_refusal PROPERTIES BUILD_RPATH "${AGES_OUT_DIR}")
    add_dependencies(ages_ability_swap_refusal ages_ability ages_ability_schema2)
    target_compile_definitions(ages_ability_swap_refusal PRIVATE
        AGES_AB_LIB_V1="$<TARGET_FILE:ages_ability>" AGES_AB_LIB_SCHEMA2="$<TARGET_FILE:ages_ability_schema2>"
        AGES_AB_STAGING="${CMAKE_CURRENT_BINARY_DIR}/staging_swap_refusal")
endif()
