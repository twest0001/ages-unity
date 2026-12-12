# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB wind_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB wind_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
if(NOT wind_sources)
    return()  # contract headers only so far (docs/systems/wind/tracks/)
endif()
ages_add_system(wind SOURCES ${wind_sources} TESTS ${wind_tests})
target_include_directories(ages_wind_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/internal")
if(NOT WIN32)
    target_link_libraries(ages_wind_obj PUBLIC m)
    target_link_libraries(ages_wind PRIVATE m)
endif()
