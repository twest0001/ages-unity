# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# ages_pcg: runtime shell (src/, ours) plus the ported data model and nodes (epic/,
# compiled in automatically by ages_add_system).

file(GLOB PCG_SRC CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
# The fallback registrations only exist so the library links before the ported
# registries do; each one drops out when its epic/ file appears.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/epic/nodes/registry.cpp")
    list(REMOVE_ITEM PCG_SRC "${CMAKE_CURRENT_SOURCE_DIR}/src/fallback_nodes.cpp")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/epic/data/registry.cpp")
    list(REMOVE_ITEM PCG_SRC "${CMAKE_CURRENT_SOURCE_DIR}/src/fallback_data.cpp")
endif()

# Tests under tests/runtime/ (ours), tests/nodes/ (node tests, ours) and epic/tests/
# (tests that port UE formulas, EULA only). Globbed so tracks can add files
# without editing this one.
file(GLOB PCG_RUNTIME_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/runtime/test_*.cpp")
file(GLOB PCG_NODE_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/nodes/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/tests/*.cpp")

ages_add_system(pcg SOURCES ${PCG_SRC} TESTS ${PCG_RUNTIME_TESTS} ${PCG_NODE_TESTS})
# ages_add_system compiles everything under epic/ into the library: take the tests out.
get_target_property(pcg_lib_sources ages_pcg_obj SOURCES)
list(FILTER pcg_lib_sources EXCLUDE REGEX "/epic/tests/")
set_property(TARGET ages_pcg_obj PROPERTY SOURCES ${pcg_lib_sources})
target_include_directories(ages_pcg_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/include")

if(AGES_BUILD_TESTS)
    # Runtime tests share the stub nodes and the host harness.
    foreach(test_source IN LISTS PCG_RUNTIME_TESTS)
        get_filename_component(stem "${test_source}" NAME_WE)
        target_sources(ages_pcg_${stem} PRIVATE tests/runtime/stub_nodes.cpp)
        target_include_directories(ages_pcg_${stem} PRIVATE "${AGES_NATIVE_DIR}/tests" tests)
    endforeach()
    foreach(test_source IN LISTS PCG_NODE_TESTS)
        get_filename_component(stem "${test_source}" NAME_WE)
        target_include_directories(ages_pcg_${stem} PRIVATE "${AGES_NATIVE_DIR}/tests" tests tests/nodes)
    endforeach()

    # Two builds of the whole library with the stub nodes inside, for the swap test.
    if(TARGET ages_pcg_test_swap)
        get_target_property(pcg_all_sources ages_pcg_obj SOURCES)
        # Variants 3 and 4 have an incompatible state format (src/plugin.cpp,
        # PCG_TEST_SCHEMA_VARIANT): the swap test checks that both are refused.
        foreach(variant 1 2 3 4)
            set(lib ages_pcg_swap${variant})
            set(schema_variant 0)
            if(variant GREATER 2)
                math(EXPR schema_variant "${variant} - 2")
            endif()
            add_library(${lib}_obj OBJECT ${pcg_all_sources} tests/runtime/stub_nodes.cpp)
            ages_apply_flags(${lib}_obj)
            target_compile_definitions(${lib}_obj PRIVATE PCG_TEST_STUBS PCG_TEST_VARIANT=${variant}
                PCG_TEST_SCHEMA_VARIANT=${schema_variant})
            target_include_directories(${lib}_obj PRIVATE
                $<TARGET_PROPERTY:ages_pcg_obj,INTERFACE_INCLUDE_DIRECTORIES>
                "${AGES_NATIVE_DIR}/tests" tests)
            target_link_libraries(${lib}_obj PUBLIC ages_core)
            add_library(${lib} SHARED $<TARGET_OBJECTS:${lib}_obj>)
            ages_apply_shared_link(${lib})
            set_target_properties(${lib} PROPERTIES NO_SONAME ON
                LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/swap"
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/swap")
            target_link_libraries(${lib} PRIVATE ages_core)
            add_dependencies(ages_pcg_test_swap ${lib})
        endforeach()
        target_link_libraries(ages_pcg_test_swap PRIVATE ages_loader)
        target_compile_definitions(ages_pcg_test_swap PRIVATE
            PCG_SWAP_LIB_1="$<TARGET_FILE:ages_pcg_swap1>"
            PCG_SWAP_LIB_2="$<TARGET_FILE:ages_pcg_swap2>"
            PCG_SWAP_LIB_SCHEMA2="$<TARGET_FILE:ages_pcg_swap3>"
            PCG_SWAP_LIB_STRICTLOAD="$<TARGET_FILE:ages_pcg_swap4>"
            PCG_SWAP_STAGING="${CMAKE_CURRENT_BINARY_DIR}/swap_staging")
    endif()
endif()
