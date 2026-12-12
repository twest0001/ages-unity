# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
file(GLOB rigvm_compile_sources "${CMAKE_CURRENT_SOURCE_DIR}/src/compile/*.cpp")
ages_add_system(rigvm
    SOURCES
        src/assets.cpp
        src/frame.cpp
        src/hierarchy.cpp
        src/instances.cpp
        src/nodes.cpp
        src/nodes_hierarchy.cpp
        src/nodes_query.cpp
        src/plugin.cpp
        src/state.cpp
        ${rigvm_compile_sources}
        tests/contract_check.c
    TESTS
        tests/batch.cpp tests/blob_fuzz.cpp tests/compile.cpp tests/hierarchy.cpp tests/ik.cpp tests/state_roundtrip.cpp
        tests/math_nodes.cpp tests/space_invariance.cpp tests/vm_flow.cpp
)
target_link_libraries(ages_rigvm_obj PUBLIC ages_animcore)
target_include_directories(ages_rigvm_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/internal")
target_link_libraries(ages_rigvm PRIVATE ages_animcore)
ages_add_schema2_variant(rigvm src/plugin.cpp)

# animcore's cxx_shim.cpp defines operator delete as free(); under ASan that pairs with the sanitizer's operator new
# (used by std::vector in the tests), which is reported as a mismatch.
file(GLOB rigvm_test_sources "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
foreach(rigvm_test_src ${rigvm_test_sources})
    get_filename_component(rigvm_test_name "${rigvm_test_src}" NAME_WE)
    if(TEST ages_rigvm_${rigvm_test_name})
        set_tests_properties(ages_rigvm_${rigvm_test_name} PROPERTIES ENVIRONMENT "ASAN_OPTIONS=alloc_dealloc_mismatch=0")
    endif()
endforeach()

# Golden hash of the CLI scenario (20-bone aim and spring chain, 600 frames). A change here means the rig output changed.
add_test(NAME ages_rigvm_golden_cli COMMAND ages_host_cli run rigvm --frames 600)
set_tests_properties(ages_rigvm_golden_cli PROPERTIES
    PASS_REGULAR_EXPRESSION "hash ff7dc6157fbab647, trace 2a03a863af8d1971")
