# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB gi_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB gi_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
ages_add_system(gi SOURCES ${gi_sources} TESTS ${gi_tests})
if(NOT WIN32)
    target_link_libraries(ages_gi_obj PUBLIC m)
    target_link_libraries(ages_gi PRIVATE m)
endif()
