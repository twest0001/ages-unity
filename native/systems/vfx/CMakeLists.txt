# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
# The library does not link until epic/ implements internal/ages/vfx_kernel.h.
file(GLOB vfx_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB vfx_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
ages_add_system(vfx SOURCES ${vfx_sources} TESTS ${vfx_tests})
target_include_directories(ages_vfx_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/internal")
if(NOT WIN32)
    target_link_libraries(ages_vfx_obj PUBLIC m)
    target_link_libraries(ages_vfx PRIVATE m)
endif()
