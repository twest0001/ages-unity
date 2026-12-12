// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include <stdio.h>

#include "src/util.hpp"

namespace ages {
namespace pcg {

void DiagSink::report(int32_t severity, int32_t code, uint32_t pin_index, const char* fmt, ...)
{
    ages_pcg_diag d = {};
    d.severity = severity;
    d.code = code;
    d.node_index = node_index;
    d.pin_index = pin_index;
    va_list args;
    va_start(args, fmt);
    vsnprintf(d.message, sizeof d.message, fmt, args);
    va_end(args);
    SpinGuard guard(&lock);
    if (severity >= AGES_LOG_ERROR) ++errors;
    if (list.size() < 1024) list.push(d);
}

}  // namespace pcg
}  // namespace ages
