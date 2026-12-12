// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "sslight" plugin: descriptor, function table, views and profiles. The
// per-frame work is in sslight_frame.cpp, the state blob in sslight_state.cpp.
#include "sslight_internal.hpp"

namespace ages {
namespace sslight {

ages_result accept_settings(const ages_sslight_settings* in, ages_sslight_settings* out)
{
    if (in->size < sizeof(*in)) return AGES_ERR_INVALID_ARG;
    if (in->version != AGES_SSLIGHT_SETTINGS_VERSION) return AGES_ERR_VERSION;
    const float values[] = {
        in->ao_intensity, in->ao_radius_m, in->ao_power, in->ao_bias_m, in->ao_quality, in->ao_fade_distance_m,
        in->ao_fade_radius_m, in->ao_temporal_weight, in->ao_thickness_blend, in->ao_falloff_end_m,
        in->ao_falloff_start_ratio, in->shadow_length, in->shadow_casting_intensity,
        in->shadow_non_casting_intensity, in->shadow_surface_thickness, in->shadow_bilinear_threshold,
        in->shadow_contrast, in->shadow_fade_start_m, in->shadow_fade_length_m, in->ssr_intensity,
        in->ssr_max_roughness, in->ssr_temporal_weight, in->sss_scale,
    };
    if (!finite_all(values, uint32_t(sizeof(values) / sizeof(values[0])))) return AGES_ERR_INVALID_ARG;
    ages_sslight_settings s = *in;
    s.size = sizeof(s);
    ages_sslight_epic_clamp_settings(&s);
    *out = s;
    return AGES_OK;
}

ages_result accept_profile(const ages_sslight_profile_desc* in, ages_sslight_profile_desc* out)
{
    if (in->size < sizeof(*in)) return AGES_ERR_INVALID_ARG;
    if (in->version != AGES_SSLIGHT_PROFILE_VERSION) return AGES_ERR_VERSION;
    // Every field between `version` and `flags` is a float.
    constexpr uint32_t kFloats = (offsetof(ages_sslight_profile_desc, flags) - 8u) / 4u;
    float values[kFloats];
    memcpy(values, reinterpret_cast<const unsigned char*>(in) + offsetof(ages_sslight_profile_desc, surface_albedo),
           sizeof(values));
    if (!finite_all(values, kFloats)) return AGES_ERR_INVALID_ARG;
    ages_sslight_profile_desc p = *in;
    p.size = sizeof(p);
    ages_sslight_epic_clamp_profile(&p);
    *out = p;
    return AGES_OK;
}

namespace {

// The caller sets size and version of every output block.
template <class T>
ages_result write_block(T* out, const T& value, uint32_t version)
{
    if (out->size < sizeof(T)) return AGES_ERR_INVALID_ARG;
    if (out->version != version) return AGES_ERR_VERSION;
    *out = value;
    out->size = sizeof(T);
    out->version = version;
    return AGES_OK;
}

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

ages_result AGES_CALL default_settings(ages_plugin_ctx* ctx, int32_t preset, ages_sslight_settings* out)
{
    if (!ctx || !out || preset < AGES_SSLIGHT_PRESET_LOW || preset > AGES_SSLIGHT_PRESET_ULTRA)
        return AGES_ERR_INVALID_ARG;
    ages_sslight_settings s;
    ages_sslight_epic_default_settings(preset, &s);
    return write_block(out, s, AGES_SSLIGHT_SETTINGS_VERSION);
}

ages_result AGES_CALL default_profile(ages_plugin_ctx* ctx, ages_sslight_profile_desc* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    ages_sslight_profile_desc p;
    ages_sslight_epic_default_profile(&p);
    return write_block(out, p, AGES_SSLIGHT_PROFILE_VERSION);
}

// ---- views -------------------------------------------------------------------

ages_result AGES_CALL view_create(ages_plugin_ctx* ctx, const ages_sslight_view_desc* desc, ages_sslight_view* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_SSLIGHT_VIEW_DESC_VERSION) return AGES_ERR_VERSION;
    if (ctx->views.size() >= AGES_SSLIGHT_MAX_VIEWS) return AGES_ERR_STATE;
    const uint64_t id = add_record(ctx->views, ctx->view_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    View& v = ctx->view_data[HandlePool::index(id)];
    v.desc = *desc;
    v.desc.size = sizeof(v.desc);
    v.desc.flags = 0u;
    v.desc._pad0 = 0u;
    ages_sslight_epic_default_settings(AGES_SSLIGHT_PRESET_HIGH, &v.settings);
    v.prev_pre_exposure = 1.0f;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL view_destroy(ages_plugin_ctx* ctx, ages_sslight_view view)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return ctx->views.free(view.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL view_info(ages_plugin_ctx* ctx, ages_sslight_view view, ages_sslight_view_info* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const View* v = ctx->view(view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    ages_sslight_view_info info = {};
    info.frame_count = v->frames_built;
    info.history_flags = v->history_flags;
    info.user = v->desc.user;
    return write_block(out, info, AGES_SSLIGHT_VIEW_INFO_VERSION);
}

ages_result AGES_CALL set_settings(ages_plugin_ctx* ctx, ages_sslight_view view, const ages_sslight_settings* in)
{
    if (!ctx || !in) return AGES_ERR_INVALID_ARG;
    View* v = ctx->view(view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    return accept_settings(in, &v->settings);
}

ages_result AGES_CALL get_settings(ages_plugin_ctx* ctx, ages_sslight_view view, ages_sslight_settings* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const View* v = ctx->view(view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    return write_block(out, v->settings, AGES_SSLIGHT_SETTINGS_VERSION);
}

// ---- profiles ----------------------------------------------------------------

ages_result AGES_CALL profile_create(ages_plugin_ctx* ctx, const ages_sslight_profile_desc* desc,
                                     ages_sslight_profile* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    ages_sslight_profile_desc accepted;
    const ages_result r = accept_profile(desc, &accepted);
    if (r != AGES_OK) return r;
    if (ctx->profiles.size() >= AGES_SSLIGHT_MAX_PROFILES) return AGES_ERR_STATE;
    const uint64_t id = add_record(ctx->profiles, ctx->profile_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    ctx->profile_data[HandlePool::index(id)] = accepted;
    ++ctx->profile_version;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL profile_update(ages_plugin_ctx* ctx, ages_sslight_profile profile,
                                     const ages_sslight_profile_desc* desc)
{
    if (!ctx || !desc) return AGES_ERR_INVALID_ARG;
    if (!ctx->profiles.valid(profile.id)) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = accept_profile(desc, &ctx->profile_data[HandlePool::index(profile.id)]);
    if (r == AGES_OK) ++ctx->profile_version;
    return r;
}

ages_result AGES_CALL profile_destroy(ages_plugin_ctx* ctx, ages_sslight_profile profile)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->profiles.free(profile.id)) return AGES_ERR_INVALID_HANDLE;
    ++ctx->profile_version;
    return AGES_OK;
}

ages_result AGES_CALL profile_index(ages_plugin_ctx* ctx, ages_sslight_profile profile, uint32_t* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    if (!ctx->profiles.valid(profile.id)) return AGES_ERR_INVALID_HANDLE;
    *out = HandlePool::index(profile.id) + 1u;
    return AGES_OK;
}

ages_result AGES_CALL profile_table(ages_plugin_ctx* ctx, float* out_texels, uint64_t float_capacity,
                                    uint32_t* out_rows)
{
    if (!ctx || !out_rows) return AGES_ERR_INVALID_ARG;
    const uint32_t rows = ctx->profile_rows();
    *out_rows = rows;
    constexpr uint32_t kRowFloats = AGES_SSLIGHT_PROFILE_ROW_TEXELS * 4u;
    if (!out_texels || float_capacity < uint64_t(rows) * kRowFloats) return AGES_ERR_BUFFER_TOO_SMALL;
    memset(out_texels, 0, size_t(rows) * kRowFloats * sizeof(float));
    for (uint32_t i = 0; i < ctx->profiles.size(); ++i) {
        const uint32_t index = ctx->profiles.index_at(i);
        float row[AGES_SSLIGHT_PROFILE_ROW_TEXELS][4];
        ages_sslight_epic_profile_row(&ctx->profile_data[index], row);
        memcpy(out_texels + size_t(index + 1u) * kRowFloats, row, sizeof(row));
    }
    return AGES_OK;
}

// ---- plugin ------------------------------------------------------------------

const ages_sslight_api kApi = {
    sizeof(ages_sslight_api), AGES_SSLIGHT_API_MINOR,
    default_settings, default_profile,
    view_create, view_destroy, view_info, set_settings, get_settings,
    profile_create, profile_update, profile_destroy, profile_index, profile_table,
    build_frame,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    const float mpu = host->space->meters_per_unit;
    if (!(mpu > 0.0f) || !finite_f(mpu)) return AGES_ERR_INVALID_ARG;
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
    if (!strcmp(key, "max_views")) *out = AGES_SSLIGHT_MAX_VIEWS;
    else if (!strcmp(key, "max_profiles")) *out = AGES_SSLIGHT_MAX_PROFILES;
    else if (!strcmp(key, "max_shadow_lights")) *out = AGES_SSLIGHT_MAX_SHADOW_LIGHTS;
    else if (!strcmp(key, "gpu_layout")) *out = sizeof(ages_sslight_gpu_constants);
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "sslight", AGES_BUILD_ID, AGES_SSLIGHT_API_MAJOR, AGES_SSLIGHT_API_MINOR,
    AGES_SSLIGHT_STATE_SCHEMA, AGES_SSLIGHT_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace sslight
}  // namespace ages

AGES_PLUGIN_ENTRY(sslight) { return host_abi_major == AGES_ABI_MAJOR ? &ages::sslight::kDesc : nullptr; }
