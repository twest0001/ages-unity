# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
ages_add_system(dialog
    SOURCES src/dialog_plugin.cpp src/dialog_asset.cpp src/dialog_state.cpp
    TESTS tests/test_flow.cpp tests/test_state.cpp tests/test_fuzz.cpp)

# GCC 15 reports a false free-nonheap-object from std::vector inlined in the test.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND TARGET ages_dialog_test_flow)
    target_compile_options(ages_dialog_test_flow PRIVATE -Wno-free-nonheap-object)
endif()
