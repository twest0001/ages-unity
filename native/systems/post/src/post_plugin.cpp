// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "post" plugin: descriptor, function table, validation and view handles.
// The maths is in core/ and epic/; the state blob in post_state.cpp.
// Not compiled or tested yet.
#include "post_internal.hpp"

namespace ages {
namespace post {
namespace {

struct Header {
    uint32_t size;
    uint32_t version;
};

// A caller's out block that we may fill.
ages_result check_out(const void* out, uint32_t version)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    Header h;
    memcpy(&h, out, sizeof(h));
    if (h.size < sizeof(Header)) return AGES_ERR_INVALID_ARG;
    return h.version < 1 || h.version > version ? AGES_ERR_VERSION : AGES_OK;
}

ages_result write_block(void* out, const void* src, uint32_t bytes, uint32_t version)
{
    const ages_result r = check_out(out, version);
    if (r != AGES_OK) return r;
    Header h;
    memcpy(&h, out, sizeof(h));
    const uint32_t n = h.size < bytes ? h.size & ~3u : bytes;
    memcpy(static_cast<char*>(out) + sizeof(Header), static_cast<const char*>(src) + sizeof(Header),
           n - sizeof(Header));
    return AGES_OK;
}

bool finite(float v) { return __builtin_isfinite(v); }

// The floats in words [first, end) of a block of 32-bit fields.
bool finite_words(const void* block, uint32_t first, uint32_t end)
{
    for (uint32_t i = first; i < end; ++i) {
        float v;
        memcpy(&v, static_cast<const char*>(block) + 4u * i, sizeof(v));
        if (!finite(v)) return false;
    }
    return true;
}

// size, version and every float; the integer fields are skipped.
ages_result check_settings(const ages_post_settings* s)
{
    if (!s || s->size < sizeof(*s)) return AGES_ERR_INVALID_ARG;
    if (s->version != AGES_POST_SETTINGS_VERSION) return AGES_ERR_VERSION;
    const bool ok = finite_words(&s->exposure, 2, sizeof(s->exposure) / 4) &&
                    finite_words(&s->local_exposure, 0, sizeof(s->local_exposure) / 4) &&
                    finite_words(&s->depth_of_field, 0, 2) &&
                    finite_words(&s->depth_of_field, 3, sizeof(s->depth_of_field) / 4) &&
                    finite_words(&s->bloom, 0, 13) && finite_words(&s->flares, 0, sizeof(s->flares) / 4);
    return ok ? AGES_OK : AGES_ERR_INVALID_ARG;
}

ages_result check_input(const ages_post_frame_input* in)
{
    if (!in || in->size < sizeof(*in)) return AGES_ERR_INVALID_ARG;
    if (in->version != AGES_POST_FRAME_INPUT_VERSION) return AGES_ERR_VERSION;
    if (!finite(in->horizontal_fov) || !finite(in->delta_time) || !finite(in->last_exposure))
        return AGES_ERR_INVALID_ARG;
    for (int i = 0; i < 4; ++i)
        if (!finite(in->depth_params[i])) return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

// ---- defaults and quality -----------------------------------------------------

ages_result AGES_CALL default_settings(ages_plugin_ctx* ctx, ages_post_settings* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ages_post_settings s;
    post_core_default_settings(&s);
    return write_block(out, &s, sizeof(s), AGES_POST_SETTINGS_VERSION);
}

ages_result AGES_CALL quality_preset(ages_plugin_ctx* ctx, int32_t preset, ages_post_quality* out)
{
    if (!ctx || preset < AGES_POST_PRESET_DESKTOP || preset > AGES_POST_PRESET_CINEMATIC) return AGES_ERR_INVALID_ARG;
    ages_post_quality q;
    post_core_quality_preset(preset, &q);
    return write_block(out, &q, sizeof(q), AGES_POST_QUALITY_VERSION);
}

ages_result AGES_CALL clamp_settings(ages_plugin_ctx* ctx, ages_post_settings* settings, uint32_t* out_changed)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_settings(settings);
    if (r != AGES_OK) return r;
    const uint32_t changed = post_core_clamp_settings(settings);
    if (out_changed) *out_changed = changed;
    return AGES_OK;
}

ages_result AGES_CALL set_quality(ages_plugin_ctx* ctx, const ages_post_quality* quality)
{
    if (!ctx || !quality || quality->size < sizeof(*quality)) return AGES_ERR_INVALID_ARG;
    if (quality->version != AGES_POST_QUALITY_VERSION) return AGES_ERR_VERSION;
    if (!finite(quality->dof_max_coc_percent)) return AGES_ERR_INVALID_ARG;
    ages_post_quality q = *quality;
    post_core_clamp_quality(&q);
    ctx->quality = q;
    return AGES_OK;
}

ages_result AGES_CALL get_quality(ages_plugin_ctx* ctx, ages_post_quality* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return write_block(out, &ctx->quality, sizeof(ctx->quality), AGES_POST_QUALITY_VERSION);
}

// ---- views and frames -----------------------------------------------------------

ages_result AGES_CALL view_create(ages_plugin_ctx* ctx, const ages_post_view_desc* desc, ages_post_view* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc) || desc->flags != 0) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_POST_VIEW_DESC_VERSION) return AGES_ERR_VERSION;
    if (ctx->views.size() >= AGES_POST_MAX_VIEWS) return AGES_ERR_STATE;
    const uint64_t id = ctx->views.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    if (index >= ctx->view_data.size() && !ctx->view_data.resize(index + 1)) {
        ctx->views.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    View& v = ctx->view_data[index];
    memset(static_cast<void*>(&v), 0, sizeof(v));
    v.desc = *desc;
    v.desc.size = sizeof(v.desc);
    v.desc._pad0 = 0;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL view_destroy(ages_plugin_ctx* ctx, ages_post_view view)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return ctx->views.free(view.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL view_info(ages_plugin_ctx* ctx, ages_post_view view, ages_post_view_info* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const View* v = ctx->view(view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    ages_post_view_info info = {};
    info.frames = v->core.frames;
    info.passes = v->core.passes;
    info.exposure = v->core.exposure;
    info.exposure_ev100 = v->core.exposure_ev100;
    info.history_valid = v->core.history_valid;
    info.sizes = v->core.sizes;
    return write_block(out, &info, sizeof(info), AGES_POST_VIEW_INFO_VERSION);
}

ages_result AGES_CALL build_frame(ages_plugin_ctx* ctx, ages_post_view view, const ages_post_frame_input* input,
                                  const ages_post_settings* settings, ages_post_frame_output* out,
                                  ages_post_gpu_constants* out_constants)
{
    if (!ctx || !out_constants) return AGES_ERR_INVALID_ARG;
    View* v = ctx->view(view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    ages_result r = check_input(input);
    if (r == AGES_OK) r = check_settings(settings);
    if (r == AGES_OK) r = check_out(out, AGES_POST_FRAME_OUTPUT_VERSION);
    if (r != AGES_OK) return r;
    const post_core_frame_args args = {input, settings, &ctx->quality, ctx->host.space().meters_per_unit, 0u};
    ages_post_frame_output result = {};
    post_core_frame(&args, &v->core, &result, out_constants);
    // After a state load: rebuild each prepared resource once, when its pass next runs.
    if ((v->reprepare & AGES_POST_DIRTY_BOKEH_LUT) && (result.passes & AGES_POST_PASS_DEPTH_OF_FIELD)) {
        result.dirty |= AGES_POST_DIRTY_BOKEH_LUT;
        v->reprepare &= ~AGES_POST_DIRTY_BOKEH_LUT;
    }
    if ((v->reprepare & AGES_POST_DIRTY_BLOOM_KERNEL) && (result.passes & AGES_POST_PASS_BLOOM)) {
        result.dirty |= AGES_POST_DIRTY_BLOOM_KERNEL;
        v->reprepare &= ~AGES_POST_DIRTY_BLOOM_KERNEL;
    }
    return write_block(out, &result, sizeof(result), AGES_POST_FRAME_OUTPUT_VERSION);
}

// ---- queries --------------------------------------------------------------------

ages_result AGES_CALL camera_ev100(ages_plugin_ctx* ctx, float fstop, float shutter_speed, float iso, float* out)
{
    if (!ctx || !out || !finite(fstop) || !finite(shutter_speed) || !finite(iso)) return AGES_ERR_INVALID_ARG;
    *out = post_core_camera_ev100(fstop, shutter_speed, iso);
    return AGES_OK;
}

ages_result AGES_CALL dof_coc_radius(ages_plugin_ctx* ctx, const ages_post_settings* settings,
                                     const ages_post_frame_input* input, const float* view_depths_m, float* out,
                                     uint32_t count)
{
    if (!ctx || (count && (!view_depths_m || !out))) return AGES_ERR_INVALID_ARG;
    ages_result r = check_settings(settings);
    if (r == AGES_OK) r = check_input(input);
    if (r != AGES_OK) return r;
    for (uint32_t i = 0; i < count; ++i)
        if (!finite(view_depths_m[i])) return AGES_ERR_INVALID_ARG;
    ages_post_settings s = *settings;
    post_core_clamp_settings(&s);
    const bool enabled = (s.features & AGES_POST_FEATURE_DEPTH_OF_FIELD) != 0u;
    for (uint32_t i = 0; i < count; ++i)
        out[i] = enabled ? post_core_coc_radius_px(&s.depth_of_field, input, view_depths_m[i]) : 0.0f;
    return AGES_OK;
}

ages_result AGES_CALL local_exposure_curve(ages_plugin_ctx* ctx, const ages_post_settings* settings,
                                           const float* luminance_ev100, float* out, uint32_t count)
{
    if (!ctx || (count && (!luminance_ev100 || !out))) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_settings(settings);
    if (r != AGES_OK) return r;
    for (uint32_t i = 0; i < count; ++i)
        if (!finite(luminance_ev100[i])) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) out[i] = post_core_local_exposure_gain(settings, luminance_ev100[i]);
    return AGES_OK;
}

// ---- plugin ----------------------------------------------------------------------

const ages_post_api kApi = {
    sizeof(ages_post_api), AGES_POST_API_MINOR,
    default_settings, quality_preset, clamp_settings, set_quality, get_quality,
    view_create, view_destroy, view_info, build_frame,
    camera_ev100, dof_coc_radius, local_exposure_curve,
};

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    const float mpu = host->space->meters_per_unit;
    if (!(mpu > 0.0f) || !finite(mpu)) return AGES_ERR_INVALID_ARG;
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
    if (!strcmp(key, "max_views")) *out = AGES_POST_MAX_VIEWS;
    else if (!strcmp(key, "gpu_layout")) *out = sizeof(ages_post_gpu_constants);
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "post", AGES_BUILD_ID, AGES_POST_API_MAJOR, AGES_POST_API_MINOR,
    AGES_POST_STATE_SCHEMA, AGES_POST_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace
}  // namespace post
}  // namespace ages

AGES_PLUGIN_ENTRY(post) { return host_abi_major == AGES_ABI_MAJOR ? &ages::post::kDesc : nullptr; }
