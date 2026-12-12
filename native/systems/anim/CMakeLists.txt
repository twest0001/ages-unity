# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# ages_animcore (our own code, linked into every animation library) and ages_anim.
add_library(ages_animcore STATIC
    animcore/src/asset_blob.cpp
    animcore/src/clip_blob.cpp
    animcore/src/codec_acl.cpp
    animcore/src/cxx_shim.cpp
    animcore/src/math.cpp
    animcore/src/pose.cpp
    animcore/src/registry.cpp
    animcore/src/scratch.cpp
    animcore/src/skeleton_blob.cpp
    animcore/src/space.cpp
    animcore/src/transform.cpp)
ages_apply_flags(ages_animcore)
target_include_directories(ages_animcore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/animcore/include"
    "${AGES_NATIVE_DIR}/include")
target_link_libraries(ages_animcore PUBLIC ages_core)
target_include_directories(ages_animcore SYSTEM PRIVATE
    "${AGES_NATIVE_DIR}/third_party/acl/includes"
    "${AGES_NATIVE_DIR}/third_party/rtm/includes")

# Shared ports (native/epic/anim, header-only) use the animcore headers. Only the
# include path is shared: linking animcore into ages_epic would put it (and its
# C++ runtime shim) into every system that links ages_epic.
if(TARGET ages_epic)
    target_include_directories(ages_epic PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/animcore/include")
endif()

ages_add_system(anim
    SOURCES src/anim.cpp src/players.cpp src/state.cpp
    TESTS tests/test_players.cpp tests/test_state.cpp tests/fuzz_blobs.cpp tests/space_invariance.cpp)
target_link_libraries(ages_anim_obj PUBLIC ages_animcore)
target_link_libraries(ages_anim PRIVATE ages_animcore)

if(AGES_BUILD_TESTS)
    foreach(stem test_players test_state fuzz_blobs space_invariance)
        target_link_libraries(ages_anim_${stem} PRIVATE $<$<NOT:$<PLATFORM_ID:Windows>>:m>)
    endforeach()

    # animcore on its own (no plugin needed).
    foreach(stem test_pose test_clip)
        add_executable(ages_anim_${stem} tests/${stem}.cpp)
        ages_apply_flags(ages_anim_${stem})
        target_include_directories(ages_anim_${stem} PRIVATE "${AGES_NATIVE_DIR}")
        target_link_libraries(ages_anim_${stem} PRIVATE ages_animcore $<$<NOT:$<PLATFORM_ID:Windows>>:m>)
        add_test(NAME ages_anim_${stem} COMMAND ages_anim_${stem})
    endforeach()
endif()
ages_add_schema2_variant(anim src/anim.cpp src/state.cpp)
