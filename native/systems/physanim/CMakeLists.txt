# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# epic/ sources are added by ages_add_system itself (native/cmake/AgesSystem.cmake).
file(GLOB physanim_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB physanim_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
# The integration test drives the real phys library through the loader: linking
# both systems' objects into one image would define ages_plugin_get twice.
list(FILTER physanim_tests EXCLUDE REGEX "/integration_test\\.cpp$")
ages_add_system(physanim SOURCES ${physanim_sources} TESTS ${physanim_tests})
# Headers only: physanim uses phys's structs and never links it.
target_include_directories(ages_physanim_obj PUBLIC
    "${AGES_NATIVE_DIR}/systems/phys/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/epic/internal")

if(AGES_BUILD_TESTS AND TARGET ages_phys AND TARGET ages_loader)
    add_executable(ages_physanim_integration_test tests/integration_test.cpp)
    ages_apply_flags(ages_physanim_integration_test)
    target_include_directories(ages_physanim_integration_test PRIVATE
        "${AGES_NATIVE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/include" "${AGES_NATIVE_DIR}/systems/phys/include")
    target_link_libraries(ages_physanim_integration_test PRIVATE ages_loader)
    set_target_properties(ages_physanim_integration_test PROPERTIES BUILD_RPATH "${AGES_OUT_DIR}")
    add_dependencies(ages_physanim_integration_test ages_phys ages_physanim)
    target_compile_definitions(ages_physanim_integration_test PRIVATE
        AGES_PHYS_LIB="$<TARGET_FILE:ages_phys>" AGES_PHYSANIM_LIB="$<TARGET_FILE:ages_physanim>")
    foreach(space unity cli)
        add_test(NAME ages_physanim_integration_${space} COMMAND ages_physanim_integration_test ${space}
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endforeach()
endif()
