# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB manylight_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB manylight_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
ages_add_system(manylight SOURCES ${manylight_sources} TESTS ${manylight_tests})
target_include_directories(ages_manylight_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/internal")
if(NOT WIN32)
    target_link_libraries(ages_manylight_obj PUBLIC m)
    target_link_libraries(ages_manylight PRIVATE m)
endif()
