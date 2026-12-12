# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# The texgraph system (docs/systems/texgraph/DESIGN.md). epic/ sources, once
# there are any, are added by ages_add_system itself.
file(GLOB tg_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB tg_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp")
ages_add_system(texgraph SOURCES ${tg_sources} TESTS ${tg_tests})
