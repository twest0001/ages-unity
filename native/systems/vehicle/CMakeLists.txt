# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# src/ is our code; epic/ is compiled in by ages_add_system. Each
# tests/test_<name>.cpp becomes a ctest: the glue tests and the space invariance
# test as ages_vehicle_<name>, the others as ages_vehicle_test_<name>.
file(GLOB vehicle_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB vehicle_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp")
file(GLOB vehicle_glue_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_glue_*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_space_invariance.cpp")
list(REMOVE_ITEM vehicle_tests ${vehicle_glue_tests})
ages_add_system(vehicle SOURCES ${vehicle_sources} TESTS ${vehicle_tests})

if(AGES_BUILD_TESTS)
    foreach(test_source IN LISTS vehicle_glue_tests)
        get_filename_component(stem "${test_source}" NAME_WE)
        string(REGEX REPLACE "^test_" "" stem "${stem}")
        set(exe ages_vehicle_${stem})
        add_executable(${exe} "${test_source}")
        ages_apply_flags(${exe})
        target_link_libraries(${exe} PRIVATE ages_vehicle_obj ages_core Threads::Threads)
        add_test(NAME ${exe} COMMAND ${exe} WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endforeach()
endif()
