# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# ages_sdf: distance fields (docs/systems/sdf/DESIGN.md).
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB sdf_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB sdf_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
ages_add_system(sdf SOURCES ${sdf_sources} TESTS ${sdf_tests})
target_include_directories(ages_sdf_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/internal")
if(NOT WIN32)
    target_link_libraries(ages_sdf_obj PUBLIC m)
    target_link_libraries(ages_sdf PRIVATE m)
endif()
