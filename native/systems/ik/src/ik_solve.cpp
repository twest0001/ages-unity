// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The per-character frame: foot placement, full-body, limb goals, hand grips, aims.
// Poses are MODEL space ages_transforms; bones are in parent-before-child order.
// The two-bone and soft IK maths are the 5.9 ports in native/epic/anim/two_bone_ik.hpp
// and systems/ik/epic/soft_ik.hpp; the rest is AGES code.
#include <initializer_list>
#include <math.h>

#include "epic/anim/two_bone_ik.hpp"
#include "epic/soft_ik.hpp"
#include "src/ik_internal.hpp"

namespace ages {
namespace ik {

using namespace anim;

namespace {

constexpr uint32_t kMaxBones = AGES_IKX_MAX_BONES;

struct Ctx {
    const Space& space;
    Character& c;
    ages_transform* pose;
    float dt;
    uint32_t n() const { return c.desc.bone_count; }
    const int32_t* parents() const { return c.parents.data(); }
};

bool finite3(ages_vec3 v) { return finitef(v.x) && finitef(v.y) && finitef(v.z); }
bool finite4(ages_quat q) { return finitef(q.x) && finitef(q.y) && finitef(q.z) && finitef(q.w); }
ages_quat qnorm(ages_quat q) { return quat_normalize(q); }

ages_vec3 unit_perpendicular(ages_vec3 v)
{
    const ages_vec3 pick = absf(v.x) < 0.7f ? ages_vec3{1, 0, 0} : ages_vec3{0, 1, 0};
    return dmath::normalize(dmath::cross(v, pick), ages_vec3{0, 0, 1});
}

// Rotation whose columns are f, n (made orthogonal to f) and f x n.
ages_quat frame_rotation(ages_vec3 f, ages_vec3 n)
{
    f = dmath::normalize(f, ages_vec3{1, 0, 0});
    n = dmath::normalize(n - f * dmath::dot(n, f), unit_perpendicular(f));
    const ages_vec3 z = dmath::cross(f, n);
    const float m00 = f.x, m10 = f.y, m20 = f.z;
    const float m01 = n.x, m11 = n.y, m21 = n.z;
    const float m02 = z.x, m12 = z.y, m22 = z.z;
    ages_quat q;
    const float trace = m00 + m11 + m22;
    if (trace > 0.0f) {
        const float s = 2.0f * dmath::sqrt(trace + 1.0f);
        q = {(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25f * s};
    } else if (m00 > m11 && m00 > m22) {
        const float s = 2.0f * dmath::sqrt(1.0f + m00 - m11 - m22);
        q = {0.25f * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s};
    } else if (m11 > m22) {
        const float s = 2.0f * dmath::sqrt(1.0f + m11 - m00 - m22);
        q = {(m01 + m10) / s, 0.25f * s, (m12 + m21) / s, (m02 - m20) / s};
    } else {
        const float s = 2.0f * dmath::sqrt(1.0f + m22 - m00 - m11);
        q = {(m02 + m20) / s, (m12 + m21) / s, 0.25f * s, (m10 - m01) / s};
    }
    return qnorm(q);
}

// Moves `bone` to the given MODEL transform and carries everything below it along rigidly.
void move_subtree(Ctx& x, int32_t bone, ages_vec3 new_pos, ages_quat new_rot)
{
    ages_transform* pose = x.pose;
    const ages_vec3 old_pos = pose[bone].pos;
    const ages_quat dq = qnorm(new_rot * quat_inverse(pose[bone].rot));
    uint8_t inside[kMaxBones];
    for (int32_t i = 0; i <= bone; ++i) inside[i] = 0;
    inside[bone] = 1;
    const int32_t* parents = x.parents();
    for (uint32_t d = uint32_t(bone) + 1; d < x.n(); ++d) {
        const int32_t p = parents[d];
        inside[d] = p >= 0 && inside[p];
        if (!inside[d]) continue;
        pose[d].pos = new_pos + dq * (pose[d].pos - old_pos);
        pose[d].rot = qnorm(dq * pose[d].rot);
    }
    pose[bone].pos = new_pos;
    pose[bone].rot = qnorm(new_rot);
}

// Rotates `bone` and its subtree by `dq` (a MODEL space rotation) about the bone's own position.
void rotate_subtree(Ctx& x, int32_t bone, ages_quat dq) { move_subtree(x, bone, x.pose[bone].pos, qnorm(dq * x.pose[bone].rot)); }
void translate_subtree(Ctx& x, int32_t bone, ages_vec3 delta) { move_subtree(x, bone, x.pose[bone].pos + delta, x.pose[bone].rot); }

float smooth_toward(float current, float target, float halflife, float dt)
{
    if (halflife <= 0.0f || dt <= 0.0f) return target;
    return current + (target - current) * (1.0f - det_exp(-0.6931472f * dt / halflife));
}

ages_quat scaled_rotation(ages_quat q, float t) { return quat_nlerp(quat_identity(), q, saturate(t)); }

void write_result(ages_ikx_result* results, int32_t index, float error, float stretch, float aux, bool out_of_reach)
{
    if (!results || index < 0) return;
    results[index].error = error;
    results[index].stretch = stretch;
    results[index].aux = aux;
    results[index].flags = out_of_reach ? 1u : 0u;
}

// ---- limb ----------------------------------------------------------------------

struct LimbRequest {
    ages_vec3 target = {};
    float weight = 1.0f;
    bool has_pole = false;
    ages_vec3 pole = {};
    float soft = 0.0f;
    bool stretch = false;
    float max_stretch = 1.0f, stretch_start = 1.0f;
};

struct LimbResult {
    float ratio = 0.0f;
    float stretch = 1.0f;
    bool out_of_reach = false;
};

LimbResult solve_limb(Ctx& x, uint32_t limb, const LimbRequest& req)
{
    LimbResult result;
    const ages_ikx_limb_desc& d = x.c.desc.limbs[limb];
    ages_transform* pose = x.pose;
    Transform root = Transform::from(pose[d.root]);
    Transform mid = Transform::from(pose[d.mid]);
    Transform end = Transform::from(pose[d.end]);
    // The limb's lengths come from the reference pose, not from the pose handed in: an animation that only keys rotations
    // leaves the stretched bone positions of the last frame in place, and measuring those would stretch again every frame.
    const float upper = x.c.upper[limb];
    const float lower = x.c.lower[limb];
    const float total = upper + lower;
    if (upper < 1e-6f || lower < 1e-6f) return result;

    ages_vec3 effector = dmath::lerp(end.t, req.target, saturate(req.weight));
    if (req.soft > 0.0f && req.soft < 1.0f) soften_effector_position(root.t, total, req.soft, 1.0f, &effector);
    const float distance = dmath::length(effector - root.t);
    result.ratio = distance / total;

    ages_vec3 pole;
    if (req.has_pole) {
        pole = req.pole;
    } else {
        // Keep the animated bend side; a straight animated limb falls back to the bend hint.
        const ages_vec3 dir = dmath::normalize(effector - root.t, x.space.forward());
        const ages_vec3 off = (mid.t - root.t) - dir * dmath::dot(mid.t - root.t, dir);
        if (dmath::length(off) > x.space.cm(1.0f)) pole = mid.t;
        else pole = root.t + dir * (total * 0.5f) + x.c.hint[limb] * total;
    }

    const bool stretching = req.stretch && req.max_stretch > 1.0f;
    const ages_quat end_rot = end.q;
    anim::ik::solve_two_bone(x.space, &root, &mid, &end, pole, effector, upper, lower, stretching, req.stretch_start,
                             req.max_stretch);
    move_subtree(x, d.root, root.t, root.q);
    move_subtree(x, d.mid, mid.t, mid.q);
    move_subtree(x, d.end, end.t, end_rot);
    result.stretch = dmath::length(pose[d.mid].pos - pose[d.root].pos) / upper;
    result.out_of_reach = distance > total * (stretching ? req.max_stretch : 1.0f) + 1e-5f;
    return result;
}

// ---- foot placement ------------------------------------------------------------

void solve_feet(Ctx& x, const ages_ikx_goal* goals, uint32_t count, ages_ikx_result* results)
{
    Character& c = x.c;
    const ages_ikx_params& p = c.params;
    const Space& sp = x.space;
    const uint32_t foot_count = c.desc.foot_count;
    if (foot_count == 0) return;
    const ages_vec3 up = sp.up();

    int32_t goal_of[AGES_IKX_MAX_FEET];
    for (uint32_t f = 0; f < foot_count; ++f) goal_of[f] = -1;
    for (uint32_t g = 0; g < count; ++g)
        if (goals[g].kind == AGES_IKX_GOAL_FOOT && goals[g].index < foot_count) goal_of[goals[g].index] = int32_t(g);

    float offset[AGES_IKX_MAX_FEET];
    float plant[AGES_IKX_MAX_FEET];
    float weight[AGES_IKX_MAX_FEET];
    ages_vec3 normal[AGES_IKX_MAX_FEET];
    ages_vec3 anim_ankle[AGES_IKX_MAX_FEET];
    ages_vec3 ground_point[AGES_IKX_MAX_FEET];
    bool active[AGES_IKX_MAX_FEET];
    const bool first = c.state.valid == 0;

    for (uint32_t f = 0; f < foot_count; ++f) {
        offset[f] = 0.0f;
        plant[f] = 0.0f;
        weight[f] = 0.0f;
        normal[f] = up;
        ground_point[f] = {};
        active[f] = false;
        const ages_ikx_limb_desc& limb = c.desc.limbs[c.desc.feet[f].limb];
        anim_ankle[f] = x.pose[limb.end].pos;
        const int32_t gi = goal_of[f];
        const bool usable = gi >= 0 && (goals[gi].flags & AGES_IKX_GF_GROUND) && finite3(goals[gi].position) &&
                            finite3(goals[gi].axis) && finitef(goals[gi].weight);
        if (!usable) {
            c.state.foot_offset[f] = smooth_toward(c.state.foot_offset[f], 0.0f, p.foot_halflife, x.dt);
            continue;
        }
        const ages_ikx_goal& g = goals[gi];
        active[f] = true;
        weight[f] = saturate(g.weight);
        ground_point[f] = g.position;
        normal[f] = dmath::normalize(g.axis, up);
        if (dmath::dot(normal[f], up) < 0.05f) normal[f] = up;  // a wall or ceiling is not ground
        const float ground = sp.vertical(g.position);
        const float sole = sp.vertical(anim_ankle[f]) - c.ankle_height[f];
        const float span = maxf(p.lift_height - p.plant_height, 1e-5f);
        const float t = saturate((sole - p.plant_height) / span);
        plant[f] = 1.0f - t * t * (3.0f - 2.0f * t);
        float o = ground * plant[f];
        const float clearance = ground - sole;  // a lifted foot never ends below the ground
        if (clearance > o) o = clearance;
        offset[f] = o * weight[f];
        c.state.foot_offset[f] = first ? offset[f] : smooth_toward(c.state.foot_offset[f], offset[f], p.foot_halflife, x.dt);
    }

    // The pelvis follows the lowest planted foot, so no stance leg has to stretch.
    float pelvis_target = 0.0f;
    bool any = false;
    for (uint32_t f = 0; f < foot_count; ++f) {
        if (!active[f] || plant[f] < 0.5f) continue;
        if (!any || offset[f] < pelvis_target) pelvis_target = offset[f];
        any = true;
    }
    pelvis_target = clampf(pelvis_target, -p.max_pelvis_drop, p.max_pelvis_raise);
    c.state.pelvis_offset = first ? pelvis_target : smooth_toward(c.state.pelvis_offset, pelvis_target, p.pelvis_halflife, x.dt);
    if (c.desc.pelvis_bone >= 0 && absf(c.state.pelvis_offset) > 1e-7f)
        translate_subtree(x, c.desc.pelvis_bone, up * c.state.pelvis_offset);

    for (uint32_t f = 0; f < foot_count; ++f) {
        const ages_ikx_foot_desc& fd = c.desc.feet[f];
        const ages_ikx_limb_desc& limb = c.desc.limbs[fd.limb];
        if (!active[f] && absf(c.state.foot_offset[f]) < 1e-7f && absf(c.state.pelvis_offset) < 1e-7f) continue;
        LimbRequest req;
        req.target = anim_ankle[f] + up * c.state.foot_offset[f];
        req.stretch = true;
        req.max_stretch = 1.04f;
        req.stretch_start = 0.97f;
        req.soft = 0.97f;
        const ages_quat anim_rot = x.pose[limb.end].rot;
        const LimbResult lr = solve_limb(x, uint32_t(fd.limb), req);
        ages_quat rot = anim_rot;
        if (active[f]) {
            // Tilt the sole toward the ground normal, less the higher the foot is.
            ages_quat tilt = quat_from_to(up, normal[f]);
            const float angle = quat_angle_between(quat_identity(), tilt);
            if (angle > p.max_foot_tilt && angle > 1e-6f) tilt = scaled_rotation(tilt, p.max_foot_tilt / angle);
            tilt = scaled_rotation(tilt, plant[f] * weight[f]);
            rot = qnorm(tilt * anim_rot);
        }
        move_subtree(x, limb.end, x.pose[limb.end].pos, rot);
        const int32_t gi = goal_of[f];
        if (gi >= 0) {
            const float sole = sp.vertical(x.pose[limb.end].pos) - c.ankle_height[f];
            write_result(results, gi, active[f] ? absf(sole - sp.vertical(ground_point[f])) * plant[f] : 0.0f,
                         lr.stretch, c.state.pelvis_offset, lr.out_of_reach);
        }
    }
}

// ---- full body (position based) --------------------------------------------------

struct Edge { int32_t a, b; float length; };

void solve_fbik(Ctx& x, const ages_ikx_goal* goals, uint32_t count, ages_ikx_result* results)
{
    Character& c = x.c;
    const uint32_t K = c.desc.fbik_bone_count;
    if (K == 0) return;
    const int32_t* bones = c.desc.fbik_bones;
    int8_t local[kMaxBones];
    for (uint32_t i = 0; i < kMaxBones; ++i) local[i] = -1;
    for (uint32_t i = 0; i < K; ++i) local[bones[i]] = int8_t(i);

    float eff_w[AGES_IKX_MAX_FBIK_BONES] = {};
    ages_vec3 eff_t[AGES_IKX_MAX_FBIK_BONES] = {};
    ages_quat eff_q[AGES_IKX_MAX_FBIK_BONES] = {};
    float eff_rw[AGES_IKX_MAX_FBIK_BONES] = {};
    int32_t eff_goal[AGES_IKX_MAX_FBIK_BONES];
    for (uint32_t i = 0; i < K; ++i) eff_goal[i] = -1;
    bool any = false;
    for (uint32_t g = 0; g < count; ++g) {
        const ages_ikx_goal& goal = goals[g];
        if (goal.kind != AGES_IKX_GOAL_FBIK || goal.index >= x.n() || local[goal.index] < 0) continue;
        if (!finite3(goal.position) || !finitef(goal.weight)) continue;
        const int i = local[goal.index];
        eff_w[i] = saturate(goal.weight);
        eff_t[i] = goal.position;
        eff_goal[i] = int32_t(g);
        if ((goal.flags & AGES_IKX_GF_ROTATION) && finite4(goal.rotation)) {
            eff_q[i] = qnorm(goal.rotation);
            eff_rw[i] = saturate(goal.rotation_weight) * eff_w[i];
        }
        any = any || eff_w[i] > 0.0f;
    }
    if (!any) return;

    const ages_transform* pose = x.pose;
    ages_vec3 A[AGES_IKX_MAX_FBIK_BONES], P[AGES_IKX_MAX_FBIK_BONES];
    int32_t par[AGES_IKX_MAX_FBIK_BONES], child[AGES_IKX_MAX_FBIK_BONES];
    float inv_mass[AGES_IKX_MAX_FBIK_BONES], mass[AGES_IKX_MAX_FBIK_BONES];
    Edge edges[AGES_IKX_MAX_FBIK_BONES * 3];
    uint32_t edge_count = 0;
    for (uint32_t i = 0; i < K; ++i) {
        const int32_t b = bones[i];
        A[i] = P[i] = pose[b].pos;
        const int32_t pb = c.parents[b];
        par[i] = pb >= 0 ? local[pb] : -1;
        child[i] = -1;
        mass[i] = 1.0f;
    }
    for (uint32_t i = 0; i < K; ++i) {
        if (par[i] < 0) continue;
        if (child[par[i]] < 0) child[par[i]] = int32_t(i);
        edges[edge_count++] = {par[i], int32_t(i), dmath::length(c.ref[bones[i]].pos - c.ref[bones[par[i]]].pos)};
    }
    // Siblings keep their distance, so a pelvis or a chest holds its shape.
    for (uint32_t i = 0; i < K; ++i)
        for (uint32_t j = i + 1; j < K; ++j)
            if (par[i] >= 0 && par[i] == par[j] && edge_count < AGES_IKX_MAX_FBIK_BONES * 3)
                edges[edge_count++] = {int32_t(i), int32_t(j), dmath::length(c.ref[bones[i]].pos - c.ref[bones[j]].pos)};
    for (int32_t i = int32_t(K) - 1; i >= 0; --i)
        if (par[i] >= 0) mass[par[i]] += mass[i] * 0.35f;  // heavier toward the trunk, but not so much that the limbs do all the moving
    int32_t root_local = -1;
    for (uint32_t i = 0; i < K; ++i) {
        inv_mass[i] = 1.0f / mass[i];
        if (par[i] < 0) {
            if (root_local < 0) root_local = int32_t(i);
            inv_mass[i] *= 1.0f - saturate(c.params.fbik_root_stiffness);
        }
    }
    const float stiffness = saturate(c.params.fbik_pose_stiffness);
    const int32_t iterations = c.params.fbik_iterations < 1 ? 1 : (c.params.fbik_iterations > 64 ? 64 : c.params.fbik_iterations);
    const int32_t pin_iterations = c.params.fbik_pin_iterations < 0 ? 0 : (c.params.fbik_pin_iterations > 32 ? 32 : c.params.fbik_pin_iterations);

    auto constrain = [&](const float* im) {
        for (uint32_t e = 0; e < edge_count; ++e) {
            const Edge& ed = edges[e];
            const float wsum = im[ed.a] + im[ed.b];
            if (wsum <= 0.0f) continue;
            ages_vec3 d = P[ed.b] - P[ed.a];
            const float len = dmath::length(d);
            if (len < 1e-7f) continue;
            const float k = (len - ed.length) / len / wsum;
            P[ed.a] += d * (k * im[ed.a]);
            P[ed.b] -= d * (k * im[ed.b]);
        }
    };
    // A limb's middle joint stays on the side it was animated on.
    auto keep_hinge_side = [&]() {
        for (uint32_t l = 0; l < c.desc.limb_count; ++l) {
            const ages_ikx_limb_desc& d = c.desc.limbs[l];
            const int r = local[d.root], m = local[d.mid], e = local[d.end];
            if (r < 0 || m < 0 || e < 0) continue;
            const ages_vec3 a_line = dmath::normalize(A[e] - A[r], c.hint[l]);
            ages_vec3 a_off = (A[m] - A[r]) - a_line * dmath::dot(A[m] - A[r], a_line);
            if (dmath::length(a_off) < 1e-4f) a_off = c.hint[l];
            const ages_vec3 line = dmath::normalize(P[e] - P[r], c.hint[l]);
            const ages_vec3 off = (P[m] - P[r]) - line * dmath::dot(P[m] - P[r], line);
            if (dmath::dot(off, a_off) < 0.0f) P[m] -= off * 2.0f;
        }
    };

    for (int32_t it = 0; it < iterations; ++it) {
        for (uint32_t i = 0; i < K; ++i) if (eff_w[i] > 0.0f) P[i] = dmath::lerp(P[i], eff_t[i], eff_w[i] * (it + 1 == iterations ? 1.0f : 0.5f));
        if (root_local >= 0) {
            const ages_vec3 shift = P[root_local] - A[root_local];
            for (uint32_t i = 0; i < K; ++i)
                if (eff_w[i] <= 0.0f) P[i] += (A[i] + shift - P[i]) * stiffness;
        }
        constrain(inv_mass);
        constrain(inv_mass);
        keep_hinge_side();
    }
    if (pin_iterations > 0) {
        float pinned[AGES_IKX_MAX_FBIK_BONES];
        for (uint32_t i = 0; i < K; ++i) {
            pinned[i] = eff_w[i] >= 0.999f ? 0.0f : inv_mass[i];
            if (eff_w[i] >= 0.999f) P[i] = eff_t[i];
        }
        for (int32_t it = 0; it < pin_iterations; ++it) {
            constrain(pinned);
            constrain(pinned);
            keep_hinge_side();
        }
    }

    // Positions back to rotations: each bone swings so its primary child lands where the solver put it.
    const uint32_t n = x.n();
    ages_transform src[kMaxBones];
    memcpy(src, pose, size_t(n) * sizeof(ages_transform));
    ages_quat delta[kMaxBones];
    for (uint32_t b = 0; b < n; ++b) {
        const int32_t li = local[b];
        const int32_t pb = c.parents[b];
        ages_transform& out = x.pose[b];
        const ages_quat parent_delta = pb >= 0 ? delta[pb] : quat_identity();
        if (li >= 0) {
            out.pos = P[li];
            ages_quat rot = qnorm(parent_delta * src[b].rot);
            if (child[li] >= 0) {
                const ages_vec3 from = src[bones[child[li]]].pos - src[b].pos;
                const ages_vec3 to = P[child[li]] - P[li];
                if (dmath::length_sq(from) > 1e-10f && dmath::length_sq(to) > 1e-10f)
                    rot = qnorm(quat_from_to(dmath::normalize(from), dmath::normalize(to)) * src[b].rot);
            }
            if (eff_rw[li] > 0.0f) rot = quat_nlerp(rot, eff_q[li], eff_rw[li]);
            out.rot = rot;
        } else {
            out.pos = (pb >= 0 ? x.pose[pb].pos : src[b].pos) + parent_delta * (src[b].pos - (pb >= 0 ? src[pb].pos : src[b].pos));
            out.rot = qnorm(parent_delta * src[b].rot);
        }
        delta[b] = qnorm(out.rot * quat_inverse(src[b].rot));
    }
    for (uint32_t i = 0; i < K; ++i)
        if (eff_goal[i] >= 0) write_result(results, eff_goal[i], dmath::length(x.pose[bones[i]].pos - eff_t[i]), 1.0f, 0.0f, false);
}

// ---- hand grip ---------------------------------------------------------------------

float axis_distance(ages_vec3 p, ages_vec3 centre, ages_vec3 axis)
{
    const ages_vec3 v = p - centre;
    return dmath::length(v - axis * dmath::dot(v, axis));
}

// Where a phalanx's segment ends: the next joint, or the fingertip pad.
ages_vec3 segment_end(Ctx& x, const HandInfo& h, uint32_t slot)
{
    const int32_t b = h.phalanx[slot];
    const uint32_t finger = slot / 3, j = slot % 3;
    const int32_t next = j + 1 < 3 ? h.phalanx[finger * 3 + j + 1] : -1;
    if (next >= 0) return x.pose[next].pos;
    ages_vec3 dir;
    if (j > 0 && h.phalanx[slot - 1] >= 0) dir = x.pose[b].pos - x.pose[h.phalanx[slot - 1]].pos;
    else dir = x.pose[h.bone].rot * h.finger_dir_local;
    return x.pose[b].pos + dmath::normalize(dir, x.space.forward()) * h.seg_len[slot];
}

ages_vec3 phalanx_axis(Ctx& x, const HandInfo& h, uint32_t slot)
{
    return dmath::normalize(x.pose[h.phalanx[slot]].rot * h.curl_axis[slot]);
}

// Distance from the segment a-b to the axis line.
float segment_axis_distance(ages_vec3 a, ages_vec3 b, ages_vec3 centre, ages_vec3 axis)
{
    const ages_vec3 u = (a - centre) - axis * dmath::dot(a - centre, axis);
    const ages_vec3 v = (b - a) - axis * dmath::dot(b - a, axis);
    const float vv = dmath::dot(v, v);
    const float t = vv > 1e-12f ? saturate(-dmath::dot(u, v) / vv) : 0.0f;
    return dmath::length(u + v * t);
}

// Curls one finger joint by joint. A joint turns until its segment end reaches the finger surface (the pad
// distance from the tube), or until the segment itself touches the tube, whichever comes first, so no phalanx
// passes through a thin tube. `angles` gets the total turn of each joint; the pose is left curled by those angles.
void curl_finger(Ctx& x, const HandInfo& h, uint32_t finger, ages_vec3 centre, ages_vec3 axis, float radius,
                 float surface, float weight, float* angles)
{
    const float touch = radius + x.space.cm(0.2f);
    for (uint32_t j = 0; j < 3; ++j) {
        const uint32_t slot = finger * 3 + j;
        angles[j] = 0.0f;
        const int32_t b = h.phalanx[slot];
        if (b < 0) continue;
        const ages_vec3 pivot = x.pose[b].pos;
        const ages_vec3 rot_axis = phalanx_axis(x, h, slot);
        const ages_vec3 end = segment_end(x, h, slot);
        auto gap = [&](float a) {
            const ages_quat q = quat_from_rotation_vector(rot_axis * a);
            const ages_vec3 e = pivot + q * (end - pivot);
            const float reach = axis_distance(e, centre, axis) - surface;
            const float graze = segment_axis_distance(pivot, e, centre, axis) - touch;
            return reach < graze ? reach : graze;
        };
        const float max_a = h.max_curl[slot];
        float found = max_a;
        if (gap(0.0f) <= 0.0f) {
            found = 0.0f;
        } else {
            float lo = 0.0f;
            for (float a = 0.08f;; a += 0.08f) {
                const float t = a < max_a ? a : max_a;
                if (gap(t) <= 0.0f) {
                    float hi = t;
                    for (int it = 0; it < 9; ++it) {
                        const float m = 0.5f * (lo + hi);
                        if (gap(m) <= 0.0f) hi = m;
                        else lo = m;
                    }
                    found = hi;
                    break;
                }
                lo = t;
                if (t >= max_a) break;
            }
        }
        const float turn = found * weight;
        if (turn != 0.0f) rotate_subtree(x, b, quat_from_rotation_vector(rot_axis * turn));
        angles[j] = turn;
    }
}

// The thumb opposes the fingers: it closes on the tube from the side the fingers do not come from. The three joint
// angles are searched (a coarse grid, then a local refinement) so the thumb tip lands on the finger surface at
// the thumb's own side of the tube, no segment passes through the tube, and the opposition stays near `opposition`.
// `palm_dir` is the unit direction from the axis to the palm, `finger_dir` the direction the fingers run, both
// perpendicular to the axis.
void wrap_thumb(Ctx& x, const HandInfo& h, ages_vec3 centre, ages_vec3 axis, float radius, float surface,
                ages_vec3 palm_dir, ages_vec3 finger_dir, ages_vec3 palm_normal, float opposition, float weight,
                float* angles, float* swing, ages_vec3* swing_axis, float* last, uint32_t* known)
{
    angles[0] = angles[1] = angles[2] = 0.0f;
    *swing = 0.0f;
    *swing_axis = palm_normal;
    int32_t bones[3];
    uint32_t used = 0;
    for (uint32_t j = 0; j < 3; ++j) { bones[j] = h.phalanx[j]; if (bones[j] >= 0) used = j + 1; }
    if (used == 0 || weight <= 0.0f) return;
    const float cm = x.space.cm(1.0f);
    const ages_vec3 want = dmath::normalize(palm_dir * -1.0f - finger_dir, palm_dir * -1.0f);
    ages_vec3 p0[3];
    ages_quat q0[3];
    for (uint32_t j = 0; j < 3; ++j) { p0[j] = bones[j] >= 0 ? x.pose[bones[j]].pos : ages_vec3{}; q0[j] = bones[j] >= 0 ? x.pose[bones[j]].rot : quat_identity(); }
    const ages_vec3 hand_dir = x.pose[h.bone].rot * h.finger_dir_local;
    // The opposition swings the thumb across the palm, about the palm normal, toward the fingers.
    {
        const ages_vec3 thumb_dir = used > 1 ? p0[1] - p0[0] : hand_dir;
        const float toward = dmath::dot(dmath::cross(palm_normal, thumb_dir), hand_dir);
        if (toward < 0.0f) *swing_axis = palm_normal * -1.0f;
    }
    const ages_vec3 swing_ax = *swing_axis;
    auto cost = [&](const float* a) {
        ages_vec3 p[3] = {p0[0], p0[1], p0[2]};
        ages_quat q[3] = {q0[0], q0[1], q0[2]};
        {
            const ages_quat r = quat_from_rotation_vector(swing_ax * a[3]);
            for (uint32_t k = 0; k < used; ++k) {
                q[k] = qnorm(r * q[k]);
                if (k > 0) p[k] = p[0] + r * (p[k] - p[0]);
            }
        }
        for (uint32_t j = 0; j < used; ++j) {
            const ages_vec3 ax = dmath::normalize(q[j] * h.curl_axis[j]);
            const ages_quat r = quat_from_rotation_vector(ax * a[j]);
            for (uint32_t k = j; k < used; ++k) {
                q[k] = qnorm(r * q[k]);
                if (k > j) p[k] = p[j] + r * (p[k] - p[j]);
            }
        }
        ages_vec3 ends[3];
        for (uint32_t j = 0; j < used; ++j) {
            if (j + 1 < used) { ends[j] = p[j + 1]; continue; }
            const ages_vec3 dir = j > 0 ? p[j] - p[j - 1] : hand_dir;
            ends[j] = p[j] + dmath::normalize(dir, hand_dir) * h.seg_len[j];
        }
        const ages_vec3 tip = ends[used - 1];
        const ages_vec3 v = tip - centre;
        const ages_vec3 perp = v - axis * dmath::dot(v, axis);
        const float rho = dmath::length(perp);
        const ages_vec3 w = rho > 1e-7f ? perp * (1.0f / rho) : want;
        float c = absf(rho - surface) / cm + 1.5f * (1.0f - dmath::dot(w, want));
        for (uint32_t j = 0; j < used; ++j) {
            const float d = segment_axis_distance(p[j], ends[j], centre, axis);
            if (d < radius + 0.1f * cm) c += 3.0f * (radius + 0.1f * cm - d) / cm;
        }
        const float dop = a[3] - opposition;
        return c + 0.15f * dop * dop + 0.02f * (a[0] + a[1] + a[2]);
    };
    float lim[4] = {};
    for (uint32_t j = 0; j < used; ++j) lim[j] = h.max_curl[j];
    lim[3] = 1.5f;
    const float swing_lo = -0.8f;
    float best[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float best_cost = cost(best);
    const int steps = 4;
    bool warm = false;
    if (*known) {
        const float start[4] = {last[0], last[1], last[2], last[3]};
        const float c = cost(start);
        if (c < last[4] + 0.75f) { warm = true; for (int k = 0; k < 4; ++k) best[k] = start[k]; best_cost = c; }
    }
    for (int is = 0; is <= steps && !warm; ++is)
        for (int i0 = 0; i0 <= steps; ++i0)
            for (int i1 = 0; i1 <= (used > 1 ? steps : 0); ++i1)
                for (int i2 = 0; i2 <= (used > 2 ? steps : 0); ++i2) {
                    const float a[4] = {lim[0] * float(i0) / steps, lim[1] * float(i1) / steps, lim[2] * float(i2) / steps,
                                        swing_lo + (lim[3] - swing_lo) * float(is) / steps};
                    const float c = cost(a);
                    if (c < best_cost) { best_cost = c; for (int k = 0; k < 4; ++k) best[k] = a[k]; }
                }
    float step[4] = {lim[0] / steps, lim[1] / steps, lim[2] / steps, (lim[3] - swing_lo) / steps};
    for (int it = 0; it < 5; ++it) {
        for (uint32_t j = 0; j < 4; ++j) {
            if (j < 3 && j >= used) continue;
            for (float sgn : {-1.0f, 1.0f}) {
                float a[4] = {best[0], best[1], best[2], best[3]};
                a[j] = minf(maxf(a[j] + sgn * step[j], j == 3 ? swing_lo : 0.0f), lim[j]);
                const float c = cost(a);
                if (c < best_cost) { best_cost = c; for (int k = 0; k < 4; ++k) best[k] = a[k]; }
            }
        }
        for (uint32_t j = 0; j < 4; ++j) step[j] *= 0.5f;
    }
    for (int k = 0; k < 4; ++k) last[k] = best[k];
    last[4] = best_cost;
    *known = 1;
    *swing = best[3] * weight;
    if (*swing != 0.0f) rotate_subtree(x, bones[0], quat_from_rotation_vector(swing_ax * *swing));
    for (uint32_t j = 0; j < used; ++j) {
        const float turn = best[j] * weight;
        angles[j] = turn;
        if (turn != 0.0f) rotate_subtree(x, bones[j], quat_from_rotation_vector(phalanx_axis(x, h, j) * turn));
    }
}

struct GripResult {
    float palm_error = 0.0f;
    float tip_gap = 0.0f;
    float stretch = 1.0f;
    bool out_of_reach = false;
};

GripResult solve_grip(Ctx& x, const ages_ikx_goal& g)
{
    GripResult out;
    Character& c = x.c;
    const Space& sp = x.space;
    HandInfo& h = c.hands[g.index];
    const ages_ikx_hand_desc& hd = c.desc.hands[g.index];
    const int32_t hand_bone = h.bone;
    const float weight = saturate(g.weight);

    const ages_vec3 axis = dmath::normalize(g.axis, sp.up());
    const ages_vec3 centre = g.position;
    const float radius = maxf(g.radius, 0.0f);

    // Where on the rim: the given direction, else the one nearest to where the palm already is.
    const Transform hand0 = Transform::from(x.pose[hand_bone]);
    const ages_vec3 palm0 = hand0.transform_position(h.palm_local);
    ages_vec3 d = g.contact - axis * dmath::dot(g.contact, axis);
    if (dmath::length_sq(d) < 1e-8f) {
        const ages_vec3 v = palm0 - centre;
        d = v - axis * dmath::dot(v, axis);
    }
    d = dmath::normalize(d, unit_perpendicular(axis));
    const ages_vec3 contact_point = centre + d * radius;  // the palm lands at the grasp centre on the axis

    // The palm faces the axis and the fingers wrap around it. Which way round they wrap is fixed by
    // the thumb: it points along +axis (AGES_IKX_GF_LEFT: along -axis), so the grip never flips while
    // the target turns. AGES_IKX_GF_FLIP_WRAP swaps the side. AGES_IKX_GF_OWN_ROLL hands the roll to the caller.
    const ages_vec3 n_world = d * -1.0f;
    const ages_quat from_local = frame_rotation(h.finger_dir_local, h.palm_normal_local);
    ages_vec3 tangent = dmath::cross(axis, d);
    ages_quat hand_rot;
    if ((g.flags & AGES_IKX_GF_OWN_ROLL) && finite4(g.rotation)) {
        hand_rot = qnorm(g.rotation);
    } else {
        hand_rot = qnorm(frame_rotation(tangent, n_world) * quat_inverse(from_local));
        float want = (g.flags & AGES_IKX_GF_LEFT) ? -1.0f : 1.0f;
        if (g.flags & AGES_IKX_GF_FLIP_WRAP) want = -want;
        if (dmath::dot(hand_rot * h.thumb_side_local, axis) * want < 0.0f) {
            tangent = tangent * -1.0f;
            hand_rot = qnorm(frame_rotation(tangent, n_world) * quat_inverse(from_local));
        }
    }
    const ages_vec3 wrist = contact_point - hand_rot * h.palm_local;

    LimbRequest req;
    req.target = wrist;
    req.weight = weight;
    req.stretch = (g.flags & AGES_IKX_GF_STRETCH) != 0;
    req.max_stretch = g.max_stretch > 1.0f ? g.max_stretch : 1.0f;
    req.stretch_start = g.stretch_start > 0.0f ? g.stretch_start : 1.0f;
    if (g.flags & AGES_IKX_GF_POLE) { req.has_pole = true; req.pole = g.pole; }
    const LimbResult lr = solve_limb(x, uint32_t(hd.limb), req);
    out.stretch = lr.stretch;
    out.out_of_reach = lr.out_of_reach;
    move_subtree(x, hand_bone, x.pose[hand_bone].pos, quat_nlerp(hand0.q, hand_rot, weight));

    const float pad = g.pad_distance > 0.0f ? g.pad_distance : sp.cm(0.7f);
    const float surface = radius + pad;
    const float curl_w = saturate(g.curl) * weight;
    const bool smoothing = c.params.curl_halflife > 0.0f && x.dt > 0.0f && c.state.valid != 0;
    ages_transform snapshot[kMaxBones];
    if (smoothing) memcpy(snapshot, x.pose, size_t(x.n()) * sizeof(ages_transform));
    float angles[15] = {};
    float thumb_swing = 0.0f;
    ages_vec3 thumb_swing_axis = {};
    {
        // The wrap plane is perpendicular to the cylinder axis: where the palm is, and where the fingers run.
        const ages_vec3 palm_dir = dmath::normalize(d - axis * dmath::dot(d, axis), unit_perpendicular(axis));
        const ages_vec3 fdir_w = hand_rot * h.finger_dir_local;
        const ages_vec3 finger_dir = dmath::normalize(fdir_w - axis * dmath::dot(fdir_w, axis), dmath::cross(axis, palm_dir));
        for (uint32_t f = 1; f < AGES_IKX_FINGERS; ++f) curl_finger(x, h, f, centre, axis, radius, surface, curl_w, angles + f * 3);
        const ages_vec3 pn = hand_rot * h.palm_normal_local;
        wrap_thumb(x, h, centre, axis, radius, surface, palm_dir, finger_dir, pn,
                   (g.thumb_opposition != 0.0f ? g.thumb_opposition : 0.55f), curl_w, angles, &thumb_swing, &thumb_swing_axis,
                   c.state.thumb_last[g.index], &c.state.thumb_known[g.index]);
    }
    if (smoothing || c.params.curl_halflife > 0.0f) {
        float* state = c.state.curl[g.index];
        if (smoothing) {
            memcpy(x.pose, snapshot, size_t(x.n()) * sizeof(ages_transform));
            c.state.thumb_swing[g.index] = smooth_toward(c.state.thumb_swing[g.index], thumb_swing, c.params.curl_halflife, x.dt);
            if (h.phalanx[0] >= 0)
                rotate_subtree(x, h.phalanx[0], quat_from_rotation_vector(thumb_swing_axis * c.state.thumb_swing[g.index]));
            for (uint32_t slot = 0; slot < 15; ++slot) {
                if (h.phalanx[slot] < 0) continue;
                state[slot] = smooth_toward(state[slot], angles[slot], c.params.curl_halflife, x.dt);
                rotate_subtree(x, h.phalanx[slot], quat_from_rotation_vector(phalanx_axis(x, h, slot) * state[slot]));
            }
        } else {
            for (uint32_t slot = 0; slot < 15; ++slot) state[slot] = angles[slot];
            c.state.thumb_swing[g.index] = thumb_swing;
        }
    }

    float gap_sum = 0.0f;
    uint32_t tips = 0;
    for (uint32_t f = 1; f < AGES_IKX_FINGERS; ++f) {
        for (int j = 2; j >= 0; --j) {
            if (h.phalanx[f * 3 + j] < 0) continue;
            gap_sum += absf(axis_distance(segment_end(x, h, f * 3 + j), centre, axis) - surface);
            ++tips;
            break;
        }
    }
    out.tip_gap = tips ? gap_sum / float(tips) : 0.0f;
    const ages_vec3 palm = Transform::from(x.pose[hand_bone]).transform_position(h.palm_local);
    out.palm_error = absf(axis_distance(palm, centre, axis) - radius);
    return out;
}

// ---- aim -----------------------------------------------------------------------------

void solve_aim(Ctx& x, const ages_ikx_goal& g, ages_ikx_result* results, int32_t result_index)
{
    const ages_ikx_aim_desc& a = x.c.desc.aims[g.index];
    int32_t tip = -1;
    uint32_t used = 0;
    float share_sum = 0.0f;
    for (uint32_t i = 0; i < AGES_IKX_AIM_BONES && a.bones[i] >= 0; ++i) {
        tip = a.bones[i];
        used = i + 1;
        share_sum += a.weights[i] > 0.0f ? a.weights[i] : 0.0f;
    }
    if (tip < 0 || !finite3(g.position)) return;
    const ages_vec3 local_axis = dmath::normalize(a.axis, x.space.forward());
    const ages_vec3 current = dmath::normalize(x.pose[tip].rot * local_axis);
    const ages_vec3 to = dmath::normalize(g.position - x.pose[tip].pos, current);
    ages_quat turn = quat_from_to(current, to);
    float angle = quat_angle_between(quat_identity(), turn);
    if (a.max_angle > 0.0f && angle > a.max_angle) {
        turn = scaled_rotation(turn, a.max_angle / angle);
        angle = a.max_angle;
    }
    turn = scaled_rotation(turn, g.weight);
    for (uint32_t i = 0; i < used; ++i) {
        const float share = share_sum > 1e-6f ? (a.weights[i] > 0.0f ? a.weights[i] : 0.0f) / share_sum : 1.0f / float(used);
        if (share > 0.0f) rotate_subtree(x, a.bones[i], scaled_rotation(turn, share));
    }
    const ages_vec3 after = dmath::normalize(x.pose[tip].rot * local_axis);
    write_result(results, result_index, quat_angle_between(quat_identity(), quat_from_to(after, to)), 1.0f, 0.0f, angle < quat_angle_between(quat_identity(), quat_from_to(current, to)) - 1e-4f);
}

}  // namespace

void solve_character(const Space& space, Character& c, ages_transform* pose, const ages_ikx_goal* goals,
                     uint32_t goal_count, ages_ikx_result* results, float dt)
{
    const uint32_t n = c.desc.bone_count;
    for (uint32_t b = 0; b < n; ++b)
        if (!finite3(pose[b].pos) || !finite4(pose[b].rot)) return;  // leave a broken pose as it is
    if (!finitef(dt) || dt < 0.0f) dt = 0.0f;
    Ctx x{space, c, pose, dt};
    for (uint32_t g = 0; g < goal_count; ++g)
        if (results) results[g] = ages_ikx_result{};

    solve_feet(x, goals, goal_count, results);
    solve_fbik(x, goals, goal_count, results);

    for (uint32_t g = 0; g < goal_count; ++g) {
        const ages_ikx_goal& goal = goals[g];
        if (goal.kind != AGES_IKX_GOAL_LIMB || goal.index >= c.desc.limb_count) continue;
        if (!finite3(goal.position) || !finitef(goal.weight)) continue;
        const ages_ikx_limb_desc& limb = c.desc.limbs[goal.index];
        LimbRequest req;
        req.target = goal.position;
        req.weight = goal.weight;
        req.soft = goal.soft_percent;
        req.stretch = (goal.flags & AGES_IKX_GF_STRETCH) != 0;
        req.max_stretch = goal.max_stretch > 1.0f ? goal.max_stretch : 1.0f;
        req.stretch_start = goal.stretch_start > 0.0f ? goal.stretch_start : 1.0f;
        if ((goal.flags & AGES_IKX_GF_POLE) && finite3(goal.pole)) { req.has_pole = true; req.pole = goal.pole; }
        const LimbResult lr = solve_limb(x, goal.index, req);
        if ((goal.flags & AGES_IKX_GF_ROTATION) && finite4(goal.rotation)) {
            const float rw = saturate(goal.rotation_weight) * saturate(goal.weight);
            move_subtree(x, limb.end, pose[limb.end].pos, quat_nlerp(pose[limb.end].rot, qnorm(goal.rotation), rw));
        }
        write_result(results, int32_t(g), dmath::length(pose[limb.end].pos - goal.position), lr.stretch, lr.ratio, lr.out_of_reach);
    }

    for (uint32_t g = 0; g < goal_count; ++g) {
        const ages_ikx_goal& goal = goals[g];
        if (goal.kind != AGES_IKX_GOAL_GRIP || goal.index >= c.desc.hand_count) continue;
        if (!finite3(goal.position) || !finite3(goal.axis) || !finitef(goal.radius) || !finitef(goal.weight) ||
            !finite3(goal.contact))
            continue;
        const GripResult gr = solve_grip(x, goal);
        write_result(results, int32_t(g), gr.palm_error, gr.stretch, gr.tip_gap, gr.out_of_reach);
    }

    for (uint32_t g = 0; g < goal_count; ++g) {
        const ages_ikx_goal& goal = goals[g];
        if (goal.kind == AGES_IKX_GOAL_AIM && goal.index < c.desc.aim_count) solve_aim(x, goal, results, int32_t(g));
    }
    c.state.valid = 1;
}

}  // namespace ik
}  // namespace ages
