# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB flesh_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB flesh_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
ages_add_system(flesh SOURCES ${flesh_sources} TESTS ${flesh_tests})
target_include_directories(ages_flesh_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/include")
if(NOT WIN32)
    target_link_libraries(ages_flesh_obj PUBLIC m)
    target_link_libraries(ages_flesh PRIVATE m)
endif()
