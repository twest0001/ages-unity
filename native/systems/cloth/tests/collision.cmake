# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Track B's tests, included by ../CMakeLists.txt. The ctest names are
# ages_cloth_<file stem>, so run them with: ctest -R "^ages_cloth_cloth_(collision|self)_"
list(APPEND CLOTH_COLLISION_TESTS
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/cloth_collision_phi.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/cloth_collision_drop.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/cloth_self_layers.cpp")
