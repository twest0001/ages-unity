// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Layered clip players: commands (MAIN) and batch evaluation (RANGE).
#include <string.h>

#include "ages/animcore/pose.hpp"
#include "context.hpp"

namespace ages {
namespace anim {
namespace {

constexpr uint32_t kSlots = AGES_ANIM_MAX_LAYER_SLOTS;
constexpr uint32_t kLayers = AGES_ANIM_MAX_LAYERS;
constexpr uint32_t kPlayFlags = AGES_ANIM_PLAY_LOOP | AGES_ANIM_PLAY_ONCE | AGES_ANIM_PLAY_ADD_SLOT |
                                AGES_ANIM_PLAY_NORMALIZED | AGES_ANIM_PLAY_NO_ROOT_MOTION;
constexpr uint32_t kMaxHits = 256;  // events per slot per frame

bool slot_loops(const Slot& s, const ClipView& clip)
{
    if (s.flags & AGES_ANIM_PLAY_ONCE) return false;
    return (s.flags & AGES_ANIM_PLAY_LOOP) || clip.looping();
}

/* ---- commands ------------------------------------------------------------- */

void clear_player_slots(Layer& layer) { memset(layer.slots, 0, sizeof layer.slots); }

void start_blend(Slot& s, float target, float time, int32_t kind)
{
    s.start_weight = s.weight;
    s.target_weight = target;
    s.blend_time = time;
    s.blend_elapsed = 0.0f;
    s.blend_kind = kind;
    if (time <= 0.0f || kind == AGES_ANIM_BLEND_CUT) {
        s.weight = s.start_weight = target;
        s.blend_time = 0.0f;
    }
}

// A free slot, else the lightest fading one, else the lightest.
Slot& take_slot(Layer& layer)
{
    for (Slot& s : layer.slots)
        if (!s.clip) return s;
    Slot* best = nullptr;
    for (Slot& s : layer.slots)
        if ((s.state & kSlotFading) && (!best || s.weight < best->weight)) best = &s;
    if (!best) {
        best = &layer.slots[0];
        for (Slot& s : layer.slots)
            if (s.weight < best->weight) best = &s;
    }
    return *best;
}

bool play(ages_plugin_ctx* ctx, const ages_anim_play_cmd& cmd)
{
    Player* p = find_player(ctx, cmd.player);
    ClipView clip;
    SkeletonView skel;
    if (!p || cmd.layer >= p->layer_count || !ctx->registry.clip(cmd.clip, &clip) ||
        !ctx->registry.skeleton(p->skeleton, &skel) || clip.skeleton_hash != skel.content_hash ||
        (cmd.flags & ~kPlayFlags) != 0 || !finitef(cmd.start_time) || !finitef(cmd.rate) ||
        !(cmd.weight >= 0.0f && cmd.weight <= 1.0f) || !(cmd.blend_time >= 0.0f && finitef(cmd.blend_time)) ||
        cmd.blend_kind < AGES_ANIM_BLEND_LINEAR || cmd.blend_kind > AGES_ANIM_BLEND_CUT)
        return false;
    Layer& layer = p->layers[cmd.layer];
    if (!(cmd.flags & AGES_ANIM_PLAY_ADD_SLOT)) {
        for (Slot& s : layer.slots) {
            if (!s.clip) continue;
            start_blend(s, 0.0f, cmd.blend_time, cmd.blend_kind);
            s.state |= kSlotFading;
        }
    }
    Slot& s = take_slot(layer);
    memset(&s, 0, sizeof s);
    s.clip = cmd.clip;
    float time = cmd.start_time;
    if (cmd.flags & AGES_ANIM_PLAY_NORMALIZED) time *= clip.duration;
    s.flags = cmd.flags;
    s.time = clip.clamp_time(time, slot_loops(s, clip) && (time < 0.0f || time > clip.duration));
    s.rate = cmd.rate;
    s.sync_group = cmd.sync_group;
    s.state = kSlotFresh;
    start_blend(s, cmd.weight, cmd.blend_time, cmd.blend_kind);
    return true;
}

bool set_param(ages_plugin_ctx* ctx, const ages_anim_param_cmd& cmd)
{
    Player* p = find_player(ctx, cmd.player);
    if (!p || cmd.layer >= p->layer_count || !finitef(cmd.value) || !(cmd.blend_time >= 0.0f && finitef(cmd.blend_time)))
        return false;
    Layer& layer = p->layers[cmd.layer];
    switch (cmd.param) {
    case AGES_ANIM_PARAM_RATE:
        for (Slot& s : layer.slots)
            if (s.clip) s.rate = cmd.value;
        return true;
    case AGES_ANIM_PARAM_TIME:
        for (Slot& s : layer.slots) {
            ClipView clip;
            if (!s.clip || !ctx->registry.clip(s.clip, &clip)) continue;
            s.time = clip.clamp_time(cmd.value, slot_loops(s, clip) && (cmd.value < 0.0f || cmd.value > clip.duration));
            s.state &= ~kSlotFresh;
        }
        return true;
    case AGES_ANIM_PARAM_SLOT_WEIGHT:
        if (cmd.slot >= kSlots || !layer.slots[cmd.slot].clip || !(cmd.value >= 0.0f && cmd.value <= 1.0f))
            return false;
        start_blend(layer.slots[cmd.slot], cmd.value, cmd.blend_time, AGES_ANIM_BLEND_LINEAR);
        layer.slots[cmd.slot].state &= ~kSlotFading;
        return true;
    case AGES_ANIM_PARAM_LAYER_WEIGHT:
        if (!(cmd.value >= 0.0f && cmd.value <= 1.0f)) return false;
        layer.start_weight = layer.weight;
        layer.target_weight = cmd.value;
        layer.blend_time = cmd.blend_time;
        layer.blend_elapsed = 0.0f;
        if (cmd.blend_time <= 0.0f) layer.weight = layer.start_weight = cmd.value;
        return true;
    case AGES_ANIM_PARAM_STOP:
        for (Slot& s : layer.slots) {
            if (!s.clip) continue;
            start_blend(s, 0.0f, cmd.blend_time, AGES_ANIM_BLEND_LINEAR);
            s.state |= kSlotFading;
        }
        return true;
    default:
        return false;
    }
}

/* ---- evaluation ----------------------------------------------------------- */

struct Advance {
    ClipView clip;
    float t0, t1;
    int32_t loops;
    bool active;
};

float blend_value(float start, float target, float* elapsed, float time, int32_t kind, float dt)
{
    if (*elapsed >= time) return target;
    *elapsed += dt;
    if (*elapsed >= time) {
        *elapsed = time;
        return target;
    }
    const float a = *elapsed / time;
    return lerpf(start, target, kind == AGES_ANIM_BLEND_SMOOTH ? ease(AGES_EASE_HERMITE_CUBIC, a) : a);
}

void advance_time(const Slot& s, const ClipView& clip, float dt, Advance* a)
{
    a->t0 = s.time;
    a->loops = 0;
    const float d = clip.duration;
    float t = s.time + dt * s.rate;
    if (d <= 0.0f || !finitef(t)) {
        t = 0.0f;
    } else if (slot_loops(s, clip)) {
        float wraps = __builtin_floorf(t / d);
        wraps = clampf(wraps, -1000.0f, 1000.0f);
        a->loops = int32_t(wraps);
        t = clampf(t - wraps * d, 0.0f, d);
    } else {
        t = clampf(t, 0.0f, d);
    }
    a->t1 = t;
}

// The follower time that matches the leader's time `tl`: by the leader's pair of
// sync markers around tl, else by normalized time. `hint` picks between repeats.
float sync_time(const ClipView& leader, float tl, const ClipView& follower, float hint, bool looping)
{
    const uint32_t nl = leader.sync_count, nf = follower.sync_count;
    if (nl && nf && leader.duration > 0.0f && follower.duration > 0.0f) {
        uint32_t b = 0;
        while (b < nl && leader.sync_markers[b].time <= tl) ++b;
        const bool wraps = b == 0 || b == nl;
        if (!wraps || looping) {
            const ClipSyncMarker& from = leader.sync_markers[b == 0 ? nl - 1 : b - 1];
            const ClipSyncMarker& to = leader.sync_markers[b == nl ? 0 : b];
            float span = to.time - from.time, into = tl - from.time;
            if (span <= 0.0f) span += leader.duration;
            if (into < 0.0f) into += leader.duration;
            const float u = span > 0.0f ? saturate(into / span) : 0.0f;
            float best = 0.0f, best_distance = 0.0f;
            bool found = false;
            for (uint32_t i = 0; i < nf; ++i) {
                const uint32_t j = i + 1 == nf ? 0 : i + 1;
                if (follower.sync_markers[i].name_id != from.name_id || follower.sync_markers[j].name_id != to.name_id)
                    continue;
                const float start = follower.sync_markers[i].time;
                float length = follower.sync_markers[j].time - start;
                if (length <= 0.0f) {
                    if (!looping) continue;
                    length += follower.duration;
                }
                float inside = hint - start;
                if (inside < 0.0f) inside += follower.duration;
                const float distance = inside <= length ? 0.0f : follower.duration - inside;
                if (!found || distance < best_distance) {
                    found = true;
                    best_distance = distance;
                    best = start + u * length;
                }
            }
            if (found) {
                if (best >= follower.duration && looping) best -= follower.duration;
                return clampf(best, 0.0f, follower.duration);
            }
        }
    }
    return leader.duration > 0.0f ? saturate(tl / leader.duration) * follower.duration : 0.0f;
}

void advance_player(ages_plugin_ctx* ctx, Player& p, float dt, Advance (*adv)[kSlots])
{
    for (uint32_t l = 0; l < p.layer_count; ++l) {
        Layer& layer = p.layers[l];
        layer.weight = blend_value(layer.start_weight, layer.target_weight, &layer.blend_elapsed, layer.blend_time,
                                   AGES_ANIM_BLEND_LINEAR, dt);
        for (uint32_t i = 0; i < kSlots; ++i) {
            Slot& s = layer.slots[i];
            Advance& a = adv[l][i];
            a.active = s.clip && ctx->registry.clip(s.clip, &a.clip);
            if (!a.active) continue;
            s.weight = blend_value(s.start_weight, s.target_weight, &s.blend_elapsed, s.blend_time, s.blend_kind, dt);
            advance_time(s, a.clip, dt, &a);
        }
    }
    // Followers of a sync group take their interval from the group's leader.
    for (uint32_t l = 0; l < p.layer_count; ++l) {
        for (uint32_t i = 0; i < kSlots; ++i) {
            const Slot& s = p.layers[l].slots[i];
            Advance& a = adv[l][i];
            if (!a.active || !s.sync_group) continue;
            uint32_t ll = l, li = i;
            float best = -1.0f;
            for (uint32_t m = 0; m < p.layer_count; ++m) {
                for (uint32_t k = 0; k < kSlots; ++k) {
                    const Slot& o = p.layers[m].slots[k];
                    const float w = o.weight * p.layers[m].weight;
                    if (adv[m][k].active && o.sync_group == s.sync_group && w > best) best = w, ll = m, li = k;
                }
            }
            if (ll == l && li == i) continue;
            const Advance& lead = adv[ll][li];  // leaders are never rewritten
            const bool looping = slot_loops(s, a.clip);
            const bool forward = lead.loops > 0 || (lead.loops == 0 && lead.t1 >= lead.t0);
            a.t0 = sync_time(lead.clip, lead.t0, a.clip, s.time, looping);
            a.t1 = sync_time(lead.clip, lead.t1, a.clip, a.t0, looping);
            a.loops = 0;
            if (looping && forward && a.t1 < a.t0) a.loops = 1;
            if (looping && !forward && a.t1 > a.t0) a.loops = -1;
        }
    }
}

struct EventSink {
    ages_anim_event* out;
    uint32_t capacity;
    uint32_t count;
    bool overflow;

