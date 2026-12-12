// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "ages/animcore/scratch.hpp"

namespace ages {
namespace anim {

bool Scratch::init(Host host)
{
    shutdown();
    host_ = host;
    const ages_host_api* api = host.api();
    workers_ = api->worker_count ? api->worker_count(api->user) : 1;
    if (workers_ == 0) workers_ = 1;
    return workers_ <= 4096;
}

void Scratch::shutdown()
{
    if (memory_) host_.free(memory_);
    memory_ = nullptr;
    per_worker_ = 0;
}

bool Scratch::reserve_bytes(uint64_t per_worker)
{
    if (per_worker <= per_worker_) return true;
    if (!host_.ok() || workers_ == 0 || per_worker > (uint64_t(1) << 28)) return false;
    const uint64_t rounded = (per_worker + 63u) & ~uint64_t(63);
    uint8_t* memory = static_cast<uint8_t*>(host_.alloc_bytes(rounded * workers_, 16, AGES_MEM_STATE));
    if (!memory) return false;
    if (memory_) host_.free(memory_);
    memory_ = memory;
    per_worker_ = rounded;
    return true;
}

}  // namespace anim
}  // namespace ages
