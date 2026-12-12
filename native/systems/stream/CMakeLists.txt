# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# World streaming (`stream`). Sources are picked up by glob. Everything in epic/
# is added by ages_add_system.
file(GLOB stream_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB stream_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")

ages_add_system(stream SOURCES ${stream_sources} TESTS ${stream_tests})

if(AGES_BUILD_TESTS)
    # Test-only images with an incompatible state format (tests/swap/variant.cpp),
    # and the loader test that must refuse a hot swap to them. Never installed:
    # build.sh --install copies only libages_stream.
    get_target_property(stream_all_sources ages_stream_obj SOURCES)
    add_library(ages_stream_static_obj OBJECT ${stream_all_sources})
    ages_apply_flags(ages_stream_static_obj)
    target_compile_definitions(ages_stream_static_obj PRIVATE AGES_STATIC_PLUGINS)
    target_include_directories(ages_stream_static_obj PUBLIC
        $<TARGET_PROPERTY:ages_stream_obj,INCLUDE_DIRECTORIES>)
    target_link_libraries(ages_stream_static_obj PUBLIC ages_core)
    if(TARGET ages_epic)
        target_link_libraries(ages_stream_static_obj PUBLIC ages_epic)
    endif()
    foreach(variant schema2 strictload)
        string(TOUPPER ${variant} upper)
        set(lib ages_stream_${variant})
        add_library(${lib} SHARED tests/swap/variant.cpp $<TARGET_OBJECTS:ages_stream_static_obj>)
        ages_apply_flags(${lib})
        ages_apply_shared_link(${lib})
        set_target_properties(${lib} PROPERTIES NO_SONAME ON)
        target_compile_definitions(${lib} PRIVATE AGES_STREAM_VARIANT_${upper})
        target_include_directories(${lib} PRIVATE $<TARGET_PROPERTY:ages_stream_obj,INCLUDE_DIRECTORIES>)
        target_link_libraries(${lib} PRIVATE ages_core)
        if(TARGET ages_epic)
            target_link_libraries(${lib} PRIVATE ages_epic)
        endif()
    endforeach()

    add_executable(ages_stream_swap_refusal tests/swap/swap_refusal.cpp)
    ages_apply_flags(ages_stream_swap_refusal)
    target_include_directories(ages_stream_swap_refusal PRIVATE
        $<TARGET_PROPERTY:ages_stream_obj,INCLUDE_DIRECTORIES>)
    target_link_libraries(ages_stream_swap_refusal PRIVATE ages_loader ages_core)
    set_target_properties(ages_stream_swap_refusal PROPERTIES BUILD_RPATH "${AGES_OUT_DIR}")
    add_dependencies(ages_stream_swap_refusal ages_stream ages_stream_schema2 ages_stream_strictload)
    add_test(NAME ages_stream_swap_refusal
        COMMAND ages_stream_swap_refusal "${AGES_OUT_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/staging_swap")
endif()
