// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Root-motion warpers. The window rules and the warp itself are ports in
// ../epic; this file opens the windows a playing clip has and finds targets.
#include "warper.hpp"

#include "mathx.hpp"

namespace ages {
namespace motion {

using anim::Transform;

namespace {

constexpr uint32_t kMaxTargets = 64;

bool finite_transform(const ages_transform& t)
{
    const float sum = mathx::quat_dot(t.rot, t.rot) + dmath::length_sq(t.pos) + dmath::length_sq(t.scale);
    return sum - sum == 0.0f;
}

const ages_warp_target* find_target(const ages_warp_input& in, uint32_t name_id)
{
    const uint32_t n = in.targets ? (in.target_count < kMaxTargets ? in.target_count : kMaxTargets) : 0u;
    for (uint32_t i = 0; i < n; ++i)
        if (in.targets[i].name_id == name_id && finite_transform(in.targets[i].world)) return &in.targets[i];
    return nullptr;
}

// Warped root motion of one instance.
ages_transform warp_one(const ages_plugin_ctx& ctx, Warper& w, const ages_warp_input& in, float dt)
{
    anim::ClipView clip;
    const float times = in.prev_time + in.time;
    if (!in.clip || !ctx.registry.clip(in.clip, &clip) || times - times != 0.0f ||
        !finite_transform(in.root_motion) || !finite_transform(in.world_from_model)) {
        w.count = 0;
        return in.root_motion;
    }

    // Open the windows playback is inside of.
    uint32_t kept = 0;
    for (uint32_t i = 0; i < w.count; ++i)
        if (w.modifiers[i].clip == in.clip) w.modifiers[kept++] = w.modifiers[i];
    w.count = kept;
    for (uint32_t e = 0; e < clip.event_count && w.count < kMaxModifiers; ++e) {
        warp::Window window;
        if (!warp::window_of(clip.events[e], &window) || !(in.prev_time >= window.start && in.prev_time < window.end))
            continue;
        bool open = false;
        for (uint32_t i = 0; i < w.count; ++i) open = open || w.modifiers[i].event == e;
        if (open) continue;
        warp::Modifier& m = w.modifiers[w.count++];
        m = warp::Modifier{};
        m.clip = in.clip;
        m.event = e;
    }

    float rate = in.play_rate;
    if (!(rate - rate == 0.0f) || rate == 0.0f) rate = 1.0f;
    const warp::Playback playback = {in.prev_time, in.time, dt * rate};
    Transform world = Transform::from(in.world_from_model);
    world.q = dmath::quat_normalize(world.q);
    const Transform input = Transform::from(in.root_motion);
    Transform motion = input;
    kept = 0;
    for (uint32_t i = 0; i < w.count; ++i) {
        warp::Modifier m = w.modifiers[i];
        warp::Window window;
        if (m.event >= clip.event_count || !warp::window_of(clip.events[m.event], &window)) continue;
        // A rewound clip starts the window over.
        if (m.state != warp::kActive && in.prev_time < window.start) continue;
        warp::update(m, window, playback);
        if (m.state == warp::kRemoved) continue;
        if (m.state == warp::kActive) {
            warp::update_target(m, window, playback, find_target(in, window.name_id), world);
            motion = warp::process(m, window, clip, ctx.space, world, playback, motion);
        }
        w.modifiers[kept++] = m;
    }
    w.count = kept;

    const float weight = mathx::clampf(in.weight - in.weight == 0.0f ? in.weight : 1.0f, 0.0f, 1.0f);
    if (weight >= 1.0f) return motion.to_ages();
    return anim::transform_blend(input, motion, weight).to_ages();
}

}  // namespace

ages_result AGES_CALL warper_create(ages_plugin_ctx* ctx, const ages_warper_desc* desc, ages_warper* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc) || desc->version != AGES_WARPER_DESC_VERSION) return AGES_ERR_VERSION;
    Warper* w = ctx->host.create<Warper>();
    if (!w) return AGES_ERR_OUT_OF_MEMORY;
    w->user_data = desc->user_data;
    out->id = ctx->warpers.add(w);
    if (!out->id) {
        ctx->host.destroy(w);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result AGES_CALL warper_destroy(ages_plugin_ctx* ctx, ages_warper inst)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return ctx->warpers.remove(*ctx, ctx->host, inst.id) ? AGES_OK : AGES_ERR_INVALID_HANDLE;
}

void AGES_CALL warp_range(ages_plugin_ctx* ctx, const ages_warp_frame* frame, uint32_t begin, uint32_t end,
                          uint32_t)
{
    if (!ctx || !frame || frame->size < sizeof(*frame) || frame->version != AGES_WARP_FRAME_VERSION ||
        !frame->instances || !frame->inputs || !frame->root_motion_out)
        return;
    if (end > frame->instance_count) end = uint32_t(frame->instance_count);
    const float dt = mathx::clampf(frame->dt - frame->dt == 0.0f ? frame->dt : 0.0f, 0.0f, 1.0f);
    for (uint32_t i = begin; i < end; ++i) {
        Warper* w = ctx->warpers.find(frame->instances[i].id);
        frame->root_motion_out[i] = w ? warp_one(*ctx, *w, frame->inputs[i], dt) : frame->inputs[i].root_motion;
    }
}

bool warpers_save(const ages_plugin_ctx& ctx, BlobWriter& w)
{
    const InstanceTable<Warper>& table = ctx.warpers;
    if (!table.pool.save(w)) return false;
    for (uint32_t i = 0; i < table.pool.size(); ++i) {
        const Warper& item = *table.items[table.pool.index_at(i)];
        w.put(item.user_data);
        w.put(item.count);
        w.write(item.modifiers, uint64_t(item.count) * sizeof(warp::Modifier));
    }
    return w.ok();
}

ages_result warpers_load(ages_plugin_ctx& ctx, BlobReader& r)
{
    InstanceTable<Warper>& table = ctx.warpers;
    const ages_result result = table.pool.load(r);
    if (result < 0) return result;
    if (!table.items.resize(table.pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < table.pool.size(); ++i) {
        Warper* w = ctx.host.create<Warper>();
        if (!w) return AGES_ERR_OUT_OF_MEMORY;
        table.items[table.pool.index_at(i)] = w;
        if (r.get(&w->user_data) < 0 || r.get(&w->count) < 0 || w->count > kMaxModifiers ||
            r.read(w->modifiers, uint64_t(w->count) * sizeof(warp::Modifier)) < 0)
            return AGES_ERR_CORRUPT_DATA;
        for (uint32_t k = 0; k < w->count; ++k)
            if (w->modifiers[k].state > warp::kRemoved) return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

}  // namespace motion
}  // namespace ages
