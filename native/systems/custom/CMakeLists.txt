# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# ages_custom: customizable characters, runtime (docs/systems/custom/DESIGN.md).
option(AGES_BUILD_CUSTOM "Build ages_custom" ON)
if(NOT AGES_BUILD_CUSTOM)
    return()
endif()
if(NOT TARGET ages_portcore)
    add_subdirectory("${AGES_NATIVE_DIR}/portcore" "${CMAKE_BINARY_DIR}/portcore")
endif()

# Kernels, shared with the compiler (ages_customc).
file(GLOB_RECURSE AGES_CUSTOM_OPS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shared/epic/*.cpp")
add_library(ages_custom_ops STATIC ${AGES_CUSTOM_OPS})
ages_apply_flags(ages_custom_ops)
target_include_directories(ages_custom_ops PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/shared/epic/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../customc/include"
    "${AGES_NATIVE_DIR}/include"
    "${AGES_NATIVE_DIR}")
target_link_libraries(ages_custom_ops PUBLIC ages_core ages_portcore)

file(GLOB AGES_CUSTOM_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB AGES_CUSTOM_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/epic/tests/test_*.cpp")
# epic/**/*.cpp is added by ages_add_system.
ages_add_system(custom SOURCES ${AGES_CUSTOM_SOURCES} TESTS ${AGES_CUSTOM_TESTS})
target_include_directories(ages_custom_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/internal")
target_link_libraries(ages_custom_obj PUBLIC ages_custom_ops ages_portcore $<$<NOT:$<PLATFORM_ID:Windows>>:m>)

# operator new/delete for the -nostdlib++ library (tests keep libstdc++'s).
target_sources(ages_custom PRIVATE $<TARGET_OBJECTS:ages_portcore_abi>)
target_link_libraries(ages_custom PRIVATE ages_custom_ops ages_portcore $<$<NOT:$<PLATFORM_ID:Windows>>:m>)
if(NOT WIN32)
    target_link_options(ages_custom PRIVATE "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map")
    set_property(TARGET ages_custom APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/exports.map")
endif()
