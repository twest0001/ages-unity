// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Character validation and the data derived from the reference pose.
#include "src/ik_internal.hpp"

namespace ages {
namespace ik {

using namespace anim;

void params_default(const Space& space, ages_ikx_params* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_IKX_PARAMS_VERSION;
    out->plant_height = space.cm(3.0f);
    out->lift_height = space.cm(15.0f);
    out->pelvis_halflife = 0.08f;
    out->foot_halflife = 0.05f;
    out->max_pelvis_drop = space.cm(45.0f);
    out->max_pelvis_raise = space.cm(25.0f);
    out->max_foot_tilt = Space::deg(40.0f);
    out->curl_halflife = 0.0f;
    out->fbik_iterations = 24;
    out->fbik_pose_stiffness = 0.12f;
    out->fbik_root_stiffness = 0.15f;
    out->fbik_pin_iterations = 16;
}

namespace {

bool usable(const ages_transform& t)
{
    return finitef(t.pos.x) && finitef(t.pos.y) && finitef(t.pos.z) && finitef(t.rot.x) && finitef(t.rot.y) &&
           finitef(t.rot.z) && finitef(t.rot.w);
}

bool bone_ok(int32_t b, uint32_t n) { return b >= 0 && uint32_t(b) < n; }

ages_vec3 perpendicular(ages_vec3 v, ages_vec3 axis) { return v - axis * dmath::dot(v, axis); }

// Any unit vector not parallel to v.
ages_vec3 any_perpendicular(ages_vec3 v)
{
    const ages_vec3 pick = absf(v.x) < 0.7f ? ages_vec3{1, 0, 0} : ages_vec3{0, 1, 0};
    return dmath::normalize(dmath::cross(v, pick), ages_vec3{0, 0, 1});
}

ages_result build_hand(const Space& space, Character& c, uint32_t h)
{
    const uint32_t n = c.desc.bone_count;
    const ages_ikx_hand_desc& d = c.desc.hands[h];
    HandInfo& info = c.hands[h];
    if (d.limb < 0 || uint32_t(d.limb) >= c.desc.limb_count) return AGES_ERR_INVALID_ARG;
    const int32_t hand_bone = c.desc.limbs[d.limb].end;
    info.bone = hand_bone;
    const Transform hand = Transform::from(c.ref[hand_bone]);

    for (uint32_t f = 0; f < AGES_IKX_FINGERS; ++f) {
        int32_t prev = hand_bone;
        bool ended = false;
        for (uint32_t j = 0; j < AGES_IKX_PHALANGES; ++j) {
            const int32_t b = d.fingers[f * 3 + j];
            if (b < 0) { ended = true; info.phalanx[f * 3 + j] = -1; continue; }
            if (ended || !bone_ok(b, n) || c.parents[b] < 0) return AGES_ERR_INVALID_ARG;
            if (j == 0 ? (b <= hand_bone) : c.parents[b] != prev) return AGES_ERR_INVALID_ARG;
            info.phalanx[f * 3 + j] = b;
            prev = b;
        }
    }
    // The first phalanx of a finger must hang below the hand bone.
    for (uint32_t f = 0; f < AGES_IKX_FINGERS; ++f) {
        int32_t b = info.phalanx[f * 3];
        while (b > hand_bone) b = c.parents[b];
        if (info.phalanx[f * 3] >= 0 && b != hand_bone) return AGES_ERR_INVALID_ARG;
    }

    // Hand frame from the reference pose.
    ages_vec3 fingers_mean = {};
    float fingers_len = 0.0f;
    uint32_t counted = 0;
    for (uint32_t f = 1; f < AGES_IKX_FINGERS; ++f) {
        const int32_t b = info.phalanx[f * 3];
        if (b < 0) continue;
        fingers_mean += c.ref[b].pos;
        fingers_len += dmath::length(c.ref[b].pos - hand.t);
        ++counted;
    }
    if (counted == 0) return AGES_ERR_INVALID_ARG;
    fingers_mean = fingers_mean * (1.0f / float(counted));
    fingers_len /= float(counted);
    const ages_vec3 finger_dir = dmath::normalize(fingers_mean - hand.t, space.forward());
    ages_vec3 normal = perpendicular(d.palm_normal, finger_dir);
    normal = dmath::normalize(normal, any_perpendicular(finger_dir));
    ages_vec3 thumb_dir = {};
    if (info.phalanx[0] >= 0) thumb_dir = c.ref[info.phalanx[0]].pos - fingers_mean;
    ages_vec3 side = perpendicular(perpendicular(thumb_dir, finger_dir), normal);
    side = dmath::normalize(side, dmath::cross(finger_dir, normal));

    info.finger_dir_local = hand.inverse_transform_vector_no_scale(finger_dir);
    info.palm_normal_local = hand.inverse_transform_vector_no_scale(normal);
    info.thumb_side_local = hand.inverse_transform_vector_no_scale(side);
    // The grasp point: where a thin bar lies across the palm, a little before the knuckle line (the fingers are
    // wrapped by their own length beyond it), on the palm surface.
    const ages_vec3 palm = finger_dir * (fingers_len * 0.68f) + normal * (fingers_len * 0.12f);
    info.palm_local = hand.inverse_transform_vector_no_scale(palm);

    for (uint32_t f = 0; f < AGES_IKX_FINGERS; ++f) {
        for (uint32_t j = 0; j < AGES_IKX_PHALANGES; ++j) {
            const int32_t b = info.phalanx[f * 3 + j];
            if (b < 0) continue;
            const int32_t next = j + 1 < AGES_IKX_PHALANGES ? info.phalanx[f * 3 + j + 1] : -1;
            ages_vec3 dir;
            float len;
            if (next >= 0) {
                dir = c.ref[next].pos - c.ref[b].pos;
                len = dmath::length(dir);
            } else {
                // The fingertip: a child bone if there is one, else a share of the previous segment.
                int32_t child = -1;
                for (uint32_t k = uint32_t(b) + 1; k < n && child < 0; ++k)
                    if (c.parents[k] == b) child = int32_t(k);
                if (child >= 0) {
                    dir = c.ref[child].pos - c.ref[b].pos;
                    len = dmath::length(dir);
                } else {
                    dir = j > 0 ? c.ref[b].pos - c.ref[info.phalanx[f * 3 + j - 1]].pos : finger_dir;
                    len = j > 0 ? 0.85f * dmath::length(dir) : fingers_len * 0.25f;
                }
            }
            dir = dmath::normalize(dir, finger_dir);
            ages_vec3 axis = dmath::cross(dir, normal);
            if (dmath::length_sq(axis) < 1e-6f) axis = dmath::cross(dir, side);
            axis = dmath::normalize(axis, any_perpendicular(dir));
            const Transform bone = Transform::from(c.ref[b]);
            info.curl_axis[f * 3 + j] = bone.inverse_transform_vector_no_scale(axis);
            info.seg_len[f * 3 + j] = len;
            const bool thumb = f == 0;
            info.max_curl[f * 3 + j] = thumb ? (j == 0 ? 0.9f : 1.1f) : (j == 2 ? 1.25f : 1.6f);
        }
    }
    return AGES_OK;
}

}  // namespace

ages_result build_character(const Space& space, const ages_ikx_character_desc& desc, Character* out)
{
    const uint32_t n = desc.bone_count;
    if (desc.size < sizeof(desc) || desc.version != AGES_IKX_CHARACTER_DESC_VERSION) return AGES_ERR_VERSION;
    if (n < 2 || n > AGES_IKX_MAX_BONES || !desc.parents || !desc.ref_pose) return AGES_ERR_INVALID_ARG;
    if (desc.limb_count > AGES_IKX_MAX_LIMBS || desc.hand_count > AGES_IKX_MAX_HANDS ||
        desc.foot_count > AGES_IKX_MAX_FEET || desc.aim_count > AGES_IKX_MAX_AIMS ||
        desc.fbik_bone_count > AGES_IKX_MAX_FBIK_BONES)
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < n; ++i) {
        if (desc.parents[i] >= int32_t(i) || desc.parents[i] < -1) return AGES_ERR_INVALID_ARG;
        if (!usable(desc.ref_pose[i])) return AGES_ERR_INVALID_ARG;
    }
    if (!out->parents.resize(n) || !out->ref.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(out->parents.data(), desc.parents, n * sizeof(int32_t));
    memcpy(out->ref.data(), desc.ref_pose, n * sizeof(ages_transform));
    out->desc = desc;
    out->desc.parents = nullptr;
    out->desc.ref_pose = nullptr;
    if (desc.pelvis_bone >= int32_t(n)) return AGES_ERR_INVALID_ARG;
    params_default(space, &out->params);

    for (uint32_t l = 0; l < desc.limb_count; ++l) {
        const ages_ikx_limb_desc& d = desc.limbs[l];
        if (!bone_ok(d.root, n) || !bone_ok(d.mid, n) || !bone_ok(d.end, n) || out->parents[d.mid] != d.root ||
            out->parents[d.end] != d.mid)
            return AGES_ERR_INVALID_ARG;
        out->upper[l] = dmath::length(out->ref[d.mid].pos - out->ref[d.root].pos);
        out->lower[l] = dmath::length(out->ref[d.end].pos - out->ref[d.mid].pos);
        if (out->upper[l] < 1e-6f || out->lower[l] < 1e-6f) return AGES_ERR_INVALID_ARG;
        ages_vec3 h = d.bend_hint;
        if (dmath::length_sq(h) < 1e-8f) h = (d.flags & AGES_IKX_LIMB_LEG) ? space.forward() : space.forward() * -1.0f;
        out->hint[l] = dmath::normalize(h, space.forward());
    }
    for (uint32_t h = 0; h < desc.hand_count; ++h) {
        const ages_result r = build_hand(space, *out, h);
        if (r != AGES_OK) return r;
    }
    for (uint32_t f = 0; f < desc.foot_count; ++f) {
        const ages_ikx_foot_desc& d = desc.feet[f];
        if (d.limb < 0 || uint32_t(d.limb) >= desc.limb_count) return AGES_ERR_INVALID_ARG;
        if (d.toe_bone >= int32_t(n)) return AGES_ERR_INVALID_ARG;
        const float derived = space.vertical(out->ref[desc.limbs[d.limb].end].pos);
        out->ankle_height[f] = d.ankle_height > 0.0f ? d.ankle_height : (derived > 0.0f ? derived : space.cm(8.0f));
    }
    for (uint32_t a = 0; a < desc.aim_count; ++a) {
        const ages_ikx_aim_desc& d = desc.aims[a];
        uint32_t used = 0;
        for (uint32_t i = 0; i < AGES_IKX_AIM_BONES; ++i) {
            if (d.bones[i] < 0) break;
            if (!bone_ok(d.bones[i], n) || (i > 0 && d.bones[i] <= d.bones[i - 1])) return AGES_ERR_INVALID_ARG;
            ++used;
        }
        if (used == 0 || dmath::length_sq(d.axis) < 1e-8f) return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0; i < desc.fbik_bone_count; ++i)
        if (!bone_ok(desc.fbik_bones[i], n) || (i > 0 && desc.fbik_bones[i] <= desc.fbik_bones[i - 1]))
            return AGES_ERR_INVALID_ARG;
    out->state = SolveState();
    return AGES_OK;
}

}  // namespace ik
}  // namespace ages
