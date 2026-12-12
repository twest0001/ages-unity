# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Include after ages_add_system(envq ...). Builds ages_envq_cli: ages_host_cli's
# main loop with the envq scenario only, because scenarios that include the
# derived defs header may not live under hosts/. Adds its run and swaptest ctests.
if(AGES_BUILD_TESTS)
    set(THREADS_PREFER_PTHREAD_FLAG ON)
    find_package(Threads REQUIRED)
    set(envq_cli_gen "${CMAKE_CURRENT_BINARY_DIR}/envq_cli")
    file(CONFIGURE OUTPUT "${envq_cli_gen}/scenarios_list.inc" CONTENT "AGES_SCENARIO(envq)\n" @ONLY)
    add_executable(ages_envq_cli
        "${AGES_NATIVE_DIR}/hosts/cli/main.c"
        "${AGES_NATIVE_DIR}/hosts/cli/parallel.c"
        "${AGES_NATIVE_DIR}/hosts/cli/scenarios.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/scenarios_envq.cpp")
    ages_apply_flags(ages_envq_cli)
    target_compile_definitions(ages_envq_cli PRIVATE _GNU_SOURCE)
    target_include_directories(ages_envq_cli PRIVATE
        "${envq_cli_gen}"
        "${AGES_NATIVE_DIR}/hosts/cli"
        "${AGES_NATIVE_DIR}/include"
        "${AGES_NATIVE_DIR}/tests/counter"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(ages_envq_cli PRIVATE ages_loader Threads::Threads $<$<NOT:$<PLATFORM_ID:Windows>>:m>)
    add_dependencies(ages_envq_cli ages_envq)
    set_target_properties(ages_envq_cli PROPERTIES
        LINKER_LANGUAGE CXX
        RUNTIME_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:ages_envq>"
        BUILD_RPATH_USE_ORIGIN ON
        BUILD_WITH_INSTALL_RPATH ON
        INSTALL_RPATH "$ORIGIN")

    add_test(NAME ages_envq_run COMMAND ages_envq_cli run envq --frames 600)
    add_test(NAME ages_envq_swaptest
        COMMAND ages_envq_cli swaptest envq $<TARGET_FILE:ages_envq> $<TARGET_FILE:ages_envq> --frames 5000 --every 50)
    set_tests_properties(ages_envq_run ages_envq_swaptest PROPERTIES FAIL_REGULAR_EXPRESSION "envq SKIPPED")
endif()

# The axis grep gate (Linux hosts; it needs bash).
if(AGES_BUILD_TESTS AND NOT WIN32)
    add_test(NAME ages_envq_axes COMMAND bash "${AGES_NATIVE_DIR}/../scripts/check_envq_axes.sh")
endif()
