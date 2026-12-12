# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# ages_loader: the permanent shim the engine binds (include/ages/ages_loader.h).
add_library(ages_loader SHARED
    src/host.cpp
    src/loader.cpp
    src/platform.cpp)
ages_apply_flags(ages_loader)
ages_apply_shared_link(ages_loader)
target_compile_definitions(ages_loader PRIVATE AGES_LOADER_BUILD _GNU_SOURCE)
target_include_directories(ages_loader PUBLIC "${AGES_NATIVE_DIR}/include")
target_link_libraries(ages_loader PRIVATE ages_core ${CMAKE_DL_LIBS})
