# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# The audiomod system (docs/systems/audiomod/DESIGN.md). Sources and tests are
# globbed, so tracks add files without editing this one. epic/**/*.cpp is
# compiled in by ages_add_system.

# Nothing to build until the plugin entry exists (Track A, src/plugin.cpp).
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin.cpp")
    return()
endif()

file(GLOB AM_SOURCES CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB AM_TESTS CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz_*.cpp")

ages_add_system(audiomod SOURCES ${AM_SOURCES} TESTS ${AM_TESTS})

# The curve, dB and frequency maths use libm (one of the two permitted NEEDED
# entries); -z defs needs it named.
if(NOT WIN32)
    target_link_libraries(ages_audiomod_obj PUBLIC m)
    target_link_libraries(ages_audiomod PRIVATE m)
endif()

# test_realtime counts heap calls made from the AUDIO entry points.
if(AGES_BUILD_TESTS AND NOT WIN32)
    target_link_options(ages_audiomod_test_realtime PRIVATE
        "LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=aligned_alloc")
endif()
