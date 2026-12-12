# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# ages_destruct (docs/systems/destruct/DESIGN.md). epic/ sources are added by
# ages_add_system itself.
file(GLOB destruct_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB destruct_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
if(NOT destruct_sources)
    return()
endif()
ages_add_system(destruct SOURCES ${destruct_sources} TESTS ${destruct_tests})
target_include_directories(ages_destruct_obj PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/internal"
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(NOT WIN32)
    target_link_libraries(ages_destruct_obj PUBLIC m)
    target_link_libraries(ages_destruct PRIVATE m)
endif()
