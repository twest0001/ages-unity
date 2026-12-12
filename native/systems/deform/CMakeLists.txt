# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB deform_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB deform_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")

# The HLSL templates become a generated source file.
file(GLOB deform_hlsl CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/hlsl/*.hlsl" "${CMAKE_CURRENT_SOURCE_DIR}/epic/hlsl/*.hlsl")
set(deform_hlsl_cpp "${CMAKE_CURRENT_BINARY_DIR}/ages_deform_hlsl.cpp")
add_custom_command(OUTPUT "${deform_hlsl_cpp}"
    COMMAND ${CMAKE_COMMAND} "-DOUT=${deform_hlsl_cpp}" "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_hlsl.cmake"
    DEPENDS ${deform_hlsl} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_hlsl.cmake"
    VERBATIM)

ages_add_system(deform SOURCES ${deform_sources} "${deform_hlsl_cpp}" TESTS ${deform_tests})
target_include_directories(ages_deform_obj PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/epic/internal")
if(NOT WIN32)
    target_link_libraries(ages_deform_obj PUBLIC m)
    target_link_libraries(ages_deform PRIVATE m)
endif()
