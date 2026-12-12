// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Views, contexts, variables, shakes and shake sources.
#include "src/cam_internal.hpp"

namespace ages {
namespace camera {
namespace {

// A new id whose slot in `data` exists, or 0.
template <class T>
uint64_t add_slot(HandlePool& pool, Array<T>& data)
{
    const uint64_t id = pool.alloc();
    if (id == AGES_NULL_ID) return AGES_NULL_ID;
    const uint32_t index = HandlePool::index(id);
    if (index >= data.size() && !data.resize(index + 1)) {
        pool.free(id);
        return AGES_NULL_ID;
    }
    return id;
}

void free_context(ages_plugin_ctx* ctx, uint32_t index)
{
    const uint64_t id = ctx->contexts.id_of_index(index);
    ctx->host.destroy(ctx->context_data[index]);
    ctx->context_data[index] = nullptr;
    ctx->contexts.free(id);
}

void free_view_shakes(ages_plugin_ctx* ctx, ages_camera_view view)
{
    for (uint32_t i = ctx->shakes.size(); i-- > 0;)
        if (ctx->shake_data[ctx->shakes.index_at(i)].view.id == view.id) ctx->shakes.free(ctx->shakes.id_at(i));
}

void upsert(ages_camera_epic_variable* variables, uint32_t* count, const ages_camera_variable_write& w, bool* full)
{
    uint32_t i = 0;
    while (i < *count && variables[i].id != w.variable) ++i;
    if (i == *count) {
        if (i >= AGES_CAMERA_MAX_VARIABLES) {
            *full = true;
            return;
        }
        ++*count;
    }
    variables[i].id = w.variable;
    variables[i].type = w.type;
    memcpy(variables[i].value, w.value, sizeof(w.value));
}

uint32_t view_shake_count(const ages_plugin_ctx* ctx, ages_camera_view view)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < ctx->shakes.size(); ++i)
        if (ctx->shake_data[ctx->shakes.index_at(i)].view.id == view.id) ++n;
    return n;
}

} // namespace

ViewRec* find_view(ages_plugin_ctx* ctx, ages_camera_view view)
{
    return ctx->views.valid(view.id) ? ctx->view_data[HandlePool::index(view.id)] : nullptr;
}

ContextRec* find_context(ages_plugin_ctx* ctx, ages_camera_context context)
{
    return ctx->contexts.valid(context.id) ? ctx->context_data[HandlePool::index(context.id)] : nullptr;
}

void free_view(ages_plugin_ctx* ctx, uint32_t index)
{
    const uint64_t id = ctx->views.id_of_index(index);
    ViewRec* v = ctx->view_data[index];
    free_view_shakes(ctx, ages_camera_view{id});
    for (uint32_t i = ctx->contexts.size(); i-- > 0;) {
        const uint32_t c = ctx->contexts.index_at(i);
        if (ctx->context_data[c]->view.id == id) free_context(ctx, c);
    }
    for (uint32_t layer = 0; layer < kLayers; ++layer) ctx->host.free(v->stacks[layer]);
    ctx->host.free(v);
    ctx->view_data[index] = nullptr;
    ctx->views.free(id);
}

ages_result AGES_CALL view_create(ages_plugin_ctx* ctx, const ages_camera_view_desc* desc, ages_camera_view* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof(*desc) || !(desc->aspect > 0.0f)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_CAMERA_VIEW_DESC_VERSION) return AGES_ERR_VERSION;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    ViewRec* v = ctx->host.alloc<ViewRec>(1, AGES_MEM_STATE);
    if (!v) return AGES_ERR_OUT_OF_MEMORY;
    memset(static_cast<void*>(v), 0, sizeof(*v));
    const uint64_t id = add_slot(ctx->views, ctx->view_data);
    if (id == AGES_NULL_ID) {
        ctx->host.free(v);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    v->handle.id = id;
    v->desc = *desc;
    v->aspect = desc->aspect;
    ages_camera_epic_pose_default(&ctx->host.space(), &v->pose);
    ctx->view_data[HandlePool::index(id)] = v;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL view_destroy(ages_plugin_ctx* ctx, ages_camera_view view)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    if (!find_view(ctx, view)) return AGES_ERR_INVALID_HANDLE;
    free_view(ctx, HandlePool::index(view.id));
    return AGES_OK;
}

