# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# The music system (docs/systems/music/DESIGN.md). epic/**/*.cpp is compiled in
# by ages_add_system. Tests are globbed, so adding a file adds a test.
file(GLOB MUS_SOURCES CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB MUS_TESTS CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz_*.cpp")

ages_add_system(music
    SOURCES ${MUS_SOURCES}
    TESTS ${MUS_TESTS})

# test_realtime counts heap calls made from inside render_range.
if(AGES_BUILD_TESTS AND NOT WIN32)
    target_link_options(ages_music_test_realtime PRIVATE
        "LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free")
endif()
