# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#
# ages_add_system(<name> SOURCES <files...> [TESTS <files...>])
#
# Call from native/systems/<name>/CMakeLists.txt. Paths are relative to that folder.
# - Builds the shared library ages_<name> into native/out/<preset>/.
# - Everything under <that folder>/epic/ (*.c, *.cpp) is compiled in automatically;
#   native/epic/ (shared ports) is linked in when it has sources.
# - Include dirs: native/include, native/core/include, <name>/include, <name>, native.
# - Each TESTS source becomes a ctest executable "ages_<name>_<file stem>" that links the
#   system's objects directly (no loader needed). Tests run with the system folder as the
#   working directory and may use std::thread; AGES_TEST_DATA_DIR is "<folder>/tests".
function(ages_add_system name)
    cmake_parse_arguments(ARG "" "" "SOURCES;TESTS" ${ARGN})
    if(NOT ARG_SOURCES)
        message(FATAL_ERROR "ages_add_system(${name}): SOURCES is required")
    endif()
    set(sources)
    foreach(source IN LISTS ARG_SOURCES)
        get_filename_component(abs "${source}" ABSOLUTE)
        list(APPEND sources "${abs}")
    endforeach()
    file(GLOB_RECURSE epic CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/epic/*.c" "${CMAKE_CURRENT_SOURCE_DIR}/epic/*.cpp")
    list(FILTER epic EXCLUDE REGEX "/epic/tests/")   # tests under epic/tests are passed through TESTS, never into the library
    list(APPEND sources ${epic})
    list(REMOVE_DUPLICATES sources)

    add_library(ages_${name}_obj OBJECT ${sources})
    ages_apply_flags(ages_${name}_obj)
    target_include_directories(ages_${name}_obj PUBLIC
        "${AGES_NATIVE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${AGES_NATIVE_DIR}")
    target_link_libraries(ages_${name}_obj PUBLIC ages_core)
    if(TARGET ages_epic)
        target_link_libraries(ages_${name}_obj PUBLIC ages_epic)
    endif()

    add_library(ages_${name} SHARED $<TARGET_OBJECTS:ages_${name}_obj>)
    ages_apply_shared_link(ages_${name})
    set_target_properties(ages_${name} PROPERTIES NO_SONAME ON)
    target_link_libraries(ages_${name} PRIVATE ages_core)
    if(TARGET ages_epic)
        target_link_libraries(ages_${name} PRIVATE ages_epic)
    endif()

    if(AGES_BUILD_TESTS)
        foreach(test_source IN LISTS ARG_TESTS)
            get_filename_component(stem "${test_source}" NAME_WE)
            set(exe ages_${name}_${stem})
            add_executable(${exe} "${test_source}")
            ages_apply_flags(${exe})
            target_link_libraries(${exe} PRIVATE ages_${name}_obj ages_core Threads::Threads)
            target_compile_definitions(${exe} PRIVATE
                AGES_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
            add_test(NAME ${exe} COMMAND ${exe} WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
        endforeach()
    endif()
endfunction()

# ages_add_schema2_variant(<name> <source>...): a test-only image of system <name>
# whose listed sources (the ones that name the state schema) are rebuilt with
# AGES_TEST_STATE_SCHEMA=2 and relinked with the rest of its release objects, for
# the incompatible-swap tests. Built in the system's own folder (epic/ objects
# stay inside it) and written to <build>/schema2, away from native/out.
function(ages_add_schema2_variant name)
    if(NOT AGES_BUILD_TESTS)
        return()
    endif()
    set(stems)
    set(srcs)
    foreach(source IN LISTS ARGN)
        get_filename_component(stem "${source}" NAME_WE)
        list(APPEND stems "${stem}")
        list(APPEND srcs "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
    endforeach()
    list(JOIN stems "|" alternatives)
    add_library(ages_${name}_schema2_obj OBJECT ${srcs})
    ages_apply_flags(ages_${name}_schema2_obj)
    target_link_libraries(ages_${name}_schema2_obj PRIVATE ages_${name}_obj)
    target_compile_definitions(ages_${name}_schema2_obj PRIVATE AGES_TEST_STATE_SCHEMA=2u)
    add_library(ages_${name}_schema2 SHARED
        "$<FILTER:$<TARGET_OBJECTS:ages_${name}_obj>,EXCLUDE,[/\\\\](${alternatives})\\.cpp\\.o(bj)?$>"
        $<TARGET_OBJECTS:ages_${name}_schema2_obj>)
    ages_apply_shared_link(ages_${name}_schema2)
    set_target_properties(ages_${name}_schema2 PROPERTIES NO_SONAME ON
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/schema2"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/schema2")
    get_target_property(links ages_${name} LINK_LIBRARIES)
    target_link_libraries(ages_${name}_schema2 PRIVATE ${links})
endfunction()
