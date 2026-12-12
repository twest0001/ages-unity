// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/MotionWarping/Source/MotionWarping/Private/RootMotionModifier.cpp,
//           Engine/Plugins/Animation/MotionWarping/Source/MotionWarping/Private/RootMotionModifier_SkewWarp.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "root_motion_modifier.hpp"

#include "ages/animcore/math.hpp"
#include "ages/core/dmath.hpp"

namespace ages {
namespace motion {
namespace warp {

using anim::Space;
using anim::Transform;

namespace {

constexpr float kSmall = 1.0e-4f;

float length_of(ages_vec3 v) { return dmath::length(v); }
ages_vec3 normal_or_zero(ages_vec3 v)
{
    const float len = length_of(v);
    return len > 1.0e-8f ? dmath::scale(v, 1.0f / len) : ages_vec3{0.0f, 0.0f, 0.0f};
}

// A vector as (forward, side, up) amounts: the basis the skew is written in.
// Dot and cross products of these are what 5.9 computes on its own axes.
struct Local {
    float fwd, side, up;
};
Local to_local(const Space& space, ages_vec3 v)
{
    return Local{space.component(v, AGES_AXIS_FORWARD), space.component(v, AGES_AXIS_RIGHT),
                 space.component(v, AGES_AXIS_UP)};
}
ages_vec3 from_local(const Space& space, Local v)
{
    return dmath::add(dmath::add(dmath::scale(space.forward(), v.fwd), dmath::scale(space.right(), v.side)),
                      dmath::scale(space.up(), v.up));
}
float dot(Local a, Local b) { return a.fwd * b.fwd + a.side * b.side + a.up * b.up; }
Local cross(Local a, Local b)
{
    return Local{a.side * b.up - a.up * b.side, a.up * b.fwd - a.fwd * b.up, a.fwd * b.side - a.side * b.fwd};
}
Local scaled(Local v, float s) { return Local{v.fwd * s, v.side * s, v.up * s}; }
float size(Local v) { return dmath::sqrt(dot(v, v)); }
Local normal(Local v)
{
    const float len = size(v);
    return len > 1.0e-8f ? scaled(v, 1.0f / len) : Local{0.0f, 0.0f, 0.0f};
}

// WarpTranslation: bends this frame's step so that the root motion still to
// come (`total`) ends at `target`. All in root space.
Local skew_translation(Local delta, Local total, Local target, float tolerance)
{
    if (size(delta) <= tolerance || size(total) <= tolerance) return Local{0.0f, 0.0f, 0.0f};
    // AGES-AXIS-OK: units of the (forward, side, up) basis, not host axes
    const Local forward = {1.0f, 0.0f, 0.0f}, side = {0.0f, 1.0f, 0.0f}, up = {0.0f, 0.0f, 1.0f};  // AGES-AXIS-OK: same

    // A space looking straight at the end of the remaining root motion.
    const Local x = normal(total);
    float best = anim::absf(dot(x, forward));
    Local hint = up;
    if (anim::absf(dot(x, up)) > best) {
        best = anim::absf(dot(x, up));
        hint = forward;
    }
    if (anim::absf(dot(x, side)) > best) hint = up;
    if (anim::absf(dot(x, hint)) > 1.0f - kSmall) hint = anim::absf(x.up) < 1.0f - kSmall ? up : forward;
    const Local y = normal(cross(hint, x));
    const Local z = cross(x, y);

    const Local step = {dot(delta, x), dot(delta, y), dot(delta, z)};
    const Local world = {dot(target, x), dot(target, y), dot(target, z)};
    const float distance = size(total);
    Local out = {0.0f, 0.0f, 0.0f};
    if (world.fwd != 0.0f) {
        // Scale along the motion, then shear toward the target. 5.9 builds the
        // matrices from two angles; their tangents cancel to these ratios.
        const float along = step.fwd / distance;
        out = Local{along * world.fwd, step.side + along * world.side, step.up + along * world.up};
    } else if (size(world) > 0.0f) {
        out = scaled(normal(world), size(world) / distance * size(step));
    }
    return Local{x.fwd * out.fwd + y.fwd * out.side + z.fwd * out.up,
                 x.side * out.fwd + y.side * out.side + z.side * out.up,
                 x.up * out.fwd + y.up * out.side + z.up * out.up};
}

ages_quat slerp(ages_quat a, ages_quat b, float t)
{
    float c = anim::quat_dot(a, b);
    if (c < 0.0f) b = anim::quat_negate(b), c = -c;
    float wa = 1.0f - t, wb = t;
    if (c < 0.9995f) {
        const float angle = anim::det_acos(c);
        float s, sa, sb, unused;
        dmath::sincos(angle, &s, &unused);
        dmath::sincos((1.0f - t) * angle, &sa, &unused);
        dmath::sincos(t * angle, &sb, &unused);
        wa = sa / s, wb = sb / s;
    }
    return dmath::quat_normalize(ages_quat{wa * a.x + wb * b.x,    // AGES-AXIS-OK: quaternion interpolation
                                           wa * a.y + wb * b.y,    // AGES-AXIS-OK: quaternion interpolation
                                           wa * a.z + wb * b.z,    // AGES-AXIS-OK: quaternion interpolation
                                           wa * a.w + wb * b.w});
}

float angle_between(ages_quat a, ages_quat b)
{
    const float c = anim::absf(anim::quat_dot(a, b));
    return 2.0f * anim::det_acos(c);
}

// `rate` radians further from `from` about up, toward the side `to` faces.
ages_quat step_toward(const Space& space, ages_quat from, ages_quat to, float angle)
{
    const ages_vec3 a = dmath::quat_rotate(from, space.forward());
    const ages_vec3 b = dmath::quat_rotate(to, space.forward());
    const float side = dmath::dot(dmath::cross(a, b), space.up()) < 0.0f ? -1.0f : 1.0f;
    return dmath::quat_mul(dmath::quat_axis_angle(space.up(), angle * side), from);
}

// The rotation about up that turns forward to face from `from` toward `to`.
ages_quat facing(const Space& space, ages_vec3 from, ages_vec3 to, ages_quat fallback)
{
    const ages_vec3 dir = normal_or_zero(space.horizontal(dmath::sub(to, from)));
    if (dmath::length_sq(dir) == 0.0f) return fallback;
    const float c = dmath::dot(space.forward(), dir);
    const float s = dmath::dot(dmath::cross(space.forward(), dir), space.up());
    return dmath::quat_axis_angle(space.up(), dmath::atan2(s, c));
}

// WarpRotation.
ages_quat warp_rotation(const Modifier& m, const Window& w, const anim::ClipView& clip, const Space& space,
                        const Transform& world, const Playback& p, ages_quat delta, ages_quat total)
{
    ages_quat wanted = m.target.rot;
    if (w.flags & AGES_WARP_FLAG_ROTATE_FACING) wanted = facing(space, world.t, m.target.pos, world.q);
    ages_quat remaining = dmath::quat_identity();
    if (w.flags & AGES_WARP_FLAG_SUBTRACT_REMAINING) remaining = clip.root_motion(w.end, clip.duration, 0).q;
    const ages_quat target =
        dmath::quat_mul(dmath::quat_conjugate(world.q), dmath::quat_mul(wanted, dmath::quat_conjugate(remaining)));

    // Clip time covered inside the window: 5.9's dt * play rate in steady play,
    // and exact on the last frame.
    const float step = anim::maxf(anim::minf(p.time, w.end) - p.prev, 0.0f);
    const float max_step = w.max_rotation_rate > 0.0f ? step * w.max_rotation_rate : 0.0f;
    ages_quat now;
    if (w.flags & AGES_WARP_FLAG_ROTATE_CONSTANT) {
        // 5.9 composes this step without the animation's own rotation, which
        // is only right when it has none; here the step starts from `total`.
        now = max_step <= 0.0f || angle_between(total, target) <= max_step
                  ? target
                  : step_toward(space, total, target, max_step);
    } else {
        const float left = (w.end - p.prev) * w.rotation_time_multiplier;
        const float alpha = left > kSmall ? anim::clampf(step / left, 0.0f, 1.0f) : 1.0f;
        now = slerp(total, target, alpha);
        if ((w.flags & AGES_WARP_FLAG_ROTATE_CLAMPED) && max_step > 0.0f && angle_between(total, now) > max_step)
            now = step_toward(space, total, target, max_step);
    }
    ages_quat correction = dmath::quat_mul(now, dmath::quat_conjugate(total));
    if (anim::absf(correction.w) > 1.0f - 1.0e-9f) correction = dmath::quat_identity();
    return dmath::quat_normalize(dmath::quat_mul(correction, delta));
}

}  // namespace

bool window_of(const ages_clip_event& event, Window* out)
{
    if (event.kind != AGES_CLIP_EVENT_WARP || !(event.end_time > event.start_time)) return false;
    Window w = {};
    w.start = event.start_time;
    w.end = event.end_time;
    w.name_id = event.name_id;
    const float mode = event.params[0], bits = event.params[1];
    w.mode = mode >= 0.0f && mode < 16.0f ? int32_t(mode) : AGES_WARP_MODE_SKEW;
    w.flags = bits >= 1.0f && bits < 16777216.0f ? uint32_t(bits) : 0u;
    // A zero field means the default.
    if (!w.flags)
        w.flags = AGES_WARP_FLAG_TRANSLATION | AGES_WARP_FLAG_IGNORE_VERTICAL | AGES_WARP_FLAG_TO_FEET |
                  AGES_WARP_FLAG_ROTATION;
    const float third = event.params[2];
    const float value = third > 0.0f && third <= 1000.0f ? third : 1.0f;
    w.rotation_time_multiplier = value;
    w.translation_scale = value;
    const float rate = event.params[3];
    w.max_rotation_rate = rate > 0.0f && rate <= 1.0e6f ? rate : 0.0f;
    *out = w;
    return true;
}

void update(Modifier& m, const Window& w, const Playback& p)
{
    if (p.prev >= w.end) {
        m.state = kRemoved;
        return;
    }
    // Jumped out of the window other than by playing out of it.
    if (m.state == kActive && (p.time > w.end || p.time < w.start) &&
        anim::absf(anim::absf((p.time - p.prev) - p.step)) > kSmall) {
        m.state = kRemoved;
        return;
    }
    if (p.prev >= w.start && p.prev < w.end && m.state == kWaiting) m.state = kActive;
}

void update_target(Modifier& m, const Window& w, const Playback& p, const ages_warp_target* target,
                   const Transform& world)
{
    if (m.state != kActive || w.mode == AGES_WARP_MODE_SCALE) return;
    if (!target) {
        m.state = kDisabled;
        return;
    }
    ages_transform now = target->world;
    if (!(target->flags & AGES_WARP_TARGET_FOLLOW)) {
        if (!m.has_window_start) {
            m.window_start_target = now;
            m.has_window_start = 1;
        }
        now = m.window_start_target;
    }
    now.rot = dmath::quat_normalize(now.rot);
    const bool changed = !m.has_target || dmath::distance_sq(m.target.pos, now.pos) > 0.0f ||
                         anim::absf(anim::quat_dot(m.target.rot, now.rot)) < 1.0f - 1.0e-7f;
    if (changed) {
        m.target = now;
        m.has_target = 1;
        m.actual_start = p.prev;
        m.start_transform = world.to_ages();
    }
}

Transform process(const Modifier& m, const Window& w, const anim::ClipView& clip, const Space& space,
                  const Transform& world, const Playback& p, const Transform& motion)
{
    if (m.state != kActive || !(p.time > p.prev)) return motion;
    Transform out = motion;
    if (w.mode == AGES_WARP_MODE_SCALE) {
        out.t = dmath::scale(motion.t, w.translation_scale);
        return out;
    }
    if (w.mode != AGES_WARP_MODE_SKEW || !m.has_target) return motion;

    const Transform total = clip.root_motion(p.prev, w.end, 0);
    const Transform delta = clip.root_motion(p.prev, anim::minf(p.time, w.end), 0);
    const Transform extra = p.time > w.end ? clip.root_motion(w.end, p.time, 0) : Transform::identity();
    const bool flat = (w.flags & AGES_WARP_FLAG_IGNORE_VERTICAL) != 0;
    const float tolerance = space.cm(2.0e-4f);

    if (w.flags & AGES_WARP_FLAG_TRANSLATION) {
        const ages_vec3 current = world.t;
        ages_vec3 goal = m.target.pos;
        if (flat) goal = dmath::add(space.horizontal(goal), dmath::sub(current, space.horizontal(current)));
        // With "ignore vertical" the animation's own vertical motion stays.
        const ages_vec3 kept = flat ? dmath::sub(delta.t, space.horizontal(delta.t)) : ages_vec3{0.0f, 0.0f, 0.0f};
        const ages_vec3 step = flat ? space.horizontal(delta.t) : delta.t;
        const ages_vec3 rest = flat ? space.horizontal(total.t) : total.t;

        if (length_of(clip.root_motion(w.start, w.end, 0).t) > tolerance) {
            if (length_of(step) > tolerance) {
                ages_vec3 local = dmath::quat_rotate(dmath::quat_conjugate(world.q), dmath::sub(goal, current));
                if (w.flags & AGES_WARP_FLAG_SUBTRACT_REMAINING)
                    local = dmath::sub(local, clip.root_motion(w.end, clip.duration, 0).t);
                if (flat) local = space.horizontal(local);
                const Local warped = skew_translation(to_local(space, step), to_local(space, rest),
                                                      to_local(space, local), space.cm(kSmall));
                out.t = dmath::add(dmath::add(from_local(space, warped), kept), extra.t);
            }
        } else {
            // No movement in the animation: add it.
            const ages_vec3 remaining = dmath::sub(goal, current);
            ages_vec3 added = {0.0f, 0.0f, 0.0f};
            if (length_of(remaining) > space.cm(kSmall)) {
                const float span = w.end - m.actual_start;
                const float alpha = span > kSmall ? anim::clampf((p.time - m.actual_start) / span, 0.0f, 1.0f) : 1.0f;
                ages_vec3 next = dmath::lerp(m.start_transform.pos, goal, alpha);
                if (flat) next = dmath::add(space.horizontal(next), dmath::sub(current, space.horizontal(current)));
                const float distance = length_of(dmath::sub(next, current));
                added = dmath::scale(
                    dmath::quat_rotate(dmath::quat_conjugate(world.q), normal_or_zero(remaining)), distance);
            }
            out.t = dmath::add(dmath::add(added, kept), extra.t);
        }
    }
    if (w.flags & AGES_WARP_FLAG_ROTATION)
        out.q = dmath::quat_normalize(
            dmath::quat_mul(extra.q, warp_rotation(m, w, clip, space, world, p, delta.q, total.q)));
    return out;
}

}  // namespace warp
}  // namespace motion
}  // namespace ages
