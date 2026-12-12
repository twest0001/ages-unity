// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The frame: frame_begin (MAIN) picks contexts and rigs, evaluate_range and
// resolve_range (RANGE) write only their own views, frame_end (MAIN) hands out
// poses and events. Events are buffered per view, so the range split cannot
// change the result.
#include "src/cam_internal.hpp"

namespace dm = ages::dmath;

namespace ages {
namespace camera {
namespace {

constexpr uint32_t kLive = 1, kHeld = 2;       // ViewRec::evaluated
constexpr uint32_t kShakeEnded = 1;            // ages_camera_epic_shake::_pad0
constexpr uint64_t kIdMask = 0x0000FFFFFFFFFFFFull;

const ages_camera_epic_set* env_find_set(void* user, uint64_t asset_id)
{
    const SetRec* s = find_set(static_cast<ages_plugin_ctx*>(user), asset_id);
    return s ? &s->view : nullptr;
}

const ages_camera_epic_context* env_find_context(void* user, ages_camera_context context)
{
    const ContextRec* c = find_context(static_cast<ages_plugin_ctx*>(user), context);
    return c ? &c->data : nullptr;
}

void add_event(ViewRec* v, int32_t kind, uint64_t object, uint32_t name)
{
    if (v->event_count >= AGES_CAMERA_MAX_EVENTS) return;
    ages_camera_event& e = v->events[v->event_count++];
    e.view = v->handle;
    e.object = object;
    e.kind = kind;
    e.name = name;
}

ages_camera_epic_stack* stack_of(ages_plugin_ctx* ctx, ViewRec* v, uint32_t layer)
{
    if (v->stacks[layer]) return v->stacks[layer];
    ages_camera_epic_stack* s = ctx->host.alloc<ages_camera_epic_stack>(1, AGES_MEM_STATE);
    if (!s) return nullptr;
    memset(static_cast<void*>(s), 0, sizeof(*s));
    s->layer = layer;
    v->stacks[layer] = s;
    return s;
}

// Keep a persistent layer holding exactly the active set's rigs of that layer.
void sync_persistent(ages_plugin_ctx* ctx, ViewRec* v, uint32_t layer, const SetRec* set, const ContextRec* c)
{
    uint32_t rigs[AGES_CAMERA_MAX_STACK];
    uint32_t count = 0;
    for (uint32_t i = 0; i < set->view.rig_count && count < AGES_CAMERA_MAX_STACK; ++i)
        if (set->view.rigs[i].layer == int32_t(layer)) rigs[count++] = i;

    ages_camera_epic_stack* s = v->stacks[layer];
    if (!s && !count) return;
    if (!s) s = stack_of(ctx, v, layer);
    if (!s) return;

    bool same = s->count == count;
    for (uint32_t i = 0; same && i < count; ++i) {
        const ages_camera_epic_entry& e = s->entries[i];
        same = e.asset_id == set->asset_id && e.context.id == c->data.handle.id && e.rig == set->view.rigs[rigs[i]].name;
    }
    if (same) return;
    s->count = count;
    for (uint32_t i = 0; i < count; ++i) {
        ages_camera_epic_entry& e = s->entries[i];
        memset(static_cast<void*>(&e), 0, sizeof(e));
        e.id = ++s->next_id;
        e.asset_id = set->asset_id;
        e.context = c->data.handle;
        e.rig = set->view.rigs[rigs[i]].name;
        e.layout_hash = set->hashes[rigs[i]];
        e.flags = AGES_CAMERA_EPIC_ENTRY_FIRST_FRAME;
    }
}

ages_camera_epic_run make_run(const ages_plugin_ctx* ctx, ViewRec* v)
{
    ages_camera_epic_run run = {};
    run.dt = ctx->frame_dt;
    run.aspect = v->aspect;
    run.flags = (v->frame_flags & AGES_CAMERA_VIEW_CUT) ? AGES_CAMERA_EPIC_CUT : 0u;
    run.rng_seed = v->desc.seed;
    run.view_variables = v->variables;
    run.view_variable_count = v->variable_count;
    run.control_rotation = &v->control_rotation;
    run.queries = &v->queries;
    return run;
}

void begin_view(ages_plugin_ctx* ctx, ViewRec* v, const ages_camera_epic_env& env)
{
    ages_camera_epic_context contexts[AGES_CAMERA_MAX_CONTEXTS];
    uint32_t count = 0;
    for (uint32_t i = 0; i < ctx->contexts.size() && count < AGES_CAMERA_MAX_CONTEXTS; ++i) {
        const ContextRec* c = ctx->context_data[ctx->contexts.index_at(i)];
        if (c->view.id == v->handle.id) contexts[count++] = c->data;
    }
    const int32_t winner = ages_camera_epic_pick_context(contexts, count);

    const ContextRec* c = nullptr;
    uint32_t rig = 0;
    if (v->override_rig) c = find_context(ctx, v->override_context);
    if (c) rig = v->override_rig;
    else if (winner >= 0) c = find_context(ctx, contexts[winner].handle);
    if (!c) return;
    const SetRec* set = find_set(ctx, c->data.asset_id);
    if (!set) return;
    if (!rig) rig = ages_camera_epic_director_select(&set->view, &c->data, v->variables, v->variable_count);

    if (rig) {
        if (ages_camera_epic_stack* main = stack_of(ctx, v, AGES_CAMERA_LAYER_MAIN)) {
            const uint64_t id = ages_camera_epic_stack_push(main, &env, set->asset_id, c->data.handle, rig, 0,
                                                            &v->control_rotation);
            if (id) add_event(v, AGES_CAMERA_EVENT_RIG_ACTIVATED, id, rig);
        }
    }
    sync_persistent(ctx, v, AGES_CAMERA_LAYER_BASE, set, c);
    sync_persistent(ctx, v, AGES_CAMERA_LAYER_GLOBAL, set, c);
    sync_persistent(ctx, v, AGES_CAMERA_LAYER_VISUAL, set, c);
}

void run_persistent_layer(ViewRec* v, const ages_camera_epic_env& env, const ages_camera_epic_run& run, uint32_t layer)
{
    ages_camera_epic_stack* s = v->stacks[layer];
    if (s && s->count) ages_camera_epic_stack_run_persistent(s, &env, &run, &v->work, 0, 0);
}

void evaluate_view(ages_plugin_ctx* ctx, ViewRec* v, const ages_camera_epic_env& env)
{
    const ages_camera_epic_run run = make_run(ctx, v);
    ages_camera_epic_stack* main = v->stacks[AGES_CAMERA_LAYER_MAIN];
    v->resume = kResumeDone;
    v->evaluated = kHeld;
    if (!main || !main->count) return;

    ages_camera_epic_pose_default(&ctx->host.space(), &v->work);
    run_persistent_layer(v, env, run, AGES_CAMERA_LAYER_BASE);

    uint64_t before[AGES_CAMERA_MAX_STACK];
    uint32_t before_rig[AGES_CAMERA_MAX_STACK];
    const uint32_t before_count = main->count;
    for (uint32_t i = 0; i < before_count; ++i) {
        before[i] = main->entries[i].id;
        before_rig[i] = main->entries[i].rig;
    }
    ages_camera_epic_stack_run_transient(main, &env, &run, &v->work);
    for (uint32_t i = 0; i < before_count; ++i) {
        bool alive = false;
        for (uint32_t k = 0; k < main->count; ++k) alive = alive || main->entries[k].id == before[i];
        if (!alive) add_event(v, AGES_CAMERA_EVENT_RIG_REMOVED, before[i], before_rig[i]);
    }
    if (!(v->work.flags & AGES_CAMERA_POSE_VALID)) return;
    v->evaluated = kLive;

    ages_camera_epic_stack* global = v->stacks[AGES_CAMERA_LAYER_GLOBAL];
    if (global && global->count)
        v->resume = ages_camera_epic_stack_run_persistent(global, &env, &run, &v->work, 0, 1);
}

void resolve_view(ages_plugin_ctx* ctx, ViewRec* v, const ages_camera_epic_env& env)
{
    if (v->evaluated == kLive) {
        const ages_camera_epic_run run = make_run(ctx, v);
        const ages_space& space = ctx->host.space();
        if (v->resume != kResumeDone) {
            ages_camera_epic_stack_run_persistent(v->stacks[AGES_CAMERA_LAYER_GLOBAL], &env, &run, &v->work, v->resume, 0);
            v->resume = kResumeDone;
        }
        run_persistent_layer(v, env, run, AGES_CAMERA_LAYER_VISUAL);

        for (uint32_t i = 0; i < ctx->shakes.size(); ++i) {
            ShakeRec& r = ctx->shake_data[ctx->shakes.index_at(i)];
            if (r.view.id != v->handle.id) continue;
            const SetRec* set = find_set(ctx, r.shake.asset_id);
            const ages_camera_shake_desc* desc = set ? find_shake(set->view, r.shake.shake) : nullptr;
            ages_camera_epic_shake_delta delta;
            if (desc && ages_camera_epic_shake_update(&r.shake, desc, set->view.oscillators, ctx->frame_dt, &delta)) {
                ages_camera_epic_shake_apply(&space, &delta, r.shake.scale, r.shake.play_space, r.shake.user_rotation, &v->work);
            } else {
                r.shake._pad0 = kShakeEnded;
                add_event(v, AGES_CAMERA_EVENT_SHAKE_ENDED, r.shake.id, r.shake.shake);
            }
        }
        for (uint32_t i = 0; i < ctx->sources.size(); ++i) {
            const SourceRec& r = ctx->source_data[ctx->sources.index_at(i)];
            if (!r.active) continue;
            const float distance = dm::distance(v->work.position, r.desc.position);
            const float gain = r.desc.scale * ages_camera_epic_attenuation(distance, r.desc.inner_radius,
                                                                           r.desc.outer_radius, r.desc.attenuation);
            if (gain > 0.0f)
                ages_camera_epic_shake_apply(&space, &r.delta, gain, r.shake.play_space, ages_vec3{0.0f, 0.0f, 0.0f}, &v->work);
        }
        if (v->frame_flags & AGES_CAMERA_VIEW_CUT) {
            v->work.flags |= AGES_CAMERA_POSE_CUT;
            add_event(v, AGES_CAMERA_EVENT_CUT, 0, v->work.active_rig);
        }
        v->pose = v->work;
    }
    v->queries.answer_count = 0;
    v->resolved = 1;
}

} // namespace

ages_camera_epic_env make_env(ages_plugin_ctx* ctx)
{
    return ages_camera_epic_env{ctx, env_find_set, env_find_context, &ctx->host.space()};
}

ages_result AGES_CALL frame_begin(ages_plugin_ctx* ctx, float dt, const ages_camera_frame_view* views, uint32_t count)
{
    if (!ctx || (count && !views) || count > AGES_CAMERA_MAX_VIEWS || !(dt >= 0.0f) || !__builtin_isfinite(dt))
        return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    for (uint32_t i = 0; i < count; ++i) {
        if (!find_view(ctx, views[i].view)) return AGES_ERR_INVALID_HANDLE;
        if (!(views[i].aspect > 0.0f)) return AGES_ERR_INVALID_ARG;
        for (uint32_t k = 0; k < i; ++k)
            if (views[k].view.id == views[i].view.id) return AGES_ERR_INVALID_ARG;
    }
    ctx->frame.clear();
    for (uint32_t i = 0; i < count; ++i)
        if (!ctx->frame.push(views[i].view)) return AGES_ERR_OUT_OF_MEMORY;
    ctx->frame_dt = dt;
    ctx->in_frame = 1;

    const ages_camera_epic_env env = make_env(ctx);
    for (uint32_t i = 0; i < count; ++i) {
        ViewRec* v = find_view(ctx, views[i].view);
        v->aspect = views[i].aspect;
        v->frame_flags = views[i].flags;
        v->evaluated = v->resolved = 0;
        v->resume = kResumeDone;
        v->queries.count = 0;
        v->event_count = 0;
        begin_view(ctx, v, env);
    }
    for (uint32_t i = 0; i < ctx->sources.size(); ++i) {
        SourceRec& r = ctx->source_data[ctx->sources.index_at(i)];
        const SetRec* set = find_set(ctx, r.desc.asset_id);
        const ages_camera_shake_desc* desc = set ? find_shake(set->view, r.desc.shake) : nullptr;
        r.active = desc ? ages_camera_epic_shake_update(&r.shake, desc, set->view.oscillators, dt, &r.delta) : 0u;
    }
    return AGES_OK;
}

ages_result AGES_CALL evaluate_range(ages_plugin_ctx* ctx, uint32_t begin, uint32_t end)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    if (begin > end || end > ctx->frame.size()) return AGES_ERR_INVALID_ARG;
    const ages_camera_epic_env env = make_env(ctx);
    for (uint32_t i = begin; i < end; ++i) {
        ViewRec* v = find_view(ctx, ctx->frame[i]);
        if (v->evaluated) return AGES_CAMERA_ERR_FRAME_ORDER;
        evaluate_view(ctx, v, env);
    }
    return AGES_OK;
}

ages_result AGES_CALL resolve_range(ages_plugin_ctx* ctx, uint32_t begin, uint32_t end)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    if (begin > end || end > ctx->frame.size()) return AGES_ERR_INVALID_ARG;
    const ages_camera_epic_env env = make_env(ctx);
    for (uint32_t i = begin; i < end; ++i) {
        ViewRec* v = find_view(ctx, ctx->frame[i]);
        if (!v->evaluated || v->resolved) return AGES_CAMERA_ERR_FRAME_ORDER;
        resolve_view(ctx, v, env);
    }
    return AGES_OK;
}

