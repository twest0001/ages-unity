// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "manylight" plugin: descriptor, function table and handles. The per-frame
// work is in ml_frame.cpp, the state blob in ml_state.cpp.
#include "ml_internal.hpp"

namespace ages {
namespace manylight {
namespace {

// A new id from `pool` with a zeroed record behind it, or 0.
template <class T>
uint64_t add_record(HandlePool& pool, Array<T>& data)
{
    const uint64_t id = pool.alloc();
    if (id == AGES_NULL_ID) return AGES_NULL_ID;
    const uint32_t index = HandlePool::index(id);
    if (index >= data.size() && !data.resize(index + 1)) {
        pool.free(id);
        return AGES_NULL_ID;
    }
    memset(static_cast<void*>(&data[index]), 0, sizeof(T));
    return id;
}

ages_result AGES_CALL quality_preset(ages_plugin_ctx* ctx, int32_t preset, ages_manylight_quality* out)
{
    if (!ctx || preset < AGES_MANYLIGHT_PRESET_DEFAULT || preset > AGES_MANYLIGHT_PRESET_HIGH)
        return AGES_ERR_INVALID_ARG;
    ages_manylight_quality q;
    preset_quality(preset, &q);
    return write_block(out, &q, sizeof(q), kQualityVersion);
}

ages_result AGES_CALL default_light(ages_plugin_ctx* ctx, int32_t type, ages_manylight_light_desc* out)
{
    if (!ctx || !out || type < AGES_MANYLIGHT_TYPE_POINT || type > AGES_MANYLIGHT_TYPE_RECT)
        return AGES_ERR_INVALID_ARG;
    ages_manylight_light_desc d;
    default_light_desc(ctx->host.space(), type, &d);
    return write_block(out, &d, sizeof(d), kLightVersion);
}

ages_result AGES_CALL scene_create(ages_plugin_ctx* ctx, const ages_manylight_scene_desc* desc,
                                   ages_manylight_scene* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != kSceneDescVersion) return AGES_ERR_VERSION;
    if (ctx->scenes.size() >= AGES_MANYLIGHT_MAX_SCENES) return AGES_ERR_STATE;
    const uint64_t id = add_record(ctx->scenes, ctx->scene_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    Scene& s = ctx->scene_data[HandlePool::index(id)];
    s.desc = *desc;
    s.desc.size = sizeof(s.desc);
    if (s.desc.max_lights == 0 || s.desc.max_lights > AGES_MANYLIGHT_MAX_LIGHTS)
        s.desc.max_lights = AGES_MANYLIGHT_MAX_LIGHTS;
    s.desc._pad0 = 0;
    preset_quality(AGES_MANYLIGHT_PRESET_DEFAULT, &s.quality);
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL scene_destroy(ages_plugin_ctx* ctx, ages_manylight_scene scene)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->scene(scene)) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = ctx->views.size(); i > 0; --i) {
        const uint32_t index = ctx->views.index_at(i - 1);
        if (ctx->view_data[index].scene != scene.id) continue;
        ctx->view_prev[index].reset();
        ctx->views.free(ctx->views.id_at(i - 1));
    }
    for (uint32_t i = ctx->lights.size(); i > 0; --i)
        if (ctx->light_data[ctx->lights.index_at(i - 1)].scene == scene.id) ctx->lights.free(ctx->lights.id_at(i - 1));
    ctx->scenes.free(scene.id);
    return AGES_OK;
}

ages_result AGES_CALL scene_info(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_scene_info* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const Scene* s = ctx->scene(scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    ages_manylight_scene_info info = {};
    info.light_count = s->light_count;
    info.view_count = s->view_count;
    return write_block(out, &info, sizeof(info), kSceneInfoVersion);
}

ages_result AGES_CALL set_quality(ages_plugin_ctx* ctx, ages_manylight_scene scene,
                                  const ages_manylight_quality* quality)
{
    if (!ctx || !quality) return AGES_ERR_INVALID_ARG;
    Scene* s = ctx->scene(scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    return accept_quality(quality, &s->quality);
}

ages_result AGES_CALL get_quality(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_quality* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const Scene* s = ctx->scene(scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    return write_block(out, &s->quality, sizeof(s->quality), kQualityVersion);
}

ages_result AGES_CALL light_create(ages_plugin_ctx* ctx, ages_manylight_scene scene,
                                   const ages_manylight_light_desc* desc, ages_manylight_light* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    Scene* s = ctx->scene(scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    ages_manylight_light_desc stored;
    const ages_result res = accept_light(desc, &stored);
    if (res != AGES_OK) return res;
    if (s->light_count >= s->desc.max_lights) return AGES_ERR_STATE;
    const uint64_t id = add_record(ctx->lights, ctx->light_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    Light& l = ctx->light_data[HandlePool::index(id)];
    l.desc = stored;
    l.scene = scene.id;
    ++s->light_count;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL light_destroy(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_light light)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Scene* s = ctx->scene(scene);
    if (!s || !ctx->light(scene.id, light)) return AGES_ERR_INVALID_HANDLE;
    ctx->lights.free(light.id);
    --s->light_count;
    return AGES_OK;
}

ages_result AGES_CALL lights_update(ages_plugin_ctx* ctx, ages_manylight_scene scene,
                                    const ages_manylight_light* lights, const ages_manylight_light_desc* descs,
                                    uint32_t count)
{
    if (!ctx || (count && (!lights || !descs))) return AGES_ERR_INVALID_ARG;
    if (!ctx->scene(scene)) return AGES_ERR_INVALID_HANDLE;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        Light* l = ctx->light(scene.id, lights[i]);
        const ages_result res = l ? accept_light(&descs[i], &l->desc) : AGES_ERR_INVALID_HANDLE;
        if (first == AGES_OK) first = res;
    }
    return first;
}

ages_result AGES_CALL view_create(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_view* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    Scene* s = ctx->scene(scene);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (s->view_count >= AGES_MANYLIGHT_MAX_VIEWS) return AGES_ERR_STATE;
    const uint64_t id = add_record(ctx->views, ctx->view_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    ctx->view_data[HandlePool::index(id)].scene = scene.id;
    ctx->view_prev[HandlePool::index(id)].clear();
    ++s->view_count;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL view_destroy(ages_plugin_ctx* ctx, ages_manylight_scene scene, ages_manylight_view view)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Scene* s = ctx->scene(scene);
    if (!s || !ctx->view(scene.id, view)) return AGES_ERR_INVALID_HANDLE;
    ctx->view_prev[HandlePool::index(view.id)].reset();
    ctx->views.free(view.id);
    --s->view_count;
    return AGES_OK;
}

const ages_manylight_api kApi = {
    sizeof(ages_manylight_api), AGES_MANYLIGHT_API_MINOR,
    quality_preset, default_light,
    scene_create, scene_destroy, scene_info,
    set_quality, get_quality,
    light_create, light_destroy, lights_update,
    view_create, view_destroy,
    build_frame,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    const ages_space& space = *host->space;
    if (!(space.meters_per_unit > 0.0f) || !finite_f(space.meters_per_unit)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "max_scenes")) *out = AGES_MANYLIGHT_MAX_SCENES;
    else if (!strcmp(key, "max_views")) *out = AGES_MANYLIGHT_MAX_VIEWS;
    else if (!strcmp(key, "max_lights")) *out = AGES_MANYLIGHT_MAX_LIGHTS;
    else if (!strcmp(key, "max_view_lights")) *out = AGES_MANYLIGHT_MAX_VIEW_LIGHTS;
    else if (!strcmp(key, "gpu_layout")) *out = sizeof(ages_manylight_gpu_constants);
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "manylight", AGES_BUILD_ID, AGES_MANYLIGHT_API_MAJOR, AGES_MANYLIGHT_API_MINOR,
    AGES_MANYLIGHT_STATE_SCHEMA, AGES_MANYLIGHT_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

} // namespace
} // namespace manylight
} // namespace ages

AGES_PLUGIN_ENTRY(manylight) { return host_abi_major == AGES_ABI_MAJOR ? &ages::manylight::kDesc : nullptr; }
