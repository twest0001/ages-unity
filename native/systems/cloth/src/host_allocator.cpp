// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// HostAllocator (asset_view.hpp): the host allocator as the cook code sees it.
#include "asset_view.hpp"

namespace ages {
namespace cloth {

void* HostAllocator::alloc(uint64_t size, uint64_t align) const
{
    return size ? host->mem_alloc(host->user, size, align, AGES_MEM_TEMP) : nullptr;
}

void HostAllocator::free(void* p) const
{
    if (p) host->mem_free(host->user, p);
}

}  // namespace cloth
}  // namespace ages
