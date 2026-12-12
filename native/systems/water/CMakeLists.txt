# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB water_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB water_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
ages_add_system(water SOURCES ${water_sources} TESTS ${water_tests})
if(NOT WIN32)
    target_link_libraries(ages_water_obj PUBLIC m)
    target_link_libraries(ages_water PRIVATE m)
endif()
