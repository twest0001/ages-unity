# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# The library must take its transcendental maths from src/amath (the same bits on
# every platform), never from libm.   cmake -DNM=nm -DLIB=lib.so -P check_no_libm.cmake
execute_process(COMMAND ${NM} -D --undefined-only ${LIB} OUTPUT_VARIABLE symbols RESULT_VARIABLE failed)
if(failed)
    message(FATAL_ERROR "nm failed on ${LIB}")
endif()
string(REGEX MATCHALL " U (a?(sin|cos|tan)h?|atan2|sincos|exp(2|10|m1)?|log(2|10|1p)?|pow|cbrt)[fl]?(@[A-Za-z0-9_.]+)?\n"
       found "${symbols}")
if(found)
    message(FATAL_ERROR "libm imports:\n${found}")
endif()
