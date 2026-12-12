# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Gameplay support. Sources and tests are globbed, so tracks add files without
# editing this. Tag matching comes in through ages_epic (native/epic).
file(GLOB gplay_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB gplay_tests CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/epic/tests/*.cpp")
ages_add_system(gplay SOURCES ${gplay_sources} TESTS ${gplay_tests})

# ages_add_system compiles everything under epic/ into the library: take the
# tests and the CLI scenario assets back out.
get_target_property(gplay_all ages_gplay_obj SOURCES)
list(FILTER gplay_all EXCLUDE REGEX "/epic/(tests|cli)/")
set_property(TARGET ages_gplay_obj PROPERTY SOURCES ${gplay_all})

target_include_directories(ages_gplay_obj PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/include"
    "${AGES_NATIVE_DIR}/systems/tags/include"
    "${AGES_NATIVE_DIR}/epic/tags/include")

# The assets of the gplay CLI scenario (hosts/cli/scenarios_gplay.c). Their
# layouts are derived, so they live in epic/cli.
add_library(ages_gplay_cli_assets OBJECT epic/cli/gplay_assets.c)
ages_apply_flags(ages_gplay_cli_assets)
target_include_directories(ages_gplay_cli_assets PUBLIC "${AGES_NATIVE_DIR}" "${AGES_NATIVE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/epic/include")
# hosts/cli is configured after the systems.
function(ages_gplay_link_cli)
    if(TARGET ages_host_cli)
        target_link_libraries(ages_host_cli PRIVATE ages_gplay_cli_assets)
    endif()
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL ages_gplay_link_cli)
