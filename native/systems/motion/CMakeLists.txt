# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# ages_motion. epic/ is picked up by ages_add_system; ages_animcore (our own
# static library) provides the asset registry, clip sampling and Space.
ages_add_system(motion
    SOURCES
        src/inertializer.cpp
        src/kdtree.cpp src/mm_asset.cpp src/mm_character.cpp src/mm_cook.cpp
        src/motion.cpp
        src/pca.cpp src/pose_warper.cpp src/settings.cpp
        src/trajectory.cpp
        src/warper.cpp
        tests/contract_check.c
    TESTS
        tests/test_inertial.cpp
        tests/test_mm_database.cpp
        tests/test_mm_character.cpp
        tests/test_warper.cpp
        tests/test_pose_warper.cpp
        tests/test_structures.cpp
        tests/test_api.cpp
        tests/space_invariance.cpp
        tests/host_settings.cpp)
target_link_libraries(ages_motion_obj PUBLIC ages_animcore)
# The derived settings header (ages/epic/ages_motion_defs.h) is for this system's
# own src/, epic/ and tests/ only.
target_include_directories(ages_motion_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/include")
target_link_libraries(ages_motion PRIVATE ages_animcore)
ages_add_schema2_variant(motion src/motion.cpp)
