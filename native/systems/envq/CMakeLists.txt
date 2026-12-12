# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Every src/*.cpp is globbed so that the perception half adds files without editing this one;
# epic/**/*.cpp is added by ages_add_system.
file(GLOB ENVQ_SOURCES CONFIGURE_DEPENDS src/*.cpp)
file(GLOB ENVQ_TESTS CONFIGURE_DEPENDS tests/test_*.cpp)
ages_add_system(envq SOURCES ${ENVQ_SOURCES} TESTS ${ENVQ_TESTS})
# libm for roundf (degree rounding in the generators).
target_link_libraries(ages_envq_obj PUBLIC m)
target_link_libraries(ages_envq PRIVATE m)
# Toy-world scenario runner and its ctests (envq track C).
include(tests/harness.cmake)
