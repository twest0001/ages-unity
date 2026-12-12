# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Build settings of the surface ops (track C), included by this directory's
# CMakeLists.txt after ages_geom_obj exists.

# Third-party code, vendored unmodified and configured by macros.
include("${AGES_NATIVE_DIR}/third_party/eigen/ages.cmake")
include("${AGES_NATIVE_DIR}/third_party/mikktspace/ages.cmake")
include("${AGES_NATIVE_DIR}/third_party/xatlas/ages.cmake")

# GCC false positive in the inlined triangle clipper (IntrTriangle2Triangle2),
# as for spatial.cpp.
file(GLOB AGES_GEOM_SURFACE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ops_surface.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_surface_*.cpp")
set_property(SOURCE ${AGES_GEOM_SURFACE_SOURCES} APPEND PROPERTY COMPILE_OPTIONS
    "$<$<CXX_COMPILER_ID:GNU>:-Wno-array-bounds>" "$<$<CXX_COMPILER_ID:GNU>:-Wno-stringop-overflow>")

# GCC false positive in Eigen's sparse solvers when inlined (UV unwrapping).
set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/epic/DynamicMesh/Private/Solvers/Internal/MeshUVSolver.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/DynamicMesh/Private/Solvers/Internal/MatrixSolver.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/DynamicMesh/Private/Solvers/Internal/PowerMethodSolver.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/DynamicMesh/Private/Solvers/Internal/SparseMatrix.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/DynamicMesh/Private/Solvers/Internal/DenseMatrix.cpp"
    APPEND PROPERTY COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:GNU>:-Wno-alloc-size-larger-than>")

# The UV solvers include each other as "Solvers/Internal/...".
target_include_directories(ages_geom_obj SYSTEM PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/epic/DynamicMesh/Private")
