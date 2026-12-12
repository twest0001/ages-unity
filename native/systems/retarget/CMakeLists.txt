# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
ages_add_system(retarget
    SOURCES
        src/assets.cpp
        src/ik.cpp
        src/plugin.cpp
        src/retarget.cpp
        src/retargeter_asset.cpp
        src/rig_asset.cpp
        src/settings.cpp
        src/tools.cpp
        tests/contract_check.c
    TESTS
        tests/test_ik.cpp
        tests/test_ops.cpp tests/test_retarget.cpp tests/test_tools.cpp tests/space_invariance.cpp tests/test_chain_solvers.cpp tests/timing.cpp
        tests/host_settings.cpp
)
target_link_libraries(ages_retarget_obj PUBLIC ages_animcore)
# The derived settings header (ages/epic/ages_retarget_defs.h) is for this
# system's own src/, epic/ and tests/ only.
target_include_directories(ages_retarget_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/include")
target_link_libraries(ages_retarget PRIVATE ages_animcore)
ages_add_schema2_variant(retarget src/plugin.cpp)
