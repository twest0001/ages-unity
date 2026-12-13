# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
ages_add_system(ik
    SOURCES src/ik_build.cpp src/ik_plugin.cpp src/ik_solve.cpp
    TESTS tests/test_limb.cpp tests/test_grip.cpp tests/test_feet.cpp tests/test_fbik.cpp tests/test_state.cpp tests/timing.cpp)
target_link_libraries(ages_ik_obj PUBLIC ages_animcore)
target_link_libraries(ages_ik PRIVATE ages_animcore)