ages_result AGES_CALL view_reset(ages_plugin_ctx* ctx, ages_camera_view view)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    ViewRec* v = find_view(ctx, view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t layer = 0; layer < kLayers; ++layer)
        if (v->stacks[layer]) v->stacks[layer]->count = 0;
    free_view_shakes(ctx, view);
    v->control_rotation = ages_vec3{0.0f, 0.0f, 0.0f};
    v->queries.count = v->queries.answer_count = 0;
    ages_camera_epic_pose_default(&ctx->host.space(), &v->pose);
    return AGES_OK;
}

ages_result AGES_CALL view_activate_rig(ages_plugin_ctx* ctx, ages_camera_view view, ages_camera_context context, uint32_t rig)
{
    if (!ctx || !rig) return AGES_ERR_INVALID_ARG;
    ViewRec* v = find_view(ctx, view);
    ContextRec* c = find_context(ctx, context);
    if (!v || !c || c->view.id != view.id) return AGES_ERR_INVALID_HANDLE;
    const SetRec* set = find_set(ctx, c->data.asset_id);
    const ages_camera_rig* r = set ? ages_camera_epic_find_rig(&set->view, rig) : nullptr;
    if (!r || r->layer != AGES_CAMERA_LAYER_MAIN) return AGES_ERR_NOT_FOUND;
    v->override_context = context;
    v->override_rig = rig;
    return AGES_OK;
}

ages_result AGES_CALL view_deactivate_rig(ages_plugin_ctx* ctx, ages_camera_view view)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    ViewRec* v = find_view(ctx, view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    v->override_context = ages_camera_context{0};
    v->override_rig = 0;
    return AGES_OK;
}

ages_result AGES_CALL view_set_control_rotation(ages_plugin_ctx* ctx, ages_camera_view view, const ages_vec3* ypr)
{
    if (!ctx || !ypr || !__builtin_isfinite(ypr->x) || !__builtin_isfinite(ypr->y) || !__builtin_isfinite(ypr->z))
        return AGES_ERR_INVALID_ARG;
    ViewRec* v = find_view(ctx, view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    v->control_rotation = *ypr;
    if (ages_camera_epic_stack* main = v->stacks[AGES_CAMERA_LAYER_MAIN])
        for (uint32_t i = 0; i < main->count; ++i) main->entries[i].control_rotation = *ypr;
    return AGES_OK;
}

ages_result AGES_CALL context_create(ages_plugin_ctx* ctx, const ages_camera_context_desc* desc, ages_camera_context* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof(*desc) || !desc->asset_id) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_CAMERA_CONTEXT_DESC_VERSION) return AGES_ERR_VERSION;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    if (!find_view(ctx, desc->view)) return AGES_ERR_INVALID_HANDLE;
    uint32_t in_view = 0;
    for (uint32_t i = 0; i < ctx->contexts.size(); ++i)
        if (ctx->context_data[ctx->contexts.index_at(i)]->view.id == desc->view.id) ++in_view;
    if (in_view >= AGES_CAMERA_MAX_CONTEXTS) return AGES_ERR_OUT_OF_MEMORY;

    ContextRec* c = ctx->host.alloc<ContextRec>(1, AGES_MEM_STATE);
    if (!c) return AGES_ERR_OUT_OF_MEMORY;
    memset(static_cast<void*>(c), 0, sizeof(*c));
    const uint64_t id = add_slot(ctx->contexts, ctx->context_data);
    if (id == AGES_NULL_ID) {
        ctx->host.free(c);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    c->view = desc->view;
    c->data.handle.id = id;
    c->data.asset_id = desc->asset_id;
    c->data.pivot.rot = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
    c->data.pivot.scale = ages_vec3{1.0f, 1.0f, 1.0f};
    c->data.priority = desc->priority;
    c->data.order = ++ctx->context_order;
    c->data.targets = c->targets;
    c->data.variables = c->variables;
    ctx->context_data[HandlePool::index(id)] = c;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL context_destroy(ages_plugin_ctx* ctx, ages_camera_context context)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    if (!find_context(ctx, context)) return AGES_ERR_INVALID_HANDLE;
    free_context(ctx, HandlePool::index(context.id));
    return AGES_OK;
}

