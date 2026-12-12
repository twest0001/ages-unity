# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Makes the vendored Eigen available to ages_geom_obj. Include from the geom CMakeLists.
target_include_directories(ages_geom_obj SYSTEM PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
target_compile_definitions(ages_geom_obj PUBLIC EIGEN_MPL2_ONLY EIGEN_NO_DEBUG)
