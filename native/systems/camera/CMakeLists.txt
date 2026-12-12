# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB camera_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB camera_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
ages_add_system(camera SOURCES ${camera_sources} TESTS ${camera_tests})
target_include_directories(ages_camera_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/internal")
if(NOT WIN32)
    target_link_libraries(ages_camera_obj PUBLIC m)
    target_link_libraries(ages_camera PRIVATE m)
endif()