ages_result AGES_CALL contexts_update(ages_plugin_ctx* ctx, const ages_camera_context_input* inputs, uint32_t count)
{
    if (!ctx || (count && !inputs)) return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_camera_context_input& in = inputs[i];
        ContextRec* c = find_context(ctx, in.context);
        const bool ok = c && in.tag_count <= AGES_CAMERA_MAX_TAGS && __builtin_isfinite(in.pivot.pos.x) &&
                        __builtin_isfinite(in.pivot.pos.y) && __builtin_isfinite(in.pivot.pos.z);
        if (!ok) {
            if (result == AGES_OK) result = c ? AGES_ERR_INVALID_ARG : AGES_ERR_INVALID_HANDLE;
            continue;
        }
        c->data.pivot = in.pivot;
        c->data.velocity = in.velocity;
        c->data.tag_count = in.tag_count;
        memcpy(c->data.tags, in.tags, sizeof(in.tags));
        c->data.priority = in.priority;
        c->data.flags = in.flags;
    }
    return result;
}

ages_result AGES_CALL context_set_targets(ages_plugin_ctx* ctx, ages_camera_context context, const ages_camera_target* targets,
                                          uint32_t count)
{
    if (!ctx || (count && !targets) || count > AGES_CAMERA_MAX_TARGETS) return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    ContextRec* c = find_context(ctx, context);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    if (count) memcpy(c->targets, targets, count * sizeof(*targets));
    c->data.target_count = count;
    return AGES_OK;
}

ages_result AGES_CALL variables_write(ages_plugin_ctx* ctx, const ages_camera_variable_write* writes, uint32_t count)
{
    if (!ctx || (count && !writes)) return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    const uint32_t control = ages_name_id(AGES_CAMERA_VARNAME_CONTROL_ROTATION);
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_camera_variable_write& w = writes[i];
        ViewRec* v = find_view(ctx, w.view);
        ContextRec* c = w.context.id ? find_context(ctx, w.context) : nullptr;
        if (!v || (w.context.id && !c) || !w.variable || w.type < AGES_CAMERA_VAR_FLOAT || w.type > AGES_CAMERA_VAR_ROTATION) {
            if (result == AGES_OK) result = v ? AGES_ERR_INVALID_ARG : AGES_ERR_INVALID_HANDLE;
            continue;
        }
        if (w.variable == control) {
            const ages_vec3 ypr = {w.value[0], w.value[1], w.value[2]};
            view_set_control_rotation(ctx, w.view, &ypr);
            continue;
        }
        bool full = false;
        if (c) upsert(c->variables, &c->data.variable_count, w, &full);
        else upsert(v->variables, &v->variable_count, w, &full);
        if (full && result == AGES_OK) result = AGES_ERR_OUT_OF_MEMORY;
    }
    return result;
}

