# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB volume_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB volume_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
ages_add_system(volume SOURCES ${volume_sources} TESTS ${volume_tests})
if(NOT WIN32)
    target_link_libraries(ages_volume_obj PUBLIC m)
    target_link_libraries(ages_volume PRIVATE m)
endif()
