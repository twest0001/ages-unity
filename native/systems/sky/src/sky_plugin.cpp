// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "sky" plugin: descriptor, function table, handles and parameter storage.
// The per-frame work is in sky_frame.cpp, the state blob in sky_state.cpp.
#include "sky_internal.hpp"

namespace ages {
namespace sky {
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

// ---- defaults ----------------------------------------------------------------

ages_result AGES_CALL quality_preset(ages_plugin_ctx* ctx, int32_t preset, ages_sky_quality* out)
{
    if (!ctx || preset < AGES_SKY_PRESET_DESKTOP || preset > AGES_SKY_PRESET_CINEMATIC) return AGES_ERR_INVALID_ARG;
    ages_sky_quality q;
    default_quality(preset, &q);
    return write_block(out, &q, sizeof(q), AGES_SKY_QUALITY_VERSION);
}

ages_result AGES_CALL default_atmosphere_fn(ages_plugin_ctx* ctx, ages_sky_atmosphere* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_sky_atmosphere a;
    default_atmosphere(&a);
    return write_block(out, &a, sizeof(a), AGES_SKY_ATMOSPHERE_VERSION);
}

ages_result AGES_CALL default_height_fog_fn(ages_plugin_ctx* ctx, ages_sky_height_fog* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_sky_height_fog f;
    default_height_fog(&f);
    return write_block(out, &f, sizeof(f), AGES_SKY_HEIGHT_FOG_VERSION);
}

ages_result AGES_CALL default_clouds_fn(ages_plugin_ctx* ctx, ages_sky_clouds* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_sky_clouds c;
    default_clouds(&c);
    return write_block(out, &c, sizeof(c), AGES_SKY_CLOUDS_VERSION);
}

ages_result AGES_CALL default_light_fn(ages_plugin_ctx* ctx, ages_sky_light* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    default_light(ctx->host.space(), out);
    return AGES_OK;
}

ages_result AGES_CALL default_fog_volume_fn(ages_plugin_ctx* ctx, ages_sky_fog_volume_desc* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    default_fog_volume(out);
    return AGES_OK;
}

// ---- skies ---------------------------------------------------------------------

ages_result AGES_CALL sky_create(ages_plugin_ctx* ctx, const ages_sky_desc* desc, ages_sky* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(ages_sky_desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_SKY_DESC_VERSION) return AGES_ERR_VERSION;
    if (desc->quality_preset < AGES_SKY_PRESET_DESKTOP || desc->quality_preset > AGES_SKY_PRESET_CINEMATIC)
        return AGES_ERR_INVALID_ARG;
    if (ctx->skies.size() >= AGES_SKY_MAX_SKIES) return AGES_ERR_STATE;
    const uint64_t id = add_record(ctx->skies, ctx->sky_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    Sky& s = ctx->sky_data[HandlePool::index(id)];
    s.desc = *desc;
    s.desc.size = sizeof(ages_sky_desc);
    s.desc._pad0 = 0;
    default_quality(desc->quality_preset, &s.quality);
    default_atmosphere(&s.atmosphere);
    default_height_fog(&s.height_fog);
    default_clouds(&s.clouds);
    default_light(ctx->host.space(), &s.lights[0]);
    s.light_count = 1;
    rebuild_setup(ctx->host.space(), &s);

    // Capacity hints only; a failed reserve just means growing later.
    const uint32_t views = desc->view_capacity ? desc->view_capacity : 4;
    const uint32_t volumes = desc->fog_volume_capacity ? desc->fog_volume_capacity : 64;
    ctx->view_data.reserve(ctx->view_data.size() + (views < AGES_SKY_MAX_VIEWS ? views : AGES_SKY_MAX_VIEWS));
    ctx->volume_data.reserve(ctx->volume_data.size() +
                             (volumes < AGES_SKY_MAX_FOG_VOLUMES ? volumes : AGES_SKY_MAX_FOG_VOLUMES));
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL sky_destroy(ages_plugin_ctx* ctx, ages_sky sky)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->sky(sky)) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = ctx->views.size(); i > 0; --i)
        if (ctx->view_data[ctx->views.index_at(i - 1)].sky == sky.id) ctx->views.free(ctx->views.id_at(i - 1));
    for (uint32_t i = ctx->volumes.size(); i > 0; --i)
        if (ctx->volume_data[ctx->volumes.index_at(i - 1)].sky == sky.id) ctx->volumes.free(ctx->volumes.id_at(i - 1));
    ctx->skies.free(sky.id);
    return AGES_OK;
}

ages_result AGES_CALL sky_info(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_info* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const Sky* s = ctx->sky(sky);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    ages_sky_info info = {};
    info.view_count = s->view_count;
    info.fog_volume_count = s->volume_count;
    info.lut_version = s->setup.lut_version;
    info.user = s->desc.user;
    return write_block(out, &info, sizeof(info), AGES_SKY_INFO_VERSION);
}

// ---- parameter blocks ------------------------------------------------------------

#define AGES_SKY_SET(fn, type, member, accept)                                         \
    ages_result AGES_CALL fn(ages_plugin_ctx* ctx, ages_sky sky, const type* in)        \
    {                                                                                   \
        if (!ctx || !in) return AGES_ERR_INVALID_ARG;                                   \
        Sky* s = ctx->sky(sky);                                                         \
        if (!s) return AGES_ERR_INVALID_HANDLE;                                         \
        return accept(ctx->host.space(), in, &s->member);                               \
    }
AGES_SKY_SET(set_quality, ages_sky_quality, quality, accept_quality)
AGES_SKY_SET(set_height_fog, ages_sky_height_fog, height_fog, accept_height_fog)
AGES_SKY_SET(set_clouds, ages_sky_clouds, clouds, accept_clouds)
#undef AGES_SKY_SET

ages_result AGES_CALL set_atmosphere(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_atmosphere* in)
{
    if (!ctx || !in) return AGES_ERR_INVALID_ARG;
    Sky* s = ctx->sky(sky);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = accept_atmosphere(ctx->host.space(), in, &s->atmosphere);
    if (r == AGES_OK) rebuild_setup(ctx->host.space(), s);
    return r;
}

ages_result AGES_CALL set_lights(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_light* lights, uint32_t count)
{
    if (!ctx || count > AGES_SKY_MAX_LIGHTS || (count && !lights)) return AGES_ERR_INVALID_ARG;
    Sky* s = ctx->sky(sky);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    ages_sky_light accepted[AGES_SKY_MAX_LIGHTS] = {};
    for (uint32_t i = 0; i < count; ++i) {
        const ages_result r = accept_light(ctx->host.space(), &lights[i], &accepted[i]);
        if (r != AGES_OK) return r;
    }
    memcpy(s->lights, accepted, sizeof(accepted));
    s->light_count = count;
    return AGES_OK;
}

#define AGES_SKY_GET(fn, type, member, version)                                        \
    ages_result AGES_CALL fn(ages_plugin_ctx* ctx, ages_sky sky, type* out)             \
    {                                                                                   \
        if (!ctx || !out) return AGES_ERR_INVALID_ARG;                                  \
        const Sky* s = ctx->sky(sky);                                                   \
        if (!s) return AGES_ERR_INVALID_HANDLE;                                         \
        return write_block(out, &s->member, sizeof(s->member), version);                \
    }
AGES_SKY_GET(get_quality, ages_sky_quality, quality, AGES_SKY_QUALITY_VERSION)
AGES_SKY_GET(get_atmosphere, ages_sky_atmosphere, atmosphere, AGES_SKY_ATMOSPHERE_VERSION)
AGES_SKY_GET(get_height_fog, ages_sky_height_fog, height_fog, AGES_SKY_HEIGHT_FOG_VERSION)
AGES_SKY_GET(get_clouds, ages_sky_clouds, clouds, AGES_SKY_CLOUDS_VERSION)
#undef AGES_SKY_GET

// ---- fog volumes ------------------------------------------------------------------

ages_result AGES_CALL fog_volume_create(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_fog_volume_desc* desc,
                                        ages_sky_fog_volume* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    Sky* s = ctx->sky(sky);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (s->volume_count >= AGES_SKY_MAX_FOG_VOLUMES) return AGES_ERR_STATE;
    ages_sky_fog_volume_desc accepted;
    const ages_result r = accept_fog_volume(ctx->host.space(), desc, &accepted);
    if (r != AGES_OK) return r;
    const uint64_t id = add_record(ctx->volumes, ctx->volume_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    Volume& v = ctx->volume_data[HandlePool::index(id)];
    v.sky = sky.id;
    v.desc = accepted;
    ++s->volume_count;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL fog_volume_destroy(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_fog_volume volume)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Sky* s = ctx->sky(sky);
    if (!s || !ctx->volume(sky.id, volume)) return AGES_ERR_INVALID_HANDLE;
    ctx->volumes.free(volume.id);
    --s->volume_count;
    return AGES_OK;
}

ages_result AGES_CALL fog_volumes_update(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_fog_volume* volumes,
                                         const ages_sky_fog_volume_desc* descs, uint32_t count)
{
    if (!ctx || (count && (!volumes || !descs))) return AGES_ERR_INVALID_ARG;
    if (!ctx->sky(sky)) return AGES_ERR_INVALID_HANDLE;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        Volume* v = ctx->volume(sky.id, volumes[i]);
        ages_result r = AGES_ERR_INVALID_HANDLE;
        if (v) r = accept_fog_volume(ctx->host.space(), &descs[i], &v->desc);
        if (r != AGES_OK && first == AGES_OK) first = r;
    }
    return first;
}

// ---- views ------------------------------------------------------------------------

ages_result AGES_CALL view_create(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_view_desc* desc,
                                  ages_sky_view* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    Sky* s = ctx->sky(sky);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (desc->size < sizeof(ages_sky_view_desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_SKY_VIEW_DESC_VERSION) return AGES_ERR_VERSION;
    if (desc->kind < AGES_SKY_VIEW_MAIN || desc->kind > AGES_SKY_VIEW_SKY_CAPTURE) return AGES_ERR_INVALID_ARG;
    if (s->view_count >= AGES_SKY_MAX_VIEWS) return AGES_ERR_STATE;
    const uint64_t id = add_record(ctx->views, ctx->view_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    View& v = ctx->view_data[HandlePool::index(id)];
    v.sky = sky.id;
    v.desc = *desc;
    v.desc.size = sizeof(ages_sky_view_desc);
    v.desc.flags = 0;
    v.fog_pre_exposure = 1.0f;
    ++s->view_count;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL view_destroy(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_view view)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Sky* s = ctx->sky(sky);
    if (!s || !ctx->view(sky.id, view)) return AGES_ERR_INVALID_HANDLE;
    ctx->views.free(view.id);
    --s->view_count;
    return AGES_OK;
}

// ---- plugin -------------------------------------------------------------------------

const ages_sky_api kApi = {
    sizeof(ages_sky_api), AGES_SKY_API_MINOR,
    quality_preset, default_atmosphere_fn, default_height_fog_fn, default_clouds_fn, default_light_fn,
    default_fog_volume_fn,
    sky_create, sky_destroy, sky_info,
    set_quality, set_atmosphere, set_height_fog, set_clouds, set_lights,
    get_quality, get_atmosphere, get_height_fog, get_clouds,
    fog_volume_create, fog_volume_destroy, fog_volumes_update,
    view_create, view_destroy,
    build_frame, light_transmittance, lights_evaluate,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    const ages_space& space = *host->space;
    if (!(space.meters_per_unit > 0.0f) || !finite(space.meters_per_unit)) return AGES_ERR_INVALID_ARG;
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
    if (!strcmp(key, "max_skies")) *out = AGES_SKY_MAX_SKIES;
    else if (!strcmp(key, "max_views")) *out = AGES_SKY_MAX_VIEWS;
    else if (!strcmp(key, "max_fog_volumes")) *out = AGES_SKY_MAX_FOG_VOLUMES;
    else if (!strcmp(key, "gpu_layout")) *out = sizeof(ages_sky_gpu_constants);
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "sky", AGES_BUILD_ID, AGES_SKY_API_MAJOR, AGES_SKY_API_MINOR,
    AGES_SKY_STATE_SCHEMA, AGES_SKY_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace sky
}  // namespace ages

AGES_PLUGIN_ENTRY(sky) { return host_abi_major == AGES_ABI_MAJOR ? &ages::sky::kDesc : nullptr; }