ages_result AGES_CALL queries_read(ages_plugin_ctx* ctx, uint32_t flags, ages_camera_query* out, uint32_t capacity,
                                   uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    uint32_t total = 0;
    for (uint32_t pass = 0; pass < 2; ++pass) {
        uint32_t n = 0;
        for (const ages_camera_view handle : ctx->frame) {
            const ViewRec* v = find_view(ctx, handle);
            if (!v) continue;
            for (uint32_t q = 0; q < v->queries.count; ++q) {
                if (!(v->queries.wanted[q].flags & flags)) continue;
                if (pass) {
                    out[n] = v->queries.wanted[q];
                    out[n].id = (out[n].id & kIdMask) | (uint64_t(HandlePool::index(handle.id)) << 48);
                    out[n].view = handle;
                }
                ++n;
            }
        }
        total = n;
        *out_count = total;
        if (total > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    }
    return AGES_OK;
}

ages_result AGES_CALL queries_submit(ages_plugin_ctx* ctx, const ages_camera_query_result* results, uint32_t count)
{
    if (!ctx || (count && !results)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t slot = uint32_t(results[i].id >> 48);
        const uint64_t id = ctx->views.id_of_index(slot);
        if (id == AGES_NULL_ID) continue;
        ages_camera_epic_queries& q = ctx->view_data[slot]->queries;
        uint32_t at = 0;
        while (at < q.answer_count && q.answers[at].id != results[i].id) ++at;
        if (at == q.answer_count) {
            if (at >= AGES_CAMERA_MAX_QUERIES) continue;
            ++q.answer_count;
        }
        q.answers[at] = results[i];
    }
    return AGES_OK;
}

ages_result AGES_CALL frame_end(ages_plugin_ctx* ctx, ages_camera_pose* out_poses, uint32_t pose_count,
                                ages_camera_event* out_events, uint32_t event_capacity, uint32_t* out_event_count)
{
    if (!ctx || (pose_count && !out_poses) || (event_capacity && !out_events)) return AGES_ERR_INVALID_ARG;
    if (!ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    if (pose_count < ctx->frame.size()) return AGES_ERR_BUFFER_TOO_SMALL;
    for (const ages_camera_view handle : ctx->frame)
        if (!find_view(ctx, handle)->resolved) return AGES_CAMERA_ERR_FRAME_ORDER;

    uint32_t events = 0;
    for (uint32_t i = 0; i < ctx->frame.size(); ++i) {
        const ViewRec* v = find_view(ctx, ctx->frame[i]);
        out_poses[i] = v->pose;
        for (uint32_t e = 0; e < v->event_count && events < event_capacity; ++e) out_events[events++] = v->events[e];
    }
    if (out_event_count) *out_event_count = events;
    for (uint32_t i = ctx->shakes.size(); i-- > 0;)
        if (ctx->shake_data[ctx->shakes.index_at(i)].shake._pad0 == kShakeEnded) ctx->shakes.free(ctx->shakes.id_at(i));
    ctx->in_frame = 0;
    return AGES_OK;
}

} // namespace camera
} // namespace ages
