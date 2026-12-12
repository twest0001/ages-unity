// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internals of the "nav" plugin shared between its own source files.
#ifndef AGES_NAV_INTERNAL_HPP
#define AGES_NAV_INTERNAL_HPP

#include "ages/ages_nav.h"
#include "ages/core/core.hpp"

namespace ages {
namespace nav {

// ---- space ------------------------------------------------------------------
// The navmesh library underneath is Y-up. Internal coordinates are
// (x, y, z) = (right, up, forward). The mapping is orthonormal, so it is a
// rotation or a reflection; a reflection reverses triangle winding.
struct SpaceMap {
    ages_vec3 right, up, forward;
    float units_per_meter;
    bool reflects;

    static SpaceMap from(const ages_space& s)
    {
        SpaceMap m;
        m.right = s.right;
        m.up = s.up;
        m.forward = s.forward;
        m.units_per_meter = 1.0f / s.meters_per_unit;
        m.reflects = dmath::dot(s.right, dmath::cross(s.up, s.forward)) < 0.0f;
        return m;
    }
    void to_internal(const ages_vec3& host, float out[3]) const
    {
        out[0] = dmath::dot(host, right);
        out[1] = dmath::dot(host, up);
        out[2] = dmath::dot(host, forward);
    }
    ages_vec3 to_host(const float in[3]) const
    {
        return dmath::add(dmath::add(dmath::scale(right, in[0]), dmath::scale(up, in[1])),
                          dmath::scale(forward, in[2]));
    }
};

inline bool finite(float v) { return __builtin_isfinite(v); }
inline bool finite(const ages_vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); }

// ---- parameters (nav_params.cpp) --------------------------------------------
void default_settings(ages_nav_settings* out);
void default_filter(ages_nav_filter* out);
void default_agent_params(ages_nav_agent_params* out);
// AGES_OK, AGES_ERR_INVALID_ARG or AGES_ERR_VERSION. Nothing is modified.
ages_result check_settings(const ages_nav_settings* s);
ages_result check_filter(const ages_nav_filter* f);
ages_result check_agent_params(const ages_nav_agent_params* p);
// Identifies the settings that change tile geometry (stored in assets).
uint64_t settings_hash(const ages_nav_settings& s);

// ---- neighbour grid (nav_grid.cpp) -------------------------------------------
// Built once per frame in update_begin, then read by every update_range job.
struct GridItem {
    int32_t cx, cz;
    uint32_t agent;  // dense agent index, ascending with agent id
    uint32_t _pad;
};

struct Neighbour {
    float dist_sq;
    uint32_t agent;
};

class NeighbourGrid {
public:
    void init(Host host) { items_.init(host, AGES_MEM_TEMP); }
    // MAIN. positions[i] is agent i. cell_size > 0, host units.
    bool build(const SpaceMap& space, const ages_vec3* positions, uint32_t count, float cell_size);
    // Any thread after build. The closest agents within `radius` (<= cell_size)
    // and within `max_height` along up, nearest first, ties by index. `self` is
    // skipped. Returns how many were written, at most `capacity`.
    uint32_t query(const SpaceMap& space, const ages_vec3* positions, uint32_t self, float radius,
                   float max_height, Neighbour* out, uint32_t capacity) const;

private:
    uint32_t lower_bound(int32_t cx, int32_t cz) const;
    Array<GridItem> items_;
    float cell_size_ = 1.0f;
};

// ---- cooked tile asset (nav_asset.cpp) ---------------------------------------
struct AssetView {
    ages_nav_asset_header header;
    const uint8_t* blob;
};

// Checks the container only: header, settings, tile table, ranges and CRC. The
// bytes of each tile must ALSO pass the Detour tile check before addTile.
ages_result open_asset(const void* blob, uint64_t blob_size, AssetView* out);
// Tile table entry `i < header.tile_count` of an opened asset.
ages_nav_asset_tile asset_tile(const AssetView& view, uint32_t i);

}  // namespace nav
}  // namespace ages

#endif
