// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// alloc.cpp - sim_alloc / sim_free over ages_host_api. With no host bound (the
// ctests that drive VehicleSim directly) the C heap is used. Each block records
// the allocator that made it, so it is always freed by that one.

#include <stdint.h>
#include <stdlib.h>

#include "alloc.hpp"
#include "vehicle_sim.hpp"

namespace ages {
namespace vehicle {
namespace {

struct Header {
    const ages_host_api* host; // null: malloc
    void* base;
};

const ages_host_api* g_host = nullptr;
uint32_t g_binds = 0;

} // namespace

void sim_alloc_bind(const ages_host_api* host)
{
    if (g_binds++ == 0) g_host = host;
}

void sim_alloc_unbind()
{
    if (g_binds != 0 && --g_binds == 0) g_host = nullptr;
}

void* sim_alloc(uint64_t bytes, uint64_t align)
{
    if (bytes == 0) return nullptr;
    if (align < alignof(Header)) align = alignof(Header);
    if ((align & (align - 1)) != 0 || align > 4096 || bytes > (uint64_t(1) << 40)) return nullptr;
    const uint64_t total = bytes + align + sizeof(Header);
    const ages_host_api* host = g_host;
    void* base = host ? host->mem_alloc(host->user, total, align, AGES_MEM_STATE)
                      : ::malloc(static_cast<size_t>(total));
    if (!base) return nullptr;
    const uintptr_t at = (reinterpret_cast<uintptr_t>(base) + sizeof(Header) + (align - 1))
                         & ~static_cast<uintptr_t>(align - 1);
    Header* header = reinterpret_cast<Header*>(at) - 1;
    header->host = host;
    header->base = base;
    return reinterpret_cast<void*>(at);
}

void sim_free(void* p)
{
    if (!p) return;
    const Header header = *(reinterpret_cast<Header*>(p) - 1);
    if (header.host) header.host->mem_free(header.host->user, header.base);
    else ::free(header.base);
}

} // namespace vehicle
} // namespace ages
