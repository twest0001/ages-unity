# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Compile and link rules from docs/ARCHITECTURE.md sections 3 (unload hygiene) and 6.

# Flags for every AGES target.
function(ages_apply_flags target)
    set_target_properties(${target} PROPERTIES
        C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
        C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
        POSITION_INDEPENDENT_CODE ON)
    target_compile_options(${target} PRIVATE
        -Wall -Wextra -Werror -ffp-contract=off -fno-math-errno
        $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-threadsafe-statics>
        $<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>)
    if(WIN32)
        target_compile_definitions(${target} PRIVATE __USE_MINGW_ANSI_STDIO=1)
    endif()
endfunction()

# Link rules for a library the loader opens (and for the loader itself):
# no libstdc++, no unresolved symbols, nothing exported by accident.
function(ages_apply_shared_link target)
    set_target_properties(${target} PROPERTIES
        LINKER_LANGUAGE CXX
        LIBRARY_OUTPUT_DIRECTORY "${AGES_OUT_DIR}"
        RUNTIME_OUTPUT_DIRECTORY "${AGES_OUT_DIR}")
    target_link_options(${target} PRIVATE -nostdlib++)
    if(WIN32)
        set_target_properties(${target} PROPERTIES PREFIX "")
    else()
        # g++ links libgcc_s by default; only libc and libm may be NEEDED.
        target_link_options(${target} PRIVATE -static-libgcc -Wl,--exclude-libs,ALL)
        if(NOT AGES_SANITIZE)
            target_link_options(${target} PRIVATE -Wl,-z,defs)
        endif()
    endif()
endfunction()