    void add(const Player& p, const Slot& s, const ClipView& clip, uint32_t event, int32_t phase, float time,
             uint32_t layer, float weight)
    {
        if (count >= capacity) {
            overflow = true;
            return;
        }
        const ages_clip_event& e = clip.events[event];
        out[count++] = ages_anim_event{p.user_data, s.clip, e.name_id, e.kind, phase, time, weight, layer};
    }
};

struct Workspace {
    ages_transform* sample;  // [bones]
    ages_transform* mix;     // [bones]
    float* clip_curves;      // [AGES_ANIM_MAX_CURVES]
    float* layer_curves;     // [curve_count]
    uint8_t* layer_has;      // [curve_count]
    ClipEventHit* hits;      // [kMaxHits]
};

void emit_events(const Player& p, const Slot& s, const Advance& a, uint32_t layer, float weight, const Workspace& w,
                 EventSink* sink)
{
    uint32_t n = a.clip.events_between(a.t0, a.t1, a.loops, (s.state & kSlotFresh) != 0, w.hits, kMaxHits);
    if (n > kMaxHits) {
        sink->overflow = true;
        n = kMaxHits;
    }
    for (uint32_t i = 0; i < n; ++i)
        sink->add(p, s, a.clip, w.hits[i].event, w.hits[i].phase, w.hits[i].time, layer, weight);
}

// END for every window the playhead is still inside when a slot goes away.
void end_windows(const Player& p, const Slot& s, const Advance& a, uint32_t layer, EventSink* sink)
{
    const float t = a.t1;
    for (uint32_t i = 0; i < a.clip.event_count; ++i) {
        const ages_clip_event& e = a.clip.events[i];
        if (e.end_time <= e.start_time) continue;
        const bool inside = s.rate >= 0.0f ? e.start_time <= t && t < e.end_time : e.start_time < t && t <= e.end_time;
        if (inside) sink->add(p, s, a.clip, i, AGES_ANIM_EVENT_END, t, layer, 0.0f);
    }
}

struct Weighted {
    ages_quat q = {0.0f, 0.0f, 0.0f, 0.0f};
    ages_vec3 t = {0.0f, 0.0f, 0.0f};
    ages_vec3 s = {0.0f, 0.0f, 0.0f};

