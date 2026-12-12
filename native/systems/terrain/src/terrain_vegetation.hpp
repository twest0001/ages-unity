// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by track B's own source files.
#ifndef AGES_TERRAIN_VEGETATION_HPP
#define AGES_TERRAIN_VEGETATION_HPP

#include "terrain_internal.hpp"

#include "ages/epic/ages_terrain_epic.h"

namespace ages::terrain {

void grass_free(ages_plugin_ctx* ctx, Terrain& terrain);
bool grass_save(ages_plugin_ctx* ctx, BlobWriter& w);
ages_result grass_load(ages_plugin_ctx* ctx, BlobReader& r);

// A local placement (right, forward, up) to a world transform; pitch in radians
// turns the mesh about its right axis before it is aligned.
ages_transform transform_of(const ages_space& space, ages_vec3 origin, const ages_terrain_epic_placement& p, bool align,
                            float pitch);

// Heapsort: no allocation and the same order everywhere.
template <class T, class Less>
void sort(T* a, uint32_t n, Less less)
{
    const auto sift = [&](uint32_t root, uint32_t end) {
        for (;;) {
            uint32_t child = root * 2u + 1u;
            if (child >= end) return;
            if (child + 1u < end && less(a[child], a[child + 1u])) ++child;
            if (!less(a[root], a[child])) return;
            const T swap = a[root];
            a[root] = a[child];
            a[child] = swap;
            root = child;
        }
    };
    for (uint32_t i = n / 2u; i-- > 0u;) sift(i, n);
    for (uint32_t end = n; end > 1u; --end) {
        const T swap = a[0];
        a[0] = a[end - 1u];
        a[end - 1u] = swap;
        sift(0u, end - 1u);
    }
}

} // namespace ages::terrain

#endif
