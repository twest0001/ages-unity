// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "ages/core/host.hpp"

#include <stdio.h>

namespace ages {

void* Host::alloc_bytes(uint64_t size, uint64_t align, uint32_t tag) const
{
    if (!api_ || size == 0) return nullptr;
    return api_->mem_alloc(api_->user, size, align, tag);
}

void Host::free(void* ptr) const
{
    if (api_ && ptr) api_->mem_free(api_->user, ptr);
}

void Host::vlogf(int32_t level, const char* system, const char* fmt, va_list args) const
{
    if (!api_ || !api_->log) return;
    char buffer[512];
    vsnprintf(buffer, sizeof buffer, fmt, args);
    api_->log(api_->user, level, system, buffer);
}

void Host::logf(int32_t level, const char* system, const char* fmt, ...) const
{
    va_list args;
    va_start(args, fmt);
    vlogf(level, system, fmt, args);
    va_end(args);
}

}  // namespace ages
