// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The functions track B provides and track A's function table calls. Lead-owned
// contract. B implements them in src/wind_bake_api.cpp and
// src/wind_foliage_api.cpp (argument checks), over its ports in epic/.
// Semantics are those of the matching ages_wind_api entries (ages_wind.h).
// All are thread-safe: no shared mutable state; memory comes from `host`.
#ifndef AGES_WIND_SPLIT_HPP
#define AGES_WIND_SPLIT_HPP

#include "ages/ages_wind.h"

namespace ages {
namespace wind {

// `out->size` and `out->version` are already checked by the caller.
void fill_default_foliage_type(const ages_space& space, ages_wind_foliage_type* out);
void fill_default_bake_input(ages_wind_bake_input* out);

ages_result bake_skeleton(const ages_host_api& host, const ages_wind_bake_input* input, const ages_writer* out);

ages_result foliage_simulate(const ages_host_api& host, const ages_wind_foliage_type* types, uint32_t type_count,
                             const ages_wind_tile_desc* tile, const ages_wind_foliage_instance* blockers,
                             uint32_t blocker_count, ages_wind_foliage_instance* out, uint32_t capacity,
                             uint32_t* out_count);

ages_result foliage_place(const ages_host_api& host, const ages_wind_foliage_type* types, uint32_t type_count,
                          const ages_wind_tile_desc* tile, const ages_wind_foliage_instance* instances,
                          const ages_wind_ground_hit* hits, uint32_t count, ages_transform* out_transforms,
                          uint32_t* out_source, uint32_t* out_count);

}  // namespace wind
}  // namespace ages

#endif