    void add(const Transform& x, float w)
    {
        const ages_quat r = quat_closest(x.q, q);
        q = ages_quat{q.x + r.x * w, q.y + r.y * w, q.z + r.z * w, q.w + r.w * w};
        t += x.t * w;
        s += x.s * w;
    }
    Transform result(float total) const
    {
        const float inv = 1.0f / total;
        return Transform(quat_normalize(q), t * inv, s * inv);
    }
};

// The weighted pose of a layer's slots into `out`.
void layer_pose(const Layer& layer, const Advance* adv, const SkeletonView& skel, bool additive, float sum,
                const Workspace& w, ages_transform* out)
{
    const uint32_t bones = skel.bone_count;
    uint32_t used = 0, only = 0;
    for (uint32_t i = 0; i < kSlots; ++i)
        if (adv[i].active && layer.slots[i].weight > 0.0f) ++used, only = i;

    const auto sample = [&](uint32_t i, ages_transform* into) {
        adv[i].clip.sample(adv[i].t1, false, into, nullptr);
        if (additive && !adv[i].clip.additive()) make_additive(into, skel.ref_local, bones, into);
    };
    if (used == 1) {
        sample(only, out);
        return;
    }
    bool first = true;
    for (uint32_t i = 0; i < kSlots; ++i) {
        const float weight = layer.slots[i].weight;
        if (!adv[i].active || weight <= 0.0f) continue;
        sample(i, w.sample);
        for (uint32_t b = 0; b < bones; ++b) {
            const Transform x = Transform::from(w.sample[b]);
            if (first) {
                out[b] = Transform(ages_quat{x.q.x * weight, x.q.y * weight, x.q.z * weight, x.q.w * weight},
                                   x.t * weight, x.s * weight)
                             .to_ages();
            } else {
                const ages_quat r = quat_closest(x.q, out[b].rot);
                out[b].rot = ages_quat{out[b].rot.x + r.x * weight, out[b].rot.y + r.y * weight,
                                       out[b].rot.z + r.z * weight, out[b].rot.w + r.w * weight};
                out[b].pos += x.t * weight;
                out[b].scale += x.s * weight;
            }
        }
        first = false;
    }
    const float inv = 1.0f / sum;
    for (uint32_t b = 0; b < bones; ++b) {
        out[b].rot = quat_normalize(out[b].rot);
        out[b].pos = out[b].pos * inv;
        out[b].scale = out[b].scale * inv;
    }
}

void layer_curves(const Player& p, const Layer& layer, const Advance* adv, float sum, float eff, bool additive,
                  const Workspace& w, float* out)
{
    for (uint32_t k = 0; k < p.curve_count; ++k) w.layer_curves[k] = 0.0f, w.layer_has[k] = 0;
    for (uint32_t i = 0; i < kSlots; ++i) {
        const float weight = layer.slots[i].weight;
        const ClipView& clip = adv[i].clip;
        if (!adv[i].active || weight <= 0.0f || !clip.curve_count) continue;
        clip.sample(adv[i].t1, false, nullptr, w.clip_curves);
        for (uint32_t c = 0; c < clip.curve_count; ++c) {
            for (uint32_t k = 0; k < p.curve_count; ++k) {
                if (p.curve_ids[k] != clip.curve_name_ids[c]) continue;
                w.layer_curves[k] += w.clip_curves[c] * weight;
                w.layer_has[k] = 1;
            }
        }
    }
    for (uint32_t k = 0; k < p.curve_count; ++k) {
        if (!w.layer_has[k]) continue;
        const float value = w.layer_curves[k] / sum;
        out[k] = additive ? out[k] + value * eff : lerpf(out[k], value, eff);
    }
}

void evaluate_player(ages_plugin_ctx* ctx, const ages_anim_frame& frame, uint32_t index, ScratchArena& arena)
{
    const bool advance = !(frame.flags & AGES_ANIM_FRAME_NO_ADVANCE);
    if (frame.root_motion) frame.root_motion[index] = Transform().to_ages();
    if (frame.event_counts) frame.event_counts[index] = 0;
    Player* p = find_player(ctx, frame.players[index]);
    SkeletonView skel;
    if (!p || !ctx->registry.skeleton(p->skeleton, &skel)) return;

    const uint32_t bones = skel.bone_count;
    const uint64_t mark = arena.mark();
    Workspace w;
    w.sample = arena.alloc<ages_transform>(bones);
    w.mix = arena.alloc<ages_transform>(bones);
    w.clip_curves = arena.alloc<float>(AGES_ANIM_MAX_CURVES);
    w.layer_curves = arena.alloc<float>(p->curve_count);
    w.layer_has = arena.alloc<uint8_t>(p->curve_count);
    w.hits = arena.alloc<ClipEventHit>(kMaxHits);
    Advance(*adv)[kSlots] = reinterpret_cast<Advance(*)[kSlots]>(arena.alloc<Advance>(kLayers * kSlots));
    if (!w.sample || !w.mix || !w.clip_curves || !w.layer_curves || !w.layer_has || !w.hits || !adv) {
        arena.rewind(mark);
        return;
    }
    const float dt = advance && finitef(frame.dt) && frame.dt > 0.0f ? frame.dt : 0.0f;
    advance_player(ctx, *p, dt, adv);

    const bool want_events = advance && frame.events && frame.event_counts && !(frame.flags & AGES_ANIM_FRAME_NO_EVENTS);
    EventSink sink = {want_events ? frame.events + uint64_t(index) * frame.max_events_per_player : nullptr,
                      want_events ? frame.max_events_per_player : 0, 0, false};

    ages_transform* out = frame.poses + frame.pose_offsets[index];
    float* curves = frame.curves && frame.curve_offsets ? frame.curves + frame.curve_offsets[index] : nullptr;
    if (curves)
        for (uint32_t k = 0; k < p->curve_count; ++k) curves[k] = 0.0f;
    memcpy(out, skel.ref_local, size_t(bones) * sizeof *out);
    Transform motion;

    for (uint32_t l = 0; l < p->layer_count; ++l) {
        Layer& layer = p->layers[l];
        float sum = 0.0f;
        for (uint32_t i = 0; i < kSlots; ++i) {
            if (!adv[l][i].active) continue;
            sum += layer.slots[i].weight;
            if (want_events)
                emit_events(*p, layer.slots[i], adv[l][i], l, layer.slots[i].weight * layer.weight, w, &sink);
        }
        const float eff = layer.weight * saturate(sum);
        if (sum <= 0.0f || eff <= 0.0f) continue;
        const bool additive = layer.mode == AGES_ANIM_LAYER_ADDITIVE;
        MaskView mask;
        const float* weights = layer.mask && ctx->registry.mask(layer.mask, &mask) && mask.bone_count == bones
                                   ? mask.weights
                                   : nullptr;

        if (!additive && eff >= 1.0f && !weights) {
            layer_pose(layer, adv[l], skel, false, sum, w, out);
        } else {
            layer_pose(layer, adv[l], skel, additive, sum, w, w.mix);
            if (additive) apply_additive(out, w.mix, eff, weights, bones, out);
            else blend_poses(out, w.mix, eff, weights, bones, out);
        }
        if (curves && p->curve_count) layer_curves(*p, layer, adv[l], sum, eff, additive, w, curves);

        if (!additive && advance && frame.root_motion) {
            Weighted sum_motion;
            for (uint32_t i = 0; i < kSlots; ++i) {
                const Slot& s = layer.slots[i];
                const Advance& a = adv[l][i];
                if (!a.active || s.weight <= 0.0f) continue;
                Transform delta;
                if (!(s.flags & AGES_ANIM_PLAY_NO_ROOT_MOTION)) delta = a.clip.root_motion(a.t0, a.t1, a.loops);
                sum_motion.add(delta, s.weight);
            }
            const float root_weight = eff * (weights ? weights[0] : 1.0f);
            motion = transform_blend(motion, sum_motion.result(sum), root_weight);
        }
    }

    if (advance) {
        for (uint32_t l = 0; l < p->layer_count; ++l) {
            for (uint32_t i = 0; i < kSlots; ++i) {
                Slot& s = p->layers[l].slots[i];
                if (!adv[l][i].active) continue;
                s.time = adv[l][i].t1;
                s.state &= ~kSlotFresh;
                if ((s.state & kSlotFading) && s.blend_elapsed >= s.blend_time) {
                    if (want_events) end_windows(*p, s, adv[l][i], l, &sink);
                    memset(&s, 0, sizeof s);
                }
            }
        }
    }
    if (frame.flags & AGES_ANIM_FRAME_OUT_MODEL) local_to_model(skel.parents, bones, out, out);
    if (frame.root_motion) frame.root_motion[index] = motion.to_ages();
    if (frame.event_counts) frame.event_counts[index] = sink.overflow ? sink.capacity + 1 : sink.count;
    arena.rewind(mark);
}

}  // namespace

bool reserve_scratch(ages_plugin_ctx* ctx, uint32_t bones)
{
    const uint64_t bytes = 2ull * bones * sizeof(ages_transform) + AGES_ANIM_MAX_CURVES * (2 * sizeof(float) + 1) +
                           kMaxHits * sizeof(ClipEventHit) + kLayers * kSlots * sizeof(Advance) + 1024;
    return ctx->scratch.reserve_bytes(bytes);
}

ages_result AGES_CALL player_create(ages_plugin_ctx* ctx, const ages_anim_player_desc* desc, ages_anim_player* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof *desc) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_ANIM_PLAYER_DESC_VERSION) return AGES_ERR_VERSION;
    if (desc->layer_count == 0 || desc->layer_count > kLayers || desc->flags != 0 ||
        desc->curve_count > AGES_ANIM_MAX_CURVES || (desc->curve_count && !desc->curve_name_ids))
        return AGES_ERR_INVALID_ARG;
    SkeletonView skel;
    if (!ctx->registry.skeleton(desc->skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    if (!reserve_scratch(ctx, skel.bone_count)) return AGES_ERR_OUT_OF_MEMORY;

    Player* p = ctx->host.alloc<Player>(1, AGES_MEM_STATE);
    uint32_t* ids = desc->curve_count ? ctx->host.alloc<uint32_t>(desc->curve_count, AGES_MEM_STATE) : nullptr;
    const uint64_t id = p && (ids || !desc->curve_count) ? ctx->pool.alloc() : AGES_NULL_ID;
    if (!id || (ctx->players.size() < ctx->pool.slot_count() && !ctx->players.resize(ctx->pool.slot_count()))) {
        if (id) ctx->pool.free(id);
        ctx->host.free(p);
        ctx->host.free(ids);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    memset(p, 0, sizeof *p);
    p->skeleton = desc->skeleton;
    p->user_data = desc->user_data;
    p->layer_count = desc->layer_count;
    p->curve_count = desc->curve_count;
    p->curve_ids = ids;
    if (ids) memcpy(ids, desc->curve_name_ids, size_t(desc->curve_count) * sizeof *ids);
    for (Layer& layer : p->layers) {
        layer.mode = AGES_ANIM_LAYER_OVERRIDE;
        layer.weight = layer.start_weight = layer.target_weight = 1.0f;
        clear_player_slots(layer);
    }
    ctx->players[HandlePool::index(id)] = p;
    out->id = id;
    return AGES_OK;
}

static void free_player(ages_plugin_ctx* ctx, Player* p)
{
    ctx->host.free(p->curve_ids);
    ctx->host.free(p);
}

ages_result AGES_CALL player_destroy(ages_plugin_ctx* ctx, ages_anim_player player)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Player* p = find_player(ctx, player);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    ctx->players[HandlePool::index(player.id)] = nullptr;
    ctx->pool.free(player.id);
    free_player(ctx, p);
    return AGES_OK;
}

void destroy_players(ages_plugin_ctx* ctx)
{
    for (Player* p : ctx->players)
        if (p) free_player(ctx, p);
    ctx->players.clear();
    ctx->pool.clear();
}

uint32_t asset_uses(const ages_plugin_ctx* ctx, ages_asset_id id)
{
    uint32_t uses = 0;
    for (uint32_t n = 0; n < ctx->pool.size(); ++n) {
        const Player& p = *ctx->players[ctx->pool.index_at(n)];
        bool used = p.skeleton == id;
        for (uint32_t l = 0; l < p.layer_count && !used; ++l) {
            used = p.layers[l].mask == id;
            for (const Slot& s : p.layers[l].slots) used = used || s.clip == id;
        }
        uses += used;
    }
    return uses;
}

ages_result AGES_CALL player_set_layer(ages_plugin_ctx* ctx, ages_anim_player player, uint32_t layer,
                             const ages_anim_layer_desc* desc)
{
    if (!ctx || !desc || desc->size < sizeof *desc) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_ANIM_LAYER_DESC_VERSION) return AGES_ERR_VERSION;
    Player* p = find_player(ctx, player);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (layer >= p->layer_count || !(desc->weight >= 0.0f && desc->weight <= 1.0f) ||
        (desc->mode != AGES_ANIM_LAYER_OVERRIDE && desc->mode != AGES_ANIM_LAYER_ADDITIVE))
        return AGES_ERR_INVALID_ARG;
    if (desc->mask) {
        MaskView mask;
        SkeletonView skel;
        if (!ctx->registry.mask(desc->mask, &mask)) return AGES_ERR_NOT_FOUND;
        if (!ctx->registry.skeleton(p->skeleton, &skel) || mask.skeleton_hash != skel.content_hash)
            return AGES_ERR_INVALID_ARG;
    }
    Layer& l = p->layers[layer];
    l.mode = desc->mode;
    l.mask = desc->mask;
    l.weight = l.start_weight = l.target_weight = desc->weight;
    l.blend_time = l.blend_elapsed = 0.0f;
    return AGES_OK;
}

ages_result AGES_CALL apply_commands(ages_plugin_ctx* ctx, const ages_anim_play_cmd* plays, uint32_t play_count,
                           const ages_anim_param_cmd* params, uint32_t param_count, uint32_t* out_failed)
{
    if (out_failed) *out_failed = 0;
    if (!ctx || (play_count && !plays) || (param_count && !params)) return AGES_ERR_INVALID_ARG;
    uint32_t failed = 0;
    for (uint32_t i = 0; i < play_count; ++i)
        if (!play(ctx, plays[i])) ++failed;
    for (uint32_t i = 0; i < param_count; ++i)
        if (!set_param(ctx, params[i])) ++failed;
    if (failed) ctx->host.logf(AGES_LOG_WARN, "anim", "apply_commands: %u bad command(s) skipped", failed);
    if (out_failed) *out_failed = failed;
    return AGES_OK;
}

ages_result AGES_CALL player_get_slots(ages_plugin_ctx* ctx, ages_anim_player player, uint32_t layer, ages_anim_slot_state* out,
                             uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const Player* p = find_player(ctx, player);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (layer >= p->layer_count) return AGES_ERR_INVALID_ARG;
    *out_count = kSlots;
    for (uint32_t i = 0; i < kSlots && i < capacity; ++i) {
        const Slot& s = p->layers[layer].slots[i];
        out[i] = ages_anim_slot_state{s.clip, s.time, s.rate, s.weight, s.target_weight, s.flags, s.sync_group};
    }
    return capacity < kSlots ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

void AGES_CALL evaluate_range(ages_plugin_ctx* ctx, const ages_anim_frame* frame, uint32_t begin, uint32_t end,
                    uint32_t worker_index)
{
    if (!ctx || !frame || frame->size < sizeof *frame || frame->version != AGES_ANIM_FRAME_VERSION || !frame->players ||
        !frame->poses || !frame->pose_offsets || begin > end || end > frame->player_count)
        return;
    ScratchArena arena = ctx->scratch.for_worker(worker_index);
    const ages_host_api* h = ctx->host.api();
    if (h->profile_begin) h->profile_begin(h->user, "anim.evaluate_range");
    for (uint32_t i = begin; i < end; ++i) evaluate_player(ctx, *frame, i, arena);
    if (h->profile_end) h->profile_end(h->user);
}

}  // namespace anim
}  // namespace ages
