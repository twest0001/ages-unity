// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Default values (our own) and validation of the parameter blocks.
// The avoidance defaults are not here: they come from epic/.
#include <string.h>

#include "nav_internal.hpp"

namespace ages {
namespace nav {

namespace {

// False for NaN.
bool in_range(float v, float lo, float hi) { return v >= lo && v <= hi; }

ages_result check_head(uint32_t size, uint32_t version, uint32_t want_size)
{
    if (size < want_size) return AGES_ERR_INVALID_ARG;
    if (version != AGES_NAV_STRUCT_VERSION) return AGES_ERR_VERSION;
    return AGES_OK;
}

uint64_t fnv64(uint64_t h, const void* data, uint32_t size)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (uint32_t i = 0; i < size; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

}  // namespace

void default_settings(ages_nav_settings* out)
{
    ages_nav_settings s;
    memset(&s, 0, sizeof(s));
    s.size = sizeof(s);
    s.version = AGES_NAV_STRUCT_VERSION;
    s.agent_radius_m = 0.35f;
    s.agent_height_m = 1.8f;
    s.agent_max_climb_m = 0.4f;
    s.agent_max_slope = dmath::kPi * 0.25f;
    s.cell_size_m = 0.1f;
    s.cell_height_m = 0.05f;
    s.tile_cells = 64;
    s.max_edge_len_m = 12.0f;
    s.max_edge_error = 1.3f;
    s.min_region_area_m2 = 0.64f;
    s.merge_region_area_m2 = 4.0f;
    s.verts_per_poly = 6;
    s.detail_sample_dist_m = 0.6f;
    s.detail_sample_error_m = 0.05f;
    *out = s;
}

void default_filter(ages_nav_filter* out)
{
    out->size = sizeof(*out);
    out->version = AGES_NAV_STRUCT_VERSION;
    out->include_areas = ~uint64_t(1);  // every area but AGES_NAV_AREA_NONE
    for (uint32_t i = 0; i < AGES_NAV_MAX_AREAS; ++i) out->cost[i] = 1.0f;
}

void default_agent_params(ages_nav_agent_params* out)
{
    ages_nav_agent_params p;
    memset(&p, 0, sizeof(p));
    p.size = sizeof(p);
    p.version = AGES_NAV_STRUCT_VERSION;
    p.max_speed_m = 3.5f;
    p.max_accel_m = 8.0f;
    p.acceptance_radius_m = 0.1f;
    p.look_ahead_s = 1.0f;
    p.reaction_s = 0.3f;
    p.block_check_interval_s = 0.5f;
    p.block_min_move_m = 0.1f;
    p.block_sample_count = 10;
    p.flags = AGES_NAV_AGENT_AVOID | AGES_NAV_AGENT_OBSTACLE | AGES_NAV_AGENT_CORRIDOR;
    *out = p;
}

ages_result check_settings(const ages_nav_settings* s)
{
    if (!s) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_head(s->size, s->version, sizeof(*s));
    if (r != AGES_OK) return r;
    const bool ok = in_range(s->agent_radius_m, 0.01f, 50.0f) && in_range(s->agent_height_m, 0.05f, 100.0f) &&
                    in_range(s->agent_max_climb_m, 0.0f, s->agent_height_m) &&
                    in_range(s->agent_max_slope, 0.0f, dmath::kPi * 0.5f) &&
                    in_range(s->cell_size_m, 0.01f, 10.0f) && in_range(s->cell_height_m, 0.01f, 10.0f) &&
                    s->tile_cells >= 16 && s->tile_cells <= 512 && in_range(s->max_edge_len_m, 0.0f, 1000.0f) &&
                    in_range(s->max_edge_error, 0.1f, 10.0f) && in_range(s->min_region_area_m2, 0.0f, 1.0e6f) &&
                    in_range(s->merge_region_area_m2, 0.0f, 1.0e6f) && s->verts_per_poly >= 3 &&
                    s->verts_per_poly <= 6 && in_range(s->detail_sample_dist_m, 0.0f, 100.0f) &&
                    in_range(s->detail_sample_error_m, 0.0f, 100.0f) &&
                    // The agent's height and radius must stay within what one voxel column
                    // and tile border can express.
                    s->agent_height_m / s->cell_height_m <= 255.0f * 8.0f &&
                    s->agent_radius_m / s->cell_size_m <= 64.0f;
    return ok ? AGES_OK : AGES_ERR_INVALID_ARG;
}

ages_result check_filter(const ages_nav_filter* f)
{
    if (!f) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_head(f->size, f->version, sizeof(*f));
    if (r != AGES_OK) return r;
    for (uint32_t i = 0; i < AGES_NAV_MAX_AREAS; ++i)
        if (!in_range(f->cost[i], 1.0f, 1.0e6f)) return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

ages_result check_agent_params(const ages_nav_agent_params* p)
{
    if (!p) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_head(p->size, p->version, sizeof(*p));
    if (r != AGES_OK) return r;
    const bool ok = in_range(p->max_speed_m, 0.0f, 1000.0f) && in_range(p->max_accel_m, 0.0f, 10000.0f) &&
                    in_range(p->radius_m, 0.0f, 50.0f) && in_range(p->acceptance_radius_m, 0.0f, 100.0f) &&
                    in_range(p->look_ahead_s, 0.01f, 10.0f) && in_range(p->reaction_s, 0.01f, 10.0f) &&
                    in_range(p->block_check_interval_s, 0.0f, 60.0f) &&
                    in_range(p->block_min_move_m, 0.0f, 100.0f) && p->block_sample_count >= 2 &&
                    p->block_sample_count <= 16 && p->filter_slot < AGES_NAV_MAX_FILTERS &&
                    p->avoid_profile < AGES_NAV_MAX_AVOID_PROFILES;
    return ok ? AGES_OK : AGES_ERR_INVALID_ARG;
}

uint64_t settings_hash(const ages_nav_settings& s)
{
    // Everything after size/version up to the reserved words; no padding in there.
    const uint32_t first = 8, last = uint32_t(sizeof(s)) - 8;
    return fnv64(14695981039346656037ull, reinterpret_cast<const uint8_t*>(&s) + first, last - first);
}

}  // namespace nav
}  // namespace ages
