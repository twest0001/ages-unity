// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "camera" plugin: descriptor, function table, defaults and the context.
#include "src/cam_internal.hpp"

void ages_plugin_ctx::clear_state()
{
    // Contexts first: their records are not owned by the views.
    for (uint32_t i = 0; i < context_data.size(); ++i) host.free(context_data[i]);
    context_data.clear();
    contexts.clear();
    for (uint32_t i = 0; i < view_data.size(); ++i) {
        if (!view_data[i]) continue;
        for (uint32_t layer = 0; layer < ages::camera::kLayers; ++layer) host.free(view_data[i]->stacks[layer]);
        host.free(view_data[i]);
    }
    view_data.clear();
    views.clear();
    shakes.clear();
    shake_data.clear();
    sources.clear();
    source_data.clear();
    frame.clear();
    in_frame = 0;
    context_order = 0;
}

ages_plugin_ctx::~ages_plugin_ctx()
{
    clear_state();
    for (ages::camera::SetRec* s : sets) host.destroy(s);
}

namespace ages {
namespace camera {
namespace {

// Default distances are authored in metres and converted to host units.
ages_result AGES_CALL default_node(ages_plugin_ctx* ctx, int32_t type, ages_camera_node* out)
{
    if (!ctx || !out || type < 1 || type >= AGES_CAMERA_NODE_TYPE_COUNT) return AGES_ERR_INVALID_ARG;
    const float m = 1.0f / ctx->host.space().meters_per_unit;
    ages_camera_node n = {};
    n.type = type;
    float* p = n.p;
    switch (type) {
    case AGES_CAMERA_NODE_ATTACH: n.flags = AGES_CAMERA_ATTACH_LOCATION; break;
    case AGES_CAMERA_NODE_BOOM_ARM: p[2] = -3.0f * m; break;
    case AGES_CAMERA_NODE_INPUT_ROTATE:
        p[0] = 180.0f * kDegToRad;
        p[1] = 120.0f * kDegToRad;
        p[2] = -70.0f * kDegToRad;
        p[3] = 70.0f * kDegToRad;
        break;
    case AGES_CAMERA_NODE_LENS:
        n.flags = AGES_CAMERA_LENS_FOV;
        p[0] = 60.0f * kDegToRad;
        break;
    case AGES_CAMERA_NODE_COLLISION_PUSH:
        n.query_mask = 0xFFFFFFFFu;
        p[0] = 0.15f * m;
        break;
    case AGES_CAMERA_NODE_FRAMING_DOLLY:
    case AGES_CAMERA_NODE_FRAMING_PANNING:
        n.flags = AGES_CAMERA_FRAMING_LATERAL | AGES_CAMERA_FRAMING_VERTICAL | AGES_CAMERA_FRAMING_INIT_IDEAL;
        for (int i = 2; i < 6; ++i) p[i] = 0.1f;
        for (int i = 6; i < 10; ++i) p[i] = 0.2f;
        p[10] = 5.0f;
        p[11] = 1.0f;
        p[12] = p[13] = 0.5f;
        break;
    case AGES_CAMERA_NODE_SHAKE: p[0] = 1.0f; break;
    case AGES_CAMERA_NODE_AUTO_ROTATE:
        n.flags = 1; // yaw
        p[0] = 1.0f;
        p[1] = 1.0f * kDegToRad;
        n.i[0] = AGES_CAMERA_INTERP_IIR;
        p[2] = 4.0f;
        break;
    case AGES_CAMERA_NODE_AUTO_FOCUS: p[0] = 8.0f; break;
    default: break;
    }
    *out = n;
    return AGES_OK;
}

ages_result AGES_CALL default_transition(ages_plugin_ctx* ctx, ages_camera_transition* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    ages_camera_transition t = {};
    t.blend.type = AGES_CAMERA_BLEND_SMOOTH;
    t.blend.duration = 0.5f;
    *out = t;
    return AGES_OK;
}

ages_result AGES_CALL default_shake(ages_plugin_ctx* ctx, ages_camera_shake_desc* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    ages_camera_shake_desc d = {};
    d.duration = 1.0f;
    d.blend_in = 0.2f;
    d.blend_out = 0.2f;
    *out = d;
    return AGES_OK;
}

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host) || !host->space) return AGES_ERR_INVALID_ARG;
    if (!(host->space->meters_per_unit > 0.0f) || !__builtin_isfinite(host->space->meters_per_unit)) return AGES_ERR_INVALID_ARG;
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
    if (!strcmp(key, "max_views")) *out = AGES_CAMERA_MAX_VIEWS;
    else if (!strcmp(key, "max_contexts")) *out = AGES_CAMERA_MAX_CONTEXTS;
    else if (!strcmp(key, "max_stack_entries")) *out = AGES_CAMERA_MAX_STACK;
    else if (!strcmp(key, "max_shakes")) *out = AGES_CAMERA_MAX_SHAKES;
    else if (!strcmp(key, "max_sources")) *out = AGES_CAMERA_MAX_SOURCES;
    else if (!strcmp(key, "max_nodes")) *out = AGES_CAMERA_MAX_NODES;
    else if (!strcmp(key, "max_queries")) *out = AGES_CAMERA_MAX_QUERIES;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

} // namespace

const ages_camera_api kApi = {
    sizeof(ages_camera_api), AGES_CAMERA_API_MINOR,
    default_node, default_transition, default_shake, set_cook, asset_register, asset_unregister,
    view_create, view_destroy, view_reset, view_activate_rig, view_deactivate_rig, view_set_control_rotation,
    context_create, context_destroy, contexts_update, context_set_targets, variables_write,
    shake_start, shake_stop, source_create, source_destroy, sources_update,
    frame_begin, evaluate_range, queries_read, queries_submit, resolve_range, frame_end,
    poses_read, control_rotation_read, debug_stack, debug_framing,
};

namespace {

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "camera", AGES_BUILD_ID, AGES_CAMERA_API_MAJOR, AGES_CAMERA_API_MINOR,
    AGES_CAMERA_STATE_SCHEMA, AGES_CAMERA_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC | AGES_CAP_DEBUG_SNAPSHOT,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

} // namespace
} // namespace camera
} // namespace ages

AGES_PLUGIN_ENTRY(camera) { return host_abi_major == AGES_ABI_MAJOR ? &ages::camera::kDesc : nullptr; }
