# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
file(GLOB_RECURSE crowd_src CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB crowd_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp")
ages_add_system(crowd SOURCES ${crowd_src} TESTS ${crowd_tests})
