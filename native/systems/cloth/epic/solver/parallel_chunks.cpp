// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/SoftsEvolution.cpp (PhysicsParallelFor use)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/cloth/solver.hpp"

#include "ages/ages_abi.h"

namespace ages {
namespace cloth {

namespace {

struct Fan {
    ChunkFn fn;
    void* user;
    uint32_t count;
    uint32_t grain;
};

void AGES_CALL fan_range(void* fn_user, uint32_t begin, uint32_t end, uint32_t worker_index)
{
    const Fan& fan = *static_cast<const Fan*>(fn_user);
    for (uint32_t chunk = begin; chunk < end; ++chunk) {
        const uint32_t first = chunk * fan.grain;
        const uint32_t last = fan.count - first < fan.grain ? fan.count : first + fan.grain;
        fan.fn(fan.user, chunk, first, last, worker_index);
    }
}

}  // namespace

void parallel_chunks(const Parallel& par, uint32_t count, uint32_t grain, ChunkFn fn, void* user)
{
    if (!count) return;
    if (!grain) grain = count;
    Fan fan{fn, user, count, grain};
    const uint32_t chunks = chunk_count(count, grain);
    if (chunks > 1 && par.host && par.allowed && count >= par.min_count && par.host->parallel_for) {
        par.host->parallel_for(par.host->user, chunks, 1, fan_range, &fan);
        return;
    }
    fan_range(&fan, 0, chunks, 0);
}

}  // namespace cloth
}  // namespace ages