ages_result AGES_CALL shake_start(ages_plugin_ctx* ctx, ages_camera_view view, const ages_camera_shake_params* p,
                                  ages_camera_shake* out)
{
    if (!ctx || !p || !out || p->size < sizeof(*p) || !__builtin_isfinite(p->scale) || p->play_space < -1 ||
        p->play_space > AGES_CAMERA_PLAY_USER)
        return AGES_ERR_INVALID_ARG;
    if (p->version != AGES_CAMERA_SHAKE_PARAMS_VERSION) return AGES_ERR_VERSION;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    ViewRec* v = find_view(ctx, view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    const SetRec* set = find_set(ctx, p->asset_id);
    const ages_camera_shake_desc* desc = set ? find_shake(set->view, p->shake) : nullptr;
    if (!desc) return AGES_ERR_NOT_FOUND;

    uint64_t id = AGES_NULL_ID;
    if (desc->flags & AGES_CAMERA_SHAKE_SINGLE_INSTANCE) {
        for (uint32_t i = 0; i < ctx->shakes.size(); ++i) {
            const ShakeRec& r = ctx->shake_data[ctx->shakes.index_at(i)];
            if (r.view.id == view.id && r.shake.asset_id == p->asset_id && r.shake.shake == p->shake) id = ctx->shakes.id_at(i);
        }
    }
    if (id == AGES_NULL_ID) {
        if (view_shake_count(ctx, view) >= AGES_CAMERA_MAX_SHAKES) return AGES_ERR_OUT_OF_MEMORY;
        id = add_slot(ctx->shakes, ctx->shake_data);
        if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    }
    ShakeRec& r = ctx->shake_data[HandlePool::index(id)];
    memset(static_cast<void*>(&r), 0, sizeof(r));
    r.view = view;
    r.shake.id = id;
    r.shake.asset_id = p->asset_id;
    r.shake.shake = p->shake;
    r.shake.scale = p->scale;
    r.shake.play_space = p->play_space < 0 ? desc->play_space : p->play_space;
    r.shake.user_rotation = p->user_rotation;
    ages_camera_epic_shake_start(&r.shake, desc, set->view.oscillators, p->duration_override,
                                 v->desc.seed ^ uint32_t(id) ^ uint32_t(id >> 32) * 0x9E3779B9u);
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL shake_stop(ages_plugin_ctx* ctx, ages_camera_shake shake, uint32_t immediately)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    if (!ctx->shakes.valid(shake.id)) return AGES_ERR_INVALID_HANDLE;
    ShakeRec& r = ctx->shake_data[HandlePool::index(shake.id)];
    const SetRec* set = find_set(ctx, r.shake.asset_id);
    const ages_camera_shake_desc* desc = set ? find_shake(set->view, r.shake.shake) : nullptr;
    if (desc) ages_camera_epic_shake_stop(&r.shake, desc, immediately);
    if (!desc || immediately) ctx->shakes.free(shake.id);
    return AGES_OK;
}

ages_result AGES_CALL source_create(ages_plugin_ctx* ctx, const ages_camera_source_desc* desc, ages_camera_source* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_CAMERA_SOURCE_DESC_VERSION) return AGES_ERR_VERSION;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    const SetRec* set = find_set(ctx, desc->asset_id);
    const ages_camera_shake_desc* shake = set ? find_shake(set->view, desc->shake) : nullptr;
    if (!shake) return AGES_ERR_NOT_FOUND;
    const uint64_t id = add_slot(ctx->sources, ctx->source_data);
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    SourceRec& r = ctx->source_data[HandlePool::index(id)];
    memset(static_cast<void*>(&r), 0, sizeof(r));
    r.desc = *desc;
    r.shake.id = id;
    r.shake.asset_id = desc->asset_id;
    r.shake.shake = desc->shake;
    r.shake.scale = 1.0f;
    r.shake.play_space = shake->play_space;
    ages_camera_epic_shake_start(&r.shake, shake, set->view.oscillators, 0.0f, uint32_t(id) ^ uint32_t(id >> 32));
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL source_destroy(ages_plugin_ctx* ctx, ages_camera_source source)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    return ctx->sources.free(source.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

ages_result AGES_CALL sources_update(ages_plugin_ctx* ctx, const ages_camera_source_update* updates, uint32_t count)
{
    if (!ctx || (count && !updates)) return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        if (!ctx->sources.valid(updates[i].source.id)) {
            result = AGES_ERR_INVALID_HANDLE;
            continue;
        }
        SourceRec& r = ctx->source_data[HandlePool::index(updates[i].source.id)];
        r.desc.position = updates[i].position;
        r.desc.scale = updates[i].scale;
    }
    return result;
}

} // namespace camera
} // namespace ages
