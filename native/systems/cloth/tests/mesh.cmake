# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Track C's tests: appends to CLOTH_MESH_TESTS (../CMakeLists.txt). A file parked
# with a .wip suffix is not matched.
file(GLOB CLOTH_C_TESTS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/cloth_mesh_*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/cloth_cook_*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/cloth_fuzz_*.cpp")
list(APPEND CLOTH_MESH_TESTS ${CLOTH_C_TESTS})
