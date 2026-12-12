# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# src/ is our own code; epic/ holds the ported maths (EULA only). The guard lets
# the tree configure while either folder is still empty.
file(GLOB cine_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB cine_epic CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/epic/*.cpp")
file(GLOB cine_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
if(cine_sources OR cine_epic)
    ages_add_system(cine SOURCES ${cine_sources} ${cine_epic} TESTS ${cine_tests})
    target_include_directories(ages_cine_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/internal")
    if(NOT WIN32)
        target_link_libraries(ages_cine_obj PUBLIC m)
        target_link_libraries(ages_cine PRIVATE m)
    endif()
endif()
