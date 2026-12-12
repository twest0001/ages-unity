# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
ages_add_system(animgraph
    SOURCES
        src/asset_kinds.cpp
        src/context.cpp
        src/cook_media.cpp
        src/evaluate.cpp
        src/graph_blob.cpp
        src/graph_cook.cpp
        src/instance.cpp
        src/plugin.cpp
        src/state.cpp
        src/state_machine.cpp
        tests/contract_check.c
    TESTS
        tests/test_graph.cpp tests/test_state_machine.cpp tests/test_sync.cpp tests/fuzz_blobs.cpp
)
target_link_libraries(ages_animgraph_obj PUBLIC ages_animcore)
# Derived helpers shared by this system's src/ and epic/ only.
target_include_directories(ages_animgraph_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/internal")
target_link_libraries(ages_animgraph PRIVATE ages_animcore)
