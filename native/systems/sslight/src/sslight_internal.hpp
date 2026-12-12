// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal data of the sslight plugin. Plain data only, so the state blob
// (sslight_state.cpp) can write it.
#ifndef AGES_SSLIGHT_INTERNAL_HPP
#define AGES_SSLIGHT_INTERNAL_HPP

#include <stddef.h>
#include <string.h>

#include "ages/core/core.hpp"
#include "ages/epic/ages_sslight_epic.h"

namespace ages {
namespace sslight {

using ::ages::Array;
using ::ages::HandlePool;
using ::ages::Host;

struct View {
    ages_sslight_view_desc desc;
    ages_sslight_settings settings;
    uint32_t frames_built;
    uint32_t history_flags;              // AGES_SSLIGHT_HISTORY_* written last frame
    float prev_cr_to_view[16];
    float prev_view_to_clip[16];         // unjittered
    double prev_camera[3];
    float prev_jitter[2];
    float prev_pre_exposure;
    ages_sslight_resource_sizes sizes;   // as last reported
    uint32_t profile_version_seen;
};

inline bool finite_f(float v) { return __builtin_isfinite(v); }

inline bool finite_all(const float* v, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
        if (!finite_f(v[i])) return false;
    return true;
}

// Validate and clamp a block from the caller (setters and state load).
ages_result accept_settings(const ages_sslight_settings* in, ages_sslight_settings* out);
ages_result accept_profile(const ages_sslight_profile_desc* in, ages_sslight_profile_desc* out);

ages_result AGES_CALL build_frame(ages_plugin_ctx* ctx, ages_sslight_view view,
                                  const ages_sslight_frame_input* input,
                                  ages_sslight_frame_output* out_frame,
                                  ages_sslight_gpu_constants* out_constants);
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

}  // namespace sslight
}  // namespace ages

struct ages_plugin_ctx {
    ::ages::Host host;
    ::ages::HandlePool views, profiles;
    ::ages::Array<::ages::sslight::View> view_data;        // indexed by HandlePool::index
    ::ages::Array<ages_sslight_profile_desc> profile_data;
    uint32_t profile_version;                              // bumped on every profile change

    explicit ages_plugin_ctx(::ages::Host h) : host(h), profile_version(1u)
    {
        views.init(h, AGES_SSLIGHT_MAX_VIEWS);
        profiles.init(h, AGES_SSLIGHT_MAX_PROFILES);
        view_data.init(h);
        profile_data.init(h);
    }
    void clear_state()
    {
        views.clear();
        profiles.clear();
        view_data.clear();
        profile_data.clear();
        profile_version = 1u;
    }
    ::ages::sslight::View* view(ages_sslight_view v)
    {
        return views.valid(v.id) ? &view_data[::ages::HandlePool::index(v.id)] : nullptr;
    }
    // Highest profile table index in use + 1 (1 when there is none: row 0).
    uint32_t profile_rows() const
    {
        uint32_t rows = 1u;
        for (uint32_t i = 0; i < profiles.size(); ++i) {
            const uint32_t r = profiles.index_at(i) + 2u;
            if (r > rows) rows = r;
        }
        return rows;
    }
};

#endif
