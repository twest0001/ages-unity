// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Per-frame fan-out (docs/systems/phys/DESIGN.md section 6). Uses
// host->parallel_for only when the host says it may be called every frame;
// otherwise runs inline. Callers write only items of their own range, so results do
// not depend on the worker count.
#ifndef AGES_PHYS_SRC_PARALLEL_HPP
#define AGES_PHYS_SRC_PARALLEL_HPP

#include "world.hpp"

namespace ages {
namespace phys {

// Upper bound on worker_index + 1 for phys_parallel_for in this world.
inline uint32_t phys_worker_count(const World& world)
{
    const ages_host_api* host = world.ctx->host.api();
    if ((world.config.flags & AGES_PHYS_WORLD_SERIAL) || !world.ctx->host.frame_parallel()) return 1;
    const uint32_t n = host->worker_count(host->user);
    return n ? n : 1;
}

// fn(begin, end, worker_index) over [0, count) in ranges of about `grain`.
template <class Fn>
void phys_parallel_for(World& world, uint32_t count, uint32_t grain, Fn&& fn)
{
    if (!count) return;
    if (count <= grain || phys_worker_count(world) <= 1) {
        fn(uint32_t(0), count, uint32_t(0));
        return;
    }
    struct Thunk {
        static void AGES_CALL run(void* user, uint32_t begin, uint32_t end, uint32_t worker)
        {
            (*static_cast<Fn*>(user))(begin, end, worker);
        }
    };
    const ages_host_api* host = world.ctx->host.api();
    ++world.stats.parallel_calls;
    host->parallel_for(host->user, count, grain, &Thunk::run, &fn);
}

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_SRC_PARALLEL_HPP
