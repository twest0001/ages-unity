# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Recast/Detour v1.6.0 is vendored in native/third_party/recastnavigation (MIT, unmodified).
set(recast_dir "${AGES_NATIVE_DIR}/third_party/recastnavigation")
file(GLOB nav_vendor CONFIGURE_DEPENDS "${recast_dir}/Recast/Source/*.cpp" "${recast_dir}/Detour/Source/*.cpp" "${recast_dir}/DetourCrowd/Source/*.cpp")
set_source_files_properties(${nav_vendor} PROPERTIES COMPILE_OPTIONS "-w")
file(GLOB nav_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
# The no-op operator delete is for the shared library only; tests keep the C++ runtime's.
list(REMOVE_ITEM nav_sources "${CMAKE_CURRENT_SOURCE_DIR}/src/nav_cxx.cpp")
file(GLOB nav_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
ages_add_system(nav SOURCES ${nav_sources} ${nav_vendor} TESTS ${nav_tests})
target_include_directories(ages_nav_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/internal"
    "${recast_dir}/Recast/Include" "${recast_dir}/Detour/Include" "${recast_dir}/DetourCrowd/Include")
target_compile_definitions(ages_nav_obj PUBLIC DT_VIRTUAL_QUERYFILTER RC_DISABLE_ASSERTS DT_DISABLE_ASSERTS)
target_sources(ages_nav PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/nav_cxx.cpp")
if(NOT WIN32)
    target_link_options(ages_nav PRIVATE "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map")
    target_link_libraries(ages_nav_obj PUBLIC m)
    target_link_libraries(ages_nav PRIVATE m)
endif()
# contract_world skips its cook section (known stub) and exits 77 when the rest passes.
if(AGES_BUILD_TESTS AND TARGET ages_nav_contract_world)
    set_tests_properties(ages_nav_contract_world PROPERTIES SKIP_RETURN_CODE 77)
endif()
