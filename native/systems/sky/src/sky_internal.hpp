// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal data of the sky plugin. Everything here is plain data, so the state
// blob (sky_state.cpp) can write it field by field.
#ifndef AGES_SKY_INTERNAL_HPP
#define AGES_SKY_INTERNAL_HPP

#include <stddef.h>
#include <string.h>

#include "ages/core/core.hpp"
#include "epic/sky_epic_private.h"

namespace ages {
namespace sky {

using ::ages::Array;
using ::ages::HandlePool;
using ::ages::Host;

struct Sky {
    ages_sky_desc desc;
    ages_sky_quality quality;
    ages_sky_atmosphere atmosphere;
    ages_sky_height_fog height_fog;
    ages_sky_clouds clouds;
    ages_sky_light lights[AGES_SKY_MAX_LIGHTS];
    uint32_t light_count;
    uint32_t has_frame;            // last_frame_index is meaningful
    uint32_t last_frame_index;     // the host frame that last advanced the clock
    uint32_t view_count;
    uint32_t volume_count;
    double time;                   // seconds of simulation
    double wind_offset[3];         // host units, wrapped to the noise period
    // Derived from `atmosphere`; rebuilt on set and load, never saved.
    ages_sky_epic_atmosphere_setup setup;
};

struct View {
    uint64_t sky;                  // owning sky id
    ages_sky_view_desc desc;
    uint32_t frames_built;
    uint32_t fog_history_valid;
    float prev_cr_to_clip[16];     // unjittered
    double prev_camera[3];
    float prev_jitter[2];
    float prev_fog_uv_max[2];
    float fog_pre_exposure;        // pre-exposure the fog and cloud histories were written with
    ages_sky_epic_vrt_state vrt;
    uint32_t lut_key;              // 0 = LUTs not built for this view
    uint32_t distant_key;
    uint32_t ambient_key;
    uint32_t cloud_seed_key;       // 0 = noise not generated
    float ambient_light_dir[AGES_SKY_MAX_LIGHTS][3];
    ages_sky_resource_sizes sizes; // as last reported
};

struct Volume {
    uint64_t sky;
    ages_sky_fog_volume_desc desc;
};

}  // namespace sky
}  // namespace ages

struct ages_plugin_ctx {
    ::ages::Host host;
    ::ages::HandlePool skies, views, volumes;
    ::ages::Array<::ages::sky::Sky> sky_data;       // indexed by HandlePool::index
    ::ages::Array<::ages::sky::View> view_data;
    ::ages::Array<::ages::sky::Volume> volume_data;
    // Scratch for build_frame's fog-volume sort (sky_frame.cpp).
    ::ages::Array<uint64_t> sort_keys;

    explicit ages_plugin_ctx(::ages::Host h) : host(h)
    {
        skies.init(h, AGES_SKY_MAX_SKIES);
        views.init(h, AGES_SKY_MAX_SKIES * AGES_SKY_MAX_VIEWS);
        volumes.init(h, AGES_SKY_MAX_SKIES * AGES_SKY_MAX_FOG_VOLUMES);
        sky_data.init(h);
        view_data.init(h);
        volume_data.init(h);
        sort_keys.init(h, AGES_MEM_GENERAL);
    }
    void clear_state()
    {
        skies.clear();
        views.clear();
        volumes.clear();
        sky_data.clear();
        view_data.clear();
        volume_data.clear();
    }
    ::ages::sky::Sky* sky(ages_sky h)
    {
        return skies.valid(h.id) ? &sky_data[::ages::HandlePool::index(h.id)] : nullptr;
    }
    ::ages::sky::View* view(uint64_t sky_id, ages_sky_view h)
    {
        if (!views.valid(h.id)) return nullptr;
        ::ages::sky::View* v = &view_data[::ages::HandlePool::index(h.id)];
        return v->sky == sky_id ? v : nullptr;
    }
    ::ages::sky::Volume* volume(uint64_t sky_id, ages_sky_fog_volume h)
    {
        if (!volumes.valid(h.id)) return nullptr;
        ::ages::sky::Volume* v = &volume_data[::ages::HandlePool::index(h.id)];
        return v->sky == sky_id ? v : nullptr;
    }
};

namespace ages {
namespace sky {

// sky_params.cpp ------------------------------------------------------------
// Each copies the caller's block over the defaults (older, shorter blocks keep
// the defaults), checks that every float is finite, clamps and stores to `out`.
ages_result accept_quality(const ages_space& space, const ages_sky_quality* in, ages_sky_quality* out);
ages_result accept_atmosphere(const ages_space& space, const ages_sky_atmosphere* in, ages_sky_atmosphere* out);
ages_result accept_height_fog(const ages_space& space, const ages_sky_height_fog* in, ages_sky_height_fog* out);
ages_result accept_clouds(const ages_space& space, const ages_sky_clouds* in, ages_sky_clouds* out);
ages_result accept_light(const ages_space& space, const ages_sky_light* in, ages_sky_light* out);
ages_result accept_fog_volume(const ages_space& space, const ages_sky_fog_volume_desc* in, ages_sky_fog_volume_desc* out);

void default_quality(int32_t preset, ages_sky_quality* out);
void default_atmosphere(ages_sky_atmosphere* out);
void default_height_fog(ages_sky_height_fog* out);
void default_clouds(ages_sky_clouds* out);
void default_light(const ages_space& space, ages_sky_light* out);
void default_fog_volume(ages_sky_fog_volume_desc* out);

// Write `src` (whole, `bytes` long) into the caller's block, honouring the
// size and version the caller set.
ages_result write_block(void* out, const void* src, uint32_t bytes, uint32_t version);

// Rebuild `sky->setup` from `sky->atmosphere`.
void rebuild_setup(const ages_space& space, Sky* sky);

// sky_frame.cpp --------------------------------------------------------------
ages_result AGES_CALL build_frame(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_view view,
                                  const ages_sky_frame_input* input, ages_sky_frame_output* out,
                                  ages_sky_gpu_constants* out_constants, const ages_view* out_fog_volumes);
ages_result AGES_CALL light_transmittance(ages_plugin_ctx* ctx, ages_sky sky, const ages_vec3* directions,
                                          ages_sky_rgb* out_transmittance, uint32_t count);
ages_result AGES_CALL lights_evaluate(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_light_result* out_results,
                                      uint32_t count);

// sky_state.cpp ---------------------------------------------------------------
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

inline bool finite(float v) { return __builtin_isfinite(v); }
inline bool finite_all(const float* v, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        if (!finite(v[i])) return false;
    return true;
}

}  // namespace sky
}  // namespace ages

#endif
