// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared declarations of the "manylight" library sources.
#ifndef AGES_ML_INTERNAL_HPP
#define AGES_ML_INTERNAL_HPP

#include <math.h>
#include <string.h>

#include "ages/ages_manylight.h"
#include "ages/core/core.hpp"
#include "ages/epic/ages_manylight_epic.h"

namespace ages {
namespace manylight {

constexpr uint32_t kQualityVersion = 1;
constexpr uint32_t kLightVersion = 1;
constexpr uint32_t kSceneDescVersion = 1;
constexpr uint32_t kSceneInfoVersion = 1;
constexpr uint32_t kFrameInputVersion = 1;
constexpr uint32_t kFrameOutputVersion = 1;
constexpr uint32_t kViewSlots = AGES_MANYLIGHT_MAX_SCENES * AGES_MANYLIGHT_MAX_VIEWS;
constexpr uint32_t kLightSlots = AGES_MANYLIGHT_MAX_SCENES * AGES_MANYLIGHT_MAX_LIGHTS;

struct Scene {
    ages_manylight_scene_desc desc;
    ages_manylight_quality quality;
    uint32_t light_count;
    uint32_t view_count;
};

struct Light {
    ages_manylight_light_desc desc; // accepted: finite, clamped, unit axes
    uint64_t scene;
};

// A record of the previous frame of a view, in record order (ascending slot).
struct PrevLight {
    uint64_t id;
    float power; // pre-exposed
};

struct View {
    uint64_t scene;
    double prev_camera[3];
    float prev_cr_to_clip[16];
    float prev_pre_exposure;
    uint32_t frames_built;
    uint32_t prev_width, prev_height;
    uint32_t prev_downsample_mode, prev_samples_per_pixel;
};

inline bool finite_f(float v) { return v - v == 0.0f; }
inline bool finite_d(double v) { return v - v == 0.0; }
inline float dot3(const ages_vec3& a, const ages_vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z; // AGES-AXIS-OK: dot product, no axis meaning
}
inline bool finite3(const ages_vec3& a)
{
    return finite_f(a.x) && finite_f(a.y) && finite_f(a.z); // AGES-AXIS-OK: all components
}
inline ages_vec3 scale3(const ages_vec3& a, float s)
{
    const ages_vec3 r = {a.x * s, a.y * s, a.z * s}; // AGES-AXIS-OK: all components
    return r;
}
inline ages_vec3 sub3(const ages_vec3& a, const ages_vec3& b)
{
    const ages_vec3 r = {a.x - b.x, a.y - b.y, a.z - b.z}; // AGES-AXIS-OK: all components
    return r;
}

// Write `src` (whole, `bytes` long) into the caller's block, honouring the size
// and version the caller set in its first two words.
ages_result write_block(void* out, const void* src, uint32_t bytes, uint32_t version);

// ml_objects.cpp
void preset_quality(int32_t preset, ages_manylight_quality* out);
void default_light_desc(const ages_space& space, int32_t type, ages_manylight_light_desc* out);
// Validates `in` and writes the stored form to `out`. `out` is untouched on error.
ages_result accept_light(const ages_manylight_light_desc* in, ages_manylight_light_desc* out);
ages_result accept_quality(const ages_manylight_quality* in, ages_manylight_quality* out);

} // namespace manylight
} // namespace ages

struct ages_plugin_ctx {
    ::ages::Host host;
    ::ages::HandlePool scenes, views, lights;
    ::ages::Array<::ages::manylight::Scene> scene_data; // indexed by HandlePool::index
    ::ages::Array<::ages::manylight::View> view_data;
    ::ages::Array<::ages::manylight::Light> light_data;
    ::ages::Array<::ages::manylight::PrevLight> view_prev[::ages::manylight::kViewSlots];
    ::ages::Array<::ages::manylight::PrevLight> scratch; // the frame being built

    explicit ages_plugin_ctx(::ages::Host h) : host(h)
    {
        scenes.init(h, AGES_MANYLIGHT_MAX_SCENES);
        views.init(h, ::ages::manylight::kViewSlots);
        lights.init(h, ::ages::manylight::kLightSlots);
        scene_data.init(h);
        view_data.init(h);
        light_data.init(h);
        for (uint32_t i = 0; i < ::ages::manylight::kViewSlots; ++i) view_prev[i].init(h);
        scratch.init(h);
    }
    void clear_state()
    {
        scenes.clear();
        views.clear();
        lights.clear();
        scene_data.clear();
        view_data.clear();
        light_data.clear();
        for (uint32_t i = 0; i < ::ages::manylight::kViewSlots; ++i) view_prev[i].clear();
    }
    ::ages::manylight::Scene* scene(ages_manylight_scene h)
    {
        return scenes.valid(h.id) ? &scene_data[::ages::HandlePool::index(h.id)] : nullptr;
    }
    // The view / light only if it belongs to `scene`.
    ::ages::manylight::View* view(uint64_t scene, ages_manylight_view h)
    {
        if (!views.valid(h.id)) return nullptr;
        ::ages::manylight::View* v = &view_data[::ages::HandlePool::index(h.id)];
        return v->scene == scene ? v : nullptr;
    }
    ::ages::manylight::Light* light(uint64_t scene, ages_manylight_light h)
    {
        if (!lights.valid(h.id)) return nullptr;
        ::ages::manylight::Light* l = &light_data[::ages::HandlePool::index(h.id)];
        return l->scene == scene ? l : nullptr;
    }
};

namespace ages {
namespace manylight {

// ml_frame.cpp
ages_result AGES_CALL build_frame(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_view view,
                                  const ages_manylight_frame_input* input, ages_manylight_frame_output* out,
                                  ages_manylight_gpu_constants* out_constants, const ages_view* out_lights,
                                  const ages_view* out_prev_index, const ages_view* out_power_ratio);
// ml_state.cpp
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

} // namespace manylight
} // namespace ages

#endif
