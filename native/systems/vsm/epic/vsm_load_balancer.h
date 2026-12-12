// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/InstanceCulling/InstanceCullingLoadBalancer.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Splits instance ranges into work items of at most one thread group.
#ifndef AGES_VSM_LOAD_BALANCER_H
#define AGES_VSM_LOAD_BALANCER_H

#include <stdint.h>

#include "ages/ages_vsm.h"

namespace ages {
namespace vsm {

inline uint32_t batch_count(uint32_t instances)
{
    return instances / AGES_VSM_INVALIDATION_BATCH + (instances % AGES_VSM_INVALIDATION_BATCH ? 1u : 0u);
}

// Appends the batches of one instance range with one payload; returns the new count.
inline uint32_t add_batches(uint32_t first, uint32_t instances, uint32_t payload, ages_vsm_invalidation_item* out,
                            uint32_t at)
{
    for (uint32_t done = 0; done < instances; done += AGES_VSM_INVALIDATION_BATCH) {
        const uint32_t left = instances - done;
        const uint32_t n = left < AGES_VSM_INVALIDATION_BATCH ? left : AGES_VSM_INVALIDATION_BATCH;
        out[at++] = ages_vsm_invalidation_item{first + done, n, payload, 0u};
        if (n == left) break;
    }
    return at;
}

}  // namespace vsm
}  // namespace ages

#endif
