# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# ages_host_cli. Every scenarios_<sys>.c here is picked up and listed automatically.
file(GLOB AGES_SCENARIO_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/scenarios_*.c")
list(SORT AGES_SCENARIO_FILES)
set(scenario_list "")
foreach(file IN LISTS AGES_SCENARIO_FILES)
    get_filename_component(stem "${file}" NAME_WE)
    string(REGEX REPLACE "^scenarios_" "" system "${stem}")
    string(APPEND scenario_list "AGES_SCENARIO(${system})\n")
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scenarios_list.inc" CONTENT "${scenario_list}" @ONLY)

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

# gplay_*.c: the parts of the gplay scenario (declared in scenarios_gplay.h).
add_executable(ages_host_cli main.c parallel.c scenarios.c gplay_target_toy.c gplay_interact.c
    ${AGES_SCENARIO_FILES})
ages_apply_flags(ages_host_cli)
target_compile_definitions(ages_host_cli PRIVATE _GNU_SOURCE)
file(GLOB system_includes LIST_DIRECTORIES true "${AGES_NATIVE_DIR}/systems/*/include")
target_include_directories(ages_host_cli PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${AGES_NATIVE_DIR}/include"
    "${AGES_NATIVE_DIR}/tests/counter"
    ${system_includes})
target_link_libraries(ages_host_cli PRIVATE ages_loader Threads::Threads $<$<NOT:$<PLATFORM_ID:Windows>>:m>)
set_target_properties(ages_host_cli PROPERTIES
    LINKER_LANGUAGE C
    RUNTIME_OUTPUT_DIRECTORY "${AGES_OUT_DIR}"
    BUILD_RPATH_USE_ORIGIN ON
    BUILD_WITH_INSTALL_RPATH ON
    INSTALL_RPATH "$ORIGIN")
