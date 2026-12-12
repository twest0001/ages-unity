// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One frame of one instance: weights (last node to first), players and sync, then
// poses (first node to last). A node's value is a pose, curves and a root-motion
// delta, blended alike. Nothing here allocates outside the worker's scratch.
#include <string.h>

#include "ages/animcore/math.hpp"
#include "ages/animcore/pose.hpp"
#include "ages/animcore/transform.hpp"
#include "ages/epic/pose_blend.hpp"
#include "ages/epic/skeletal_control.hpp"
#include "context.hpp"
#include "state_machine.hpp"

namespace ages {
namespace animgraph {
namespace {

constexpr float kRelevant = 0.00001f;
constexpr uint32_t kMaxSlotClips = 16;
constexpr uint32_t kMaxClipHits = 32;

struct Value {
    ages_transform* pose;  // null: not computed this frame
    float* curves;
    ages_transform root;
};

struct PlayerMove {
    float t0, t1;
    int32_t loops;
    uint32_t include_t0;
};

struct Eval {
    FrameUpdate& u;
    anim::SkeletonView skel;
    anim::ScratchArena& arena;
    float* weights;        // [node_count]
    float* fractions;      // [input_count]: each input's share in its node
    PlayerMove* moves;     // [node_count]
    Value* values;         // [node_count]
    float* clip_curves;    // [AGES_ANIM_MAX_CURVES]
    BoneWeight* mask;      // [bones]
    ages_quat* quats;      // [3 * bones]
    float* bone_alphas;    // [bones]
};

ages_transform identity_transform() { return anim::Transform().to_ages(); }

float param_or(const Instance& in, const ages_ag_node& n, int slot, float constant)
{
    return n.params[slot] >= 0 ? in.params[n.params[slot]] : constant;
}

// A constant rate of 0 means "not set".
float rate_of(const Instance& in, const ages_ag_node& n, int slot)
{
    const float constant = n.values[slot] != 0.0f ? n.values[slot] : 1.0f;
    return param_or(in, n, slot, constant);
}

bool new_value(Eval& e, Value* v)
{
    v->pose = e.arena.alloc<ages_transform>(e.skel.bone_count);
    v->curves = e.arena.alloc<float>(e.u.in.curve_count + 1);
    v->root = identity_transform();
    return v->pose && v->curves;
}

void set_reference(Eval& e, Value& v)
{
    memcpy(v.pose, e.skel.ref_local, size_t(e.skel.bone_count) * sizeof *v.pose);
    memset(v.curves, 0, size_t(e.u.in.curve_count) * sizeof *v.curves);
    v.root = identity_transform();
}

void copy_value(Eval& e, const Value& from, Value& to)
{
    memcpy(to.pose, from.pose, size_t(e.skel.bone_count) * sizeof *to.pose);
    memcpy(to.curves, from.curves, size_t(e.u.in.curve_count) * sizeof *to.curves);
    to.root = from.root;
}

// out = a toward b by `alpha`, or per bone by `bones` when given.
void lerp_value(Eval& e, Value& out, const Value& b, float alpha, const float* bones)
{
    anim::blend_poses(out.pose, b.pose, bones ? 1.0f : alpha, bones, e.skel.bone_count, out.pose);
    for (uint32_t i = 0; i < e.u.in.curve_count; ++i)
        out.curves[i] = anim::lerpf(out.curves[i], b.curves[i], alpha);
    anim::blend_poses(&out.root, &b.root, alpha, nullptr, 1, &out.root);
}

// Weighted blend of up to kMaxSlotClips + 1 values; weights are renormalized.
void blend_values(Eval& e, const Value* const* in, const float* weights, uint32_t count, Value& out)
{
    const ages_transform* poses[kMaxSlotClips + 1];
    const ages_transform* roots[kMaxSlotClips + 1];
    float normalized[kMaxSlotClips + 1];
    float total = 0.0f;
    for (uint32_t i = 0; i < count; ++i) total += weights[i];
    if (count == 0 || !(total > 0.0f)) {
        set_reference(e, out);
        return;
    }
    for (uint32_t i = 0; i < count; ++i) {
        poses[i] = in[i]->pose;
        roots[i] = &in[i]->root;
        normalized[i] = weights[i] / total;
    }
    blend_poses_together(poses, normalized, count, e.skel.bone_count, out.pose);
    ages_transform root;
    blend_poses_together(roots, normalized, count, 1, &root);
    out.root = root;
    for (uint32_t c = 0; c < e.u.in.curve_count; ++c) {
        float sum = 0.0f;
        for (uint32_t i = 0; i < count; ++i) sum += in[i]->curves[c] * normalized[i];
        out.curves[c] = sum;
    }
}

void sample_clip(Eval& e, const ClipSample& s, Value& out)
{
    anim::ClipView clip;
    if (!e.u.c.registry.clip(s.clip, &clip) || clip.track_count != e.skel.bone_count) {
        set_reference(e, out);
        return;
    }
    clip.sample(s.t1, (s.flags & kClipSampleLoop) != 0, out.pose, clip.curve_count ? e.clip_curves : nullptr);
    const Instance& in = e.u.in;
    for (uint32_t i = 0; i < in.curve_count; ++i) {
        out.curves[i] = 0.0f;
        for (uint32_t c = 0; c < clip.curve_count; ++c)
            if (clip.curve_name_ids[c] == in.curve_ids[i]) out.curves[i] = e.clip_curves[c];
    }
    out.root = clip.root_track ? clip.root_motion(s.t0, s.t1, s.loops).to_ages() : identity_transform();
}

void clip_events(Eval& e, const ClipSample& s, float weight)
{
    anim::ClipView clip;
    if (!e.u.advance || !e.u.c.registry.clip(s.clip, &clip) || !clip.event_count) return;
    anim::ClipEventHit hits[kMaxClipHits];
    const uint32_t n = clip.events_between(s.t0, s.t1, s.loops, (s.flags & kClipSampleIncludeT0) != 0, hits,
                                           kMaxClipHits);
    for (uint32_t i = 0; i < n && i < kMaxClipHits; ++i) {
        const ages_clip_event& event = clip.events[hits[i].event];
        e.u.events->push(s.clip, event.name_id, event.kind, hits[i].phase, hits[i].time, weight, 0);
    }
}

// Blends the clips of `clips` into `out` (a blend space or a slot, which also
// passes its source value).
void blend_clips(Eval& e, const ClipSample* clips, uint32_t count, const Value* source, float source_weight,
                 Value& out)
{
    Value temps[kMaxSlotClips];
    const Value* in[kMaxSlotClips + 1];
    float weights[kMaxSlotClips + 1];
    uint32_t n = 0;
    const uint64_t mark = e.arena.mark();
    if (source && source_weight > kRelevant) {
        in[n] = source;
        weights[n++] = source_weight;
    }
    for (uint32_t i = 0; i < count && i < kMaxSlotClips; ++i) {
        if (!(clips[i].weight > kRelevant) || !new_value(e, &temps[i])) continue;
        sample_clip(e, clips[i], temps[i]);
        in[n] = &temps[i];
        weights[n++] = clips[i].weight;
    }
    blend_values(e, in, weights, n, out);
    e.arena.rewind(mark);
}

bool is_control(int32_t kind)
{
    return kind == AGES_AG_NODE_BONE_MODIFY || kind == AGES_AG_NODE_TWO_BONE_IK || kind == AGES_AG_NODE_LOOK_AT;
}

float control_alpha(const Instance& in, const ages_ag_node& n)
{
    return anim::saturate(param_or(in, n, 0, n.values[0]));
}

// ---- pass 1: weights, from the output down ---------------------------------

void blend_list_fractions(Eval& e, uint32_t node, bool was_relevant)
{
    const ages_ag_node& n = e.u.g.view.nodes[node];
    Instance& in = e.u.in;
    NodeState& s = in.nodes[node];
    float* start = in.node_floats + e.u.g.node_floats_at[node];
    float* current = start + n.input_count;
    int32_t index = int32_t(param_or(in, n, 0, 0.0f));
    if (index < 0) index = 0;
    if (index >= int32_t(n.input_count)) index = int32_t(n.input_count) - 1;

    if (!was_relevant) {  // snap
        s.active_input = index;
        s.elapsed = s.duration = 0.0f;
        for (uint32_t k = 0; k < n.input_count; ++k) current[k] = int32_t(k) == index ? 1.0f : 0.0f;
    } else if (index != s.active_input) {
        s.active_input = index;
        s.elapsed = 0.0f;
        s.duration = e.u.g.view.floats[n.extra_first + uint32_t(index)];
        memcpy(start, current, size_t(n.input_count) * sizeof *start);
    }
    s.elapsed += e.u.dt;
    const float progress = s.duration > 0.0f ? anim::saturate(s.elapsed / s.duration) : 1.0f;
    const float alpha = anim::ease(int32_t(n.values[1]), progress);
    for (uint32_t k = 0; k < n.input_count; ++k) {
        const float target = int32_t(k) == s.active_input ? 1.0f : 0.0f;
        current[k] = progress >= 1.0f || !was_relevant ? target : anim::lerpf(start[k], target, alpha);
        e.fractions[n.first_input + k] = current[k];
    }
}

void update_weights(Eval& e)
{
    const GraphView& v = e.u.g.view;
    Instance& in = e.u.in;
    e.weights[v.node_count - 1] = 1.0f;
    for (uint32_t i = v.node_count; i-- > 0;) {
        const float w = e.weights[i];
        if (!(w > kRelevant)) continue;
        const ages_ag_node& n = v.nodes[i];
        const bool was = (in.nodes[i].flags & kNodeRelevant) != 0;
        float* f = e.fractions + n.first_input;
        for (uint32_t k = 0; k < n.input_count; ++k) f[k] = 1.0f;
        switch (n.kind) {
        case AGES_AG_NODE_BLEND: {
            const float scale = n.values[1] != 0.0f ? n.values[1] : 1.0f;
            const float alpha = anim::saturate(param_or(in, n, 0, n.values[0]) * scale + n.values[2]);
            f[0] = 1.0f - alpha;
            f[1] = alpha;
            break;
        }
        case AGES_AG_NODE_BLEND_MULTI: {
            float total = 0.0f;
            for (uint32_t k = 0; k < n.input_count; ++k) {
                const int32_t p = v.ints[n.extra_first + k];
                f[k] = p >= 0 ? anim::maxf(0.0f, in.params[p]) : 1.0f;
                total += f[k];
            }
            for (uint32_t k = 0; k < n.input_count; ++k)
                f[k] = total > kRelevant ? f[k] / total : (k == 0 ? 1.0f : 0.0f);
            break;
        }
        case AGES_AG_NODE_BLEND_LIST: blend_list_fractions(e, i, was); break;
        case AGES_AG_NODE_ADDITIVE: f[1] = anim::saturate(param_or(in, n, 0, n.values[0])); break;
        case AGES_AG_NODE_LAYERED:
            for (uint32_t k = 1; k < n.input_count; ++k) {
                const int32_t p = v.ints[n.extra_first + k - 1];
                f[k] = p >= 0 ? anim::saturate(in.params[p]) : 1.0f;
            }
            break;
        case AGES_AG_NODE_SLOT: {
            ClipSample clips[kMaxSlotClips];
            float source = 1.0f;
            montage_slot_clips(e.u.c.registry, in.montages, n.name_id, clips, kMaxSlotClips, &source);
            f[0] = anim::saturate(source);
            break;
        }
        case AGES_AG_NODE_STATE_MACHINE: {
            update_machine(e.u, i, n.extra_first, was);
            const ages_ag_machine& m = v.machines[n.extra_first];
            StateWeight states[kMaxStateWeights];
            const uint32_t count = machine_weights(in.machines[n.extra_first], states);
            for (uint32_t s = 0; s < count; ++s) {
                const int32_t out = v.states[m.first_state + states[s].state].output_node;
                if (out >= 0) e.weights[out] = anim::maxf(e.weights[out], w * states[s].weight);
            }
            break;
        }
        default: break;
        }
        for (uint32_t k = 0; k < n.input_count; ++k) {
            const int32_t input = v.inputs[n.first_input + k];
            e.weights[input] = anim::maxf(e.weights[input], w * f[k]);
        }
    }
}

// ---- pass 2: move the players ----------------------------------------------

void advance(float* time, float length, float delta, bool looping, int32_t* loops)
{
    *loops = 0;
    if (!(length > 0.0f)) {
        *time = 0.0f;
        return;
    }
    float t = *time + delta;
    if (looping) {
        float turns = __builtin_floorf(t / length);
        // A huge or non-finite step cannot be counted in loops; keep the count in range.
        if (!(turns > -1.0e6f)) turns = -1.0e6f;
        if (!(turns < 1.0e6f)) turns = 1.0e6f;
        t -= turns * length;
        *loops = int32_t(turns);
    }
    *time = anim::clampf(t, 0.0f, length);
}

bool clip_loops(const ages_ag_node& n, const anim::ClipView& clip)
{
    return (n.flags & AGES_AG_FLAG_LOOP) != 0 || clip.looping();
}

void update_players(Eval& e, SyncPlayer* sync, uint32_t* sync_count)
{
    const GraphView& v = e.u.g.view;
    Instance& in = e.u.in;
    *sync_count = 0;
    for (uint32_t i = 0; i < v.node_count; ++i) {
        const ages_ag_node& n = v.nodes[i];
        if (n.kind != AGES_AG_NODE_CLIP && n.kind != AGES_AG_NODE_BLEND_SPACE) continue;
        if (!(e.weights[i] > kRelevant)) continue;
        NodeState& s = in.nodes[i];
        PlayerMove& move = e.moves[i];
        const bool is_clip = n.kind == AGES_AG_NODE_CLIP;
        const bool explicit_time = (n.flags & AGES_AG_FLAG_EXPLICIT_TIME) != 0;
        const bool restart = !(s.flags & kNodeStarted) ||
                             ((n.flags & AGES_AG_FLAG_RESET_ON_RELEVANT) && !(s.flags & kNodeRelevant));
        if (restart) {
            s.time = is_clip ? n.values[1] : 0.0f;
            s.flags |= kNodeStarted;
            if (!is_clip) memset(&in.spaces[e.u.g.node_space[i]], 0, sizeof(BlendSpaceState));
        }

        anim::ClipView clip;
        float length = 1.0f;  // blend spaces play in normalized time
        float rate = rate_of(in, n, is_clip ? 0 : 2);
        bool looping = (n.flags & AGES_AG_FLAG_LOOP) != 0;
        ages_asset_id marker_clip = e.u.g.node_assets[i];
        if (is_clip) {
            if (!e.u.c.registry.clip(e.u.g.node_assets[i], &clip)) continue;
            length = clip.duration;
            looping = clip_loops(n, clip);
            s.time = anim::clampf(s.time, 0.0f, length);
        } else {
            BlendSpaceState& space = in.spaces[e.u.g.node_space[i]];
            s.duration = blend_space_update(e.u.c.registry, e.u.g.node_assets[i], param_or(in, n, 0, n.values[0]),
                                            param_or(in, n, 1, n.values[1]), e.u.dt, &space);
            rate = s.duration > 0.0f ? rate / s.duration : 0.0f;
            marker_clip = 0;
            ClipSample clips[kMaxBlendSpaceActive];
            const uint32_t count = blend_space_clips(e.u.c.registry, e.u.g.node_assets[i], space, s.time, s.time, 0,
                                                     clips, kMaxBlendSpaceActive);
            float heaviest = 0.0f;
            for (uint32_t k = 0; k < count && k < kMaxBlendSpaceActive; ++k)
                if (clips[k].weight > heaviest) {
                    heaviest = clips[k].weight;
                    marker_clip = clips[k].clip;
                }
        }

        move.t0 = s.time;
        move.t1 = s.time;
        move.loops = 0;
        move.include_t0 = restart ? 1 : 0;
        if (explicit_time) {
            s.time = anim::clampf(param_or(in, n, is_clip ? 1 : 3, n.values[1]), 0.0f, length);
            move.t1 = s.time;
        } else if (e.u.advance && n.name_id && length > 0.0f) {
            SyncPlayer& p = sync[(*sync_count)++];
            memset(&p, 0, sizeof p);
            p.group = n.name_id;
            p.role = n.sync_role;
            p.weight = e.weights[i];
            p.length = length;
            p.rate = rate;
            p.time = s.time;
            p.looping = looping ? 1 : 0;
            p.key = i;
            p.marker_clip = marker_clip;
            p.time0 = p.time1 = s.time;
        } else if (e.u.advance) {
            advance(&s.time, length, rate * e.u.dt, looping, &move.loops);
            move.t1 = s.time;
        }
    }
    if (*sync_count) sync_tick(e.u.c.registry, sync, *sync_count, in.sync, e.u.dt);
    for (uint32_t k = 0; k < *sync_count; ++k) {
        const SyncPlayer& p = sync[k];
        in.nodes[p.key].time = p.time1;
        e.moves[p.key].t0 = p.time0;
        e.moves[p.key].t1 = p.time1;
        e.moves[p.key].loops = p.loops;
    }
}

// ---- pass 3: poses, from the leaves up -------------------------------------

// The value of a node's k-th input if it takes part, else null.
const Value* input_value(const Eval& e, const ages_ag_node& n, uint32_t k)
{
    if (!(e.fractions[n.first_input + k] > kRelevant)) return nullptr;
    const Value& v = e.values[e.u.g.view.inputs[n.first_input + k]];
    return v.pose ? &v : nullptr;
}

void eval_clip(Eval& e, uint32_t i, Value& out)
{
    const PlayerMove& move = e.moves[i];
    anim::ClipView clip;
    if (!e.u.c.registry.clip(e.u.g.node_assets[i], &clip)) {
        set_reference(e, out);
        return;
    }
    ClipSample s = {};
    s.clip = e.u.g.node_assets[i];
    s.t0 = move.t0;
    s.t1 = move.t1;
    s.loops = move.loops;
    s.weight = 1.0f;
    s.flags = (clip_loops(e.u.g.view.nodes[i], clip) ? kClipSampleLoop : 0) |
              (move.include_t0 ? kClipSampleIncludeT0 : 0);
    sample_clip(e, s, out);
    clip_events(e, s, e.weights[i]);
}

void eval_blend_space(Eval& e, uint32_t i, Value& out)
{
    const ages_ag_node& n = e.u.g.view.nodes[i];
    const PlayerMove& move = e.moves[i];
    ClipSample clips[kMaxBlendSpaceActive];
    uint32_t count = blend_space_clips(e.u.c.registry, e.u.g.node_assets[i], e.u.in.spaces[e.u.g.node_space[i]],
                                       move.t0, move.t1, move.loops, clips, kMaxBlendSpaceActive);
    if (count > kMaxBlendSpaceActive) count = kMaxBlendSpaceActive;
    uint32_t heaviest = 0;
    for (uint32_t k = 0; k < count; ++k) {
        if (n.flags & AGES_AG_FLAG_LOOP) clips[k].flags |= kClipSampleLoop;
        if (move.include_t0) clips[k].flags |= kClipSampleIncludeT0;
        if (clips[k].weight > clips[heaviest].weight) heaviest = k;
    }
    blend_clips(e, clips, count, nullptr, 0.0f, out);
    if (count) clip_events(e, clips[heaviest], e.weights[i]);
}

void eval_state_machine(Eval& e, const ages_ag_node& n, Value& out)
{
    const GraphView& v = e.u.g.view;
    const ages_ag_machine& machine = v.machines[n.extra_first];
    const MachineState& m = e.u.in.machines[n.extra_first];
    auto state_value = [&](uint32_t state) -> const Value* {
        const int32_t node = v.states[machine.first_state + state].output_node;
        return node >= 0 && e.values[node].pose ? &e.values[node] : nullptr;
    };
    bool started = false;
    const Value* first = state_value(m.count ? m.running[0].from : m.active);
    if (first) {
        copy_value(e, *first, out);
        started = true;
    }
    for (uint32_t k = 0; k < m.count; ++k) {
        const Value* to = state_value(m.running[k].to);
        if (!to) continue;  // no weight yet
        if (!started) {
            copy_value(e, *to, out);
            started = true;
            continue;
        }
        const float alpha = transition_alpha(m.running[k]);
        const float* bones = nullptr;
        if (m.running[k].profile) {
            blend_profile_alphas(e.u.c.registry, m.running[k].profile, alpha, e.skel.bone_count, e.bone_alphas);
            bones = e.bone_alphas;
        }
        lerp_value(e, out, *to, alpha, bones);
    }
    if (!started) set_reference(e, out);
}

void eval_layered(Eval& e, uint32_t i, Value& out)
{
    const GraphView& v = e.u.g.view;
    const ages_ag_node& n = v.nodes[i];
    const Value* base = input_value(e, n, 0);
    if (!base) {
        set_reference(e, out);
        return;
    }
    copy_value(e, *base, out);
    const ages_transform* layers[AGES_ANIMGRAPH_MAX_NODE_INPUTS];
    float layer_weights[AGES_ANIMGRAPH_MAX_NODE_INPUTS];
    const uint32_t count = n.input_count - 1;
    for (uint32_t k = 0; k < count; ++k) {
        const Value* layer = input_value(e, n, k + 1);
        layers[k] = layer ? layer->pose : base->pose;
        layer_weights[k] = layer ? e.fractions[n.first_input + k + 1] : 0.0f;
        if (layer)
            for (uint32_t c = 0; c < e.u.in.curve_count; ++c)
                out.curves[c] = anim::lerpf(out.curves[c], layer->curves[c], layer_weights[k]);
    }
    create_mask_weights(e.skel.parents, e.skel.bone_count, v.bone_filters, v.bone_filter_count, i, e.mask);
    scale_mask_weights(e.mask, layer_weights, count, e.skel.bone_count, e.mask);
    blend_per_bone(e.skel.parents, e.skel.bone_count, out.pose, layers, e.mask,
                   (n.flags & AGES_AG_FLAG_MESH_SPACE) != 0, e.quats, out.pose);
}

// Parameters 1..3 (or the constants) are a vector: a translation or a target.
void apply_control(Eval& e, const ages_ag_node& n, Value& out)
{
    const GraphView& v = e.u.g.view;
    const Instance& in = e.u.in;
    const int32_t bone = v.ints[n.extra_first];
    if (bone < 0 || uint32_t(bone) >= e.skel.bone_count) return;
    const ages_vec3 vector = {param_or(in, n, 1, n.values[1]), param_or(in, n, 2, n.values[2]),
                              param_or(in, n, 3, n.values[3])};
    const float alpha = control_alpha(in, n);
    const float* f = v.floats + n.extra_first;
    if (n.kind == AGES_AG_NODE_BONE_MODIFY)  // a local translation offset
        out.pose[bone].pos = dmath::add(out.pose[bone].pos, dmath::scale(vector, alpha));
    else if (n.kind == AGES_AG_NODE_TWO_BONE_IK)
        two_bone_ik(e.skel.parents, out.pose, bone, vector, ages_vec3{f[0], f[1], f[2]}, alpha);
    else
        look_at(e.skel.parents, out.pose, bone, vector, ages_vec3{f[0], f[1], f[2]}, f[3], alpha);
}

void eval_node(Eval& e, const ages_animgraph_frame& frame, uint64_t item, uint32_t i)
{
    const GraphView& v = e.u.g.view;
    const ages_ag_node& n = v.nodes[i];
    Value& out = e.values[i];

    // Nodes that change nothing share their input's buffers.
    const bool pass = n.kind == AGES_AG_NODE_OUTPUT || (is_control(n.kind) && !(control_alpha(e.u.in, n) > 0.0f)) ||
                      (n.kind == AGES_AG_NODE_SLOT && !montage_slot_active(e.u.c.registry, e.u.in.montages, n.name_id));
    if (pass) {
        if (const Value* in = input_value(e, n, 0)) {
            out = *in;
            return;
        }
    }
    if (!new_value(e, &out)) {
        out.pose = nullptr;
        return;
    }

    switch (n.kind) {
    case AGES_AG_NODE_CLIP: eval_clip(e, i, out); break;
    case AGES_AG_NODE_BLEND_SPACE: eval_blend_space(e, i, out); break;
    case AGES_AG_NODE_EXTERNAL_POSE: {
        set_reference(e, out);
        uint32_t input = 0;
        while (input < e.u.g.external_count && e.u.g.external_nodes[input] != i) ++input;
        if (input < e.u.g.external_count && frame.external_poses && frame.external_offsets) {
            memcpy(out.pose,
                   frame.external_poses + frame.external_offsets[item] + size_t(input) * e.skel.bone_count,
                   size_t(e.skel.bone_count) * sizeof *out.pose);
            if (frame.external_root_motion)
                out.root = frame.external_root_motion[item * AGES_ANIMGRAPH_MAX_EXTERNAL_INPUTS + input];
        }
        break;
    }
    case AGES_AG_NODE_BLEND:
    case AGES_AG_NODE_BLEND_MULTI:
    case AGES_AG_NODE_BLEND_LIST: {
        const Value* in[AGES_ANIMGRAPH_MAX_NODE_INPUTS];
        float weights[AGES_ANIMGRAPH_MAX_NODE_INPUTS];
        uint32_t count = 0;
        for (uint32_t k = 0; k < n.input_count; ++k)
            if (const Value* value = input_value(e, n, k)) {
                in[count] = value;
                weights[count++] = e.fractions[n.first_input + k];
            }
        static_assert(AGES_ANIMGRAPH_MAX_NODE_INPUTS <= kMaxSlotClips + 1, "blend_values");
        blend_values(e, in, weights, count, out);
        break;
    }
    case AGES_AG_NODE_ADDITIVE: {
        const Value* base = input_value(e, n, 0);
        const Value* add = input_value(e, n, 1);
        if (base)
            copy_value(e, *base, out);
        else
            set_reference(e, out);
        if (add) {
            const float alpha = e.fractions[n.first_input + 1];
            accumulate_additive(e.skel.parents, e.skel.bone_count, out.pose, add->pose, alpha,
                                (n.flags & AGES_AG_FLAG_MESH_SPACE) != 0);
            for (uint32_t c = 0; c < e.u.in.curve_count; ++c) out.curves[c] += add->curves[c] * alpha;
        }
        break;
    }
    case AGES_AG_NODE_MAKE_ADDITIVE: {
        const Value* pose = input_value(e, n, 0);
        const Value* base = input_value(e, n, 1);
        set_reference(e, out);
        if (pose && base) {
            anim::make_additive(pose->pose, base->pose, e.skel.bone_count, out.pose);
            for (uint32_t c = 0; c < e.u.in.curve_count; ++c) out.curves[c] = pose->curves[c] - base->curves[c];
        } else {
            anim::pose_set_identity(out.pose, e.skel.bone_count);
        }
        break;
    }
    case AGES_AG_NODE_LAYERED: eval_layered(e, i, out); break;
    case AGES_AG_NODE_STATE_MACHINE: eval_state_machine(e, n, out); break;
    case AGES_AG_NODE_SLOT: {
        ClipSample clips[kMaxSlotClips];
        float source = 1.0f;
        uint32_t count = montage_slot_clips(e.u.c.registry, e.u.in.montages, n.name_id, clips, kMaxSlotClips,
                                            &source);
        if (count > kMaxSlotClips) count = kMaxSlotClips;
        blend_clips(e, clips, count, input_value(e, n, 0), source, out);
        for (uint32_t k = 0; k < count; ++k) clip_events(e, clips[k], e.weights[i] * clips[k].weight);
        break;
    }
    case AGES_AG_NODE_BONE_MODIFY:
    case AGES_AG_NODE_TWO_BONE_IK:
    case AGES_AG_NODE_LOOK_AT: {
        const Value* in = input_value(e, n, 0);
        if (in)
            copy_value(e, *in, out);
        else
            set_reference(e, out);
        apply_control(e, n, out);
        break;
    }
    default: set_reference(e, out); break;  // REF_POSE
    }
}

void write_outputs(Eval& e, const ages_animgraph_frame& frame, uint64_t item, Value& result)
{
    Instance& in = e.u.in;
    const uint32_t bones = e.skel.bone_count;

    ClipSample clips[kMaxSlotClips];
    uint32_t count = 0;
    const float montage_weight =
        montage_root_clips(e.u.c.registry, in.montages, clips, kMaxSlotClips, &count);
    ages_transform root = result.root;
    if (montage_weight > kRelevant && count) {
        Value montage;
        const uint64_t mark = e.arena.mark();
        if (new_value(e, &montage)) {
            blend_clips(e, clips, count, nullptr, 0.0f, montage);
            anim::blend_poses(&root, &montage.root, anim::saturate(montage_weight), nullptr, 1, &root);
        }
        e.arena.rewind(mark);
    }

    ages_transform* out = frame.poses + frame.pose_offsets[item];
    if (frame.flags & AGES_ANIMGRAPH_FRAME_OUT_MODEL)
        anim::local_to_model(e.skel.parents, bones, result.pose, out);
    else
        memcpy(out, result.pose, size_t(bones) * sizeof *out);
    if (frame.root_motion) frame.root_motion[item] = root;
    if (frame.curves && frame.curve_offsets)
        memcpy(frame.curves + frame.curve_offsets[item], result.curves, size_t(in.curve_count) * sizeof(float));
}

void evaluate_instance(Context& c, const ages_animgraph_frame& frame, uint64_t item, uint32_t worker)
{
    if (frame.event_counts) frame.event_counts[item] = 0;
    if (frame.inertialize) memset(&frame.inertialize[item], 0, sizeof frame.inertialize[item]);
    Instance* in = find_instance(c, frame.instances[item].id);
    if (!in) return;
    const GraphRuntime* g = graph_runtime(c, in->graph);
    anim::SkeletonView skel;
    if (!g || !c.registry.skeleton(g->skeleton, &skel)) return;

    const bool want_events = !(frame.flags & AGES_ANIMGRAPH_FRAME_NO_EVENTS) && frame.events;
    EventSink events = {want_events ? frame.events + item * frame.max_events_per_instance : nullptr,
                        want_events ? frame.max_events_per_instance : 0, 0, in->user_data};
    const bool advance_time = !(frame.flags & AGES_ANIMGRAPH_FRAME_NO_ADVANCE) && frame.dt > 0.0f &&
                              anim::finitef(frame.dt);

    const GraphView& v = g->view;
    anim::ScratchArena arena = c.scratch.for_worker(worker);
    uint8_t* marks = arena.alloc<uint8_t>(v.node_count);
    FrameUpdate update = {c, *g, *in, advance_time ? frame.dt : 0.0f, advance_time, marks, &events,
                          frame.inertialize ? &frame.inertialize[item] : nullptr, {}};
    Eval e = {update, skel, arena,
              arena.alloc<float>(v.node_count),
              arena.alloc<float>(v.input_count + 1),
              arena.alloc<PlayerMove>(v.node_count),
              arena.alloc<Value>(v.node_count),
              arena.alloc<float>(AGES_ANIM_MAX_CURVES),
              arena.alloc<BoneWeight>(skel.bone_count),
              arena.alloc<ages_quat>(3 * uint64_t(skel.bone_count)),
              arena.alloc<float>(skel.bone_count)};
    SyncPlayer* sync = arena.alloc<SyncPlayer>(v.node_count);
    if (!marks || !e.weights || !e.fractions || !e.moves || !e.values || !e.clip_curves || !e.mask || !e.quats ||
        !e.bone_alphas || !sync)
        return;
    memset(e.weights, 0, size_t(v.node_count) * sizeof *e.weights);
    memset(e.fractions, 0, size_t(v.input_count + 1) * sizeof *e.fractions);
    memset(e.values, 0, size_t(v.node_count) * sizeof *e.values);

    // Montages first: slot weights and SLOT_ACTIVE rules see this frame's state.
    if (advance_time) montage_advance(c.registry, &in->montages, frame.dt, &events);
    update_weights(e);
    uint32_t sync_count = 0;
    update_players(e, sync, &sync_count);
    for (uint32_t i = 0; i < v.node_count; ++i)
        if (e.weights[i] > kRelevant) eval_node(e, frame, item, i);

    for (uint32_t i = 0; i < v.node_count; ++i) {
        NodeState& s = in->nodes[i];
        const bool relevant = e.weights[i] > kRelevant;
        s.weight = relevant ? e.weights[i] : 0.0f;
        s.flags = relevant ? s.flags | kNodeRelevant : s.flags & ~kNodeRelevant;
    }
    for (uint32_t p = 0; p < v.param_count; ++p)
        if (update.consumed[p]) in->params[p] = 0.0f;

    Value& result = e.values[v.node_count - 1];
    if (result.pose) write_outputs(e, frame, item, result);
    if (result.pose && advance_time && in->curve_count)
        memcpy(in->curves, result.curves, size_t(in->curve_count) * sizeof(float));
    if (frame.event_counts) {
        const uint32_t limit = frame.max_events_per_instance + 1;
        frame.event_counts[item] = want_events ? (events.count < limit ? events.count : limit) : 0;
    }
}

}  // namespace

bool reserve_scratch(Context& c, const GraphRuntime& g, uint32_t curve_count)
{
    const uint64_t bones = g.view.bone_count;
    const uint64_t value = bones * sizeof(ages_transform) + (uint64_t(curve_count) + 1) * sizeof(float) + 64;
    // Every node's value, the temporaries of one blend and one root-motion
    // montage value, then the per-node and per-bone arrays.
    const uint64_t total = uint64_t(g.view.node_count) * (value + 256) + (kMaxSlotClips + 2) * value +
                           bones * 80 + uint64_t(g.view.input_count) * sizeof(float) +
                           AGES_ANIM_MAX_CURVES * sizeof(float) + 4096;
    return c.scratch.reserve_bytes(total);
}

void evaluate_range(Context& c, const ages_animgraph_frame* frame, uint32_t begin, uint32_t end,
                    uint32_t worker_index)
{
    if (!frame || frame->size < sizeof *frame || frame->version != AGES_ANIMGRAPH_FRAME_VERSION ||
        !frame->instances || !frame->poses || !frame->pose_offsets)
        return;
    for (uint64_t i = begin; i < end && i < frame->instance_count; ++i)
        evaluate_instance(c, *frame, i, worker_index);
}

}  // namespace animgraph
}  // namespace ages
