# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# One CMake project for every AGES native library (docs/ARCHITECTURE.md sections 1 and 6).
cmake_minimum_required(VERSION 3.28)
project(ages_native LANGUAGES C CXX)

set(AGES_NATIVE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
list(APPEND CMAKE_MODULE_PATH "${AGES_NATIVE_DIR}/cmake")

option(AGES_SANITIZE "ASan + UBSan (for tests and ages_host_cli only)" OFF)
option(AGES_BUILD_TESTS "Build tests" ON)
set(AGES_PRESET_NAME "" CACHE STRING "Preset name; names the output folder")
if(NOT AGES_PRESET_NAME)
    string(TOLOWER "${CMAKE_SYSTEM_NAME}-${CMAKE_BUILD_TYPE}" AGES_PRESET_NAME)
endif()
set(AGES_OUT_DIR "${AGES_NATIVE_DIR}/out/${AGES_PRESET_NAME}" CACHE PATH "Where libraries and the CLI host go")

if(AGES_SANITIZE AND NOT WIN32)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined -fno-sanitize-recover=all)
endif()

# No build machine paths in any binary (__FILE__ in asserts, debug info): the
# repository root becomes ".", the build tree "build", and any other path under
# the home folder "~". GCC uses the last matching map, so the generic home map
# goes first. Both spellings of each path are mapped, because /home is a link to
# /var/home on some systems. scripts/check_package_paths.sh checks the result.
get_filename_component(AGES_REPO_DIR "${AGES_NATIVE_DIR}/.." ABSOLUTE)
set(ages_prefix_maps)
macro(ages_prefix_map from to)
    file(REAL_PATH "${from}" ages_map_real)
    list(APPEND ages_prefix_maps "${from}=${to}" "${ages_map_real}=${to}")
    if(ages_map_real MATCHES "^/var/home/")
        string(REGEX REPLACE "^/var/home/" "/home/" ages_map_alt "${ages_map_real}")
        list(APPEND ages_prefix_maps "${ages_map_alt}=${to}")
    endif()
endmacro()
if(DEFINED ENV{HOME} AND NOT "$ENV{HOME}" STREQUAL "")
    ages_prefix_map("$ENV{HOME}" "~")
endif()
ages_prefix_map("${AGES_REPO_DIR}" ".")
ages_prefix_map("${CMAKE_BINARY_DIR}" "build")
list(REMOVE_DUPLICATES ages_prefix_maps)
foreach(map IN LISTS ages_prefix_maps)
    add_compile_options("-ffile-prefix-map=${map}" "-fmacro-prefix-map=${map}")
endforeach()

include(AgesFlags)
include(AgesSystem)

if(AGES_BUILD_TESTS)
    enable_testing()
    set(THREADS_PREFER_PTHREAD_FLAG ON)
    find_package(Threads REQUIRED)
endif()

add_subdirectory(core)

# Ported code shared by several systems (EULA only, docs/ARCHITECTURE.md 1a).
file(GLOB_RECURSE AGES_SHARED_EPIC CONFIGURE_DEPENDS "${AGES_NATIVE_DIR}/epic/*.c" "${AGES_NATIVE_DIR}/epic/*.cpp")
if(AGES_SHARED_EPIC)
    add_library(ages_epic STATIC ${AGES_SHARED_EPIC})
    ages_apply_flags(ages_epic)
    target_include_directories(ages_epic PUBLIC "${AGES_NATIVE_DIR}" "${AGES_NATIVE_DIR}/include"
        "${AGES_NATIVE_DIR}/epic/pagepool/include")
    target_link_libraries(ages_epic PUBLIC ages_core)
endif()

if(EXISTS "${AGES_NATIVE_DIR}/loader/CMakeLists.txt")
    add_subdirectory(loader)
endif()

file(GLOB AGES_SYSTEM_LISTS CONFIGURE_DEPENDS "${AGES_NATIVE_DIR}/systems/*/CMakeLists.txt")
foreach(list_file IN LISTS AGES_SYSTEM_LISTS)
    get_filename_component(system_dir "${list_file}" DIRECTORY)
    add_subdirectory("${system_dir}")
endforeach()

if(EXISTS "${AGES_NATIVE_DIR}/hosts/cli/CMakeLists.txt")
    add_subdirectory(hosts/cli)
endif()

if(AGES_BUILD_TESTS AND EXISTS "${AGES_NATIVE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
