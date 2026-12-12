# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB post_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
                                         "${CMAKE_CURRENT_SOURCE_DIR}/core/*.cpp")
file(GLOB post_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
ages_add_system(post SOURCES ${post_sources} TESTS ${post_tests})
if(NOT WIN32)
    target_link_libraries(ages_post_obj PUBLIC m)
    target_link_libraries(ages_post PRIVATE m)
endif()
