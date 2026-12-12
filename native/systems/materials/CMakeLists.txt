# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB materials_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB materials_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
# Until track A adds the plugin entry point there is no library to build; this
# keeps the rest of the native tree building.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/materials_plugin.cpp")
    ages_add_system(materials SOURCES ${materials_sources} TESTS ${materials_tests})
endif()
