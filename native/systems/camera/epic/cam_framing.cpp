// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras/Private/Nodes/Framing/
//             {BaseFraming,DollyFraming,PanningFraming}CameraNode.cpp,
//           .../Private/Math/{CameraFramingZoneMath,CriticalDamper}.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Screen space here is the source's: 0..1, x right, y down. The node's ideal
// position is -0.5..0.5 with y up.
//
// Differences: targets are spheres (position, radius, weight) from the host, not
// actor bounds; the anticipation history holds 4 samples, not 10.
//
// Node state:
//   f[0-1]   framing offset: dolly right/up, or panning yaw/pitch
//   f[2-4]   world target       f[5-6]  screen target (anticipated)
//   f[7-8]   reframe damper x, x'
//   f[9]     engage/disengage time left     f[10] engage alpha
//   f[11]    screen speed of the target
//   f[14-22] up to 3 earlier screen samples {x, y, dt}, newest last
//   u[0]     0 dead zone, 1 soft zone, 2 hard zone
//   u[1]     started      u[2] history count      u[3] reframing

#include "ages/epic/ages_camera_epic.h"
#include "src/cam_math.h"

namespace dm = ages::dmath;
using ages::camera::absf;
using ages::camera::clampf;
using ages::camera::lerpf;

namespace {

constexpr float kIdealReached = 0.001f;
constexpr float kExtrapolationEpsilon = 0.001f;
constexpr float kMinDamping = 0.0001f;
constexpr float kRestEpsilon = 0.001f;
constexpr float kKindaSmall = 1e-4f;
constexpr uint32_t kDeadZone = 0, kSoftZone = 1, kHardZone = 2;
constexpr uint32_t kHistory = 3;

struct Point { float x, y; };

struct Zone {
    float l, t, r, b;
    bool contains(Point p) const { return p.x >= l && p.x <= r && p.y >= t && p.y <= b; }
    void clamp_unit()
    {
        l = clampf(l, 0.0f, 1.0f);
        t = clampf(t, 0.0f, 1.0f);
        r = clampf(r, 0.0f, 1.0f);
        b = clampf(b, 0.0f, 1.0f);
        if (r < l) r = l;
        if (b < t) b = t;
    }
    void clamp_around(float l2, float t2, float r2, float b2)
    {
        l = clampf(l, 0.0f, l2);
        t = clampf(t, 0.0f, t2);
        r = clampf(r, r2, 1.0f);
        b = clampf(b, b2, 1.0f);
    }
    // The nearest boundary crossing of the ray from `o` along `d`.
    Point intersect(Point o, Point d) const
    {
        float best = -1.0f;
        const auto side = [&](float t_hit, float other, float lo, float hi) {
            if (t_hit >= 0.0f && other >= lo - 1e-5f && other <= hi + 1e-5f && (best < 0.0f || t_hit < best)) best = t_hit;
        };
        if (d.x != 0.0f) {
            const float a = (l - o.x) / d.x, c = (r - o.x) / d.x;
            side(a, o.y + d.y * a, t, b);
            side(c, o.y + d.y * c, t, b);
        }
        if (d.y != 0.0f) {
            const float a = (t - o.y) / d.y, c = (b - o.y) / d.y;
            side(a, o.x + d.x * a, l, r);
            side(c, o.x + d.x * c, l, r);
        }
        if (best < 0.0f) return o;
        return Point{o.x + d.x * best, o.y + d.y * best};
    }
};

struct Zones { Point ideal; Zone dead, soft; };

Zones zones_of(const ages_camera_node* node)
{
    const float* p = node->p;
    Zones z;
    z.ideal = Point{clampf(0.5f + p[0], 0.0f, 1.0f), clampf(0.5f - p[1], 0.0f, 1.0f)};
    z.dead = Zone{z.ideal.x - p[2], z.ideal.y - p[3], z.ideal.x + p[4], z.ideal.y + p[5]};
    z.dead.clamp_unit();
    z.soft = Zone{p[6], p[7], 1.0f - p[8], 1.0f - p[9]};
    z.soft.clamp_unit();
    // Soft contains dead, dead contains the ideal point.
    z.dead.clamp_around(z.ideal.x, z.ideal.y, z.ideal.x, z.ideal.y);
    z.soft.clamp_around(z.dead.l, z.dead.t, z.dead.r, z.dead.b);
    return z;
}

struct View {
    ages_vec3 position, right, up, forward;
    float tx, ty;  // tangents of the half angles

    void camera_space(ages_vec3 world, float* r, float* u, float* f) const
    {
        const ages_vec3 rel = dm::sub(world, position);
        *r = dm::dot(rel, right);
        *u = dm::dot(rel, up);
        *f = dm::dot(rel, forward);
    }
    Point project(ages_vec3 world, float* depth) const
    {
        float r, u, f;
        camera_space(world, &r, &u, &f);
        if (depth) *depth = f;
        const float d = f > 1e-3f ? f : 1e-3f;  // behind the camera: pushed to an edge
        return Point{clampf(0.5f + r / (d * 2.0f * tx), 0.0f, 1.0f), clampf(0.5f - u / (d * 2.0f * ty), 0.0f, 1.0f)};
    }
    // Camera-space direction through a screen point, with forward = 1.
    Point slope(Point s) const { return Point{(s.x - 0.5f) * 2.0f * tx, (0.5f - s.y) * 2.0f * ty}; }
};

View view_of(const ages_space* space, const ages_camera_pose& pose, float aspect)
{
    View v;
    v.position = pose.position;
    v.right = dm::quat_rotate(pose.rotation, space->right);
    v.up = dm::quat_rotate(pose.rotation, space->up);
    v.forward = dm::quat_rotate(pose.rotation, space->forward);
    float s, c;
    dm::sincos(clampf(pose.fov_y, 0.01f, 3.0f) * 0.5f, &s, &c);
    v.ty = s / c;
    v.tx = v.ty * (aspect > 0.0f ? aspect : 1.0f);
    return v;
}

ages_camera_pose shot(const ages_camera_node* node, const ages_space* space, const ages_camera_pose& base, float x, float y)
{
    ages_camera_pose out = base;
    if (node->type == AGES_CAMERA_NODE_FRAMING_DOLLY) {
        out.position = dm::add(base.position, ages_camera_epic_to_host(space, base.rotation, ages_vec3{x, y, 0.0f}));
    } else {
        out.rotation = dm::quat_normalize(
            dm::quat_mul(base.rotation, ages_camera_epic_quat_from_rotation(space, ages_vec3{x, y, 0.0f})));
    }
    return out;
}

// The weighted target position and radius; the pivot when there are no targets.
bool world_target(const ages_camera_epic_context* context, ages_vec3* out, float* out_radius)
{
    ages_vec3 sum = {0.0f, 0.0f, 0.0f};
    float weights = 0.0f, radius = 0.0f;
    for (uint32_t i = 0; i < context->target_count; ++i) {
        const ages_camera_target& t = context->targets[i];
        if (!(t.weight > 0.0f)) continue;
        sum = dm::add(sum, dm::scale(t.position, t.weight));
        radius += t.radius * t.weight;
        weights += t.weight;
    }
    if (weights > 0.0f) {
        *out = dm::scale(sum, 1.0f / weights);
        *out_radius = radius / weights;
        return true;
    }
    *out = context->pivot.pos;
    *out_radius = 0.0f;
    return false;
}

}  // namespace

extern "C" void ages_camera_epic_run_framing(const ages_camera_node* node, ages_camera_epic_node_context* nc,
                                             ages_camera_epic_node_state* state, ages_camera_pose* pose)
{
    if (!nc->context) return;
    float* f = state->f;
    uint32_t* u = state->u;
    const float* p = node->p;
    const bool dolly = node->type == AGES_CAMERA_NODE_FRAMING_DOLLY;
    const bool first = !u[1] || (nc->flags & (AGES_CAMERA_EPIC_FIRST_FRAME | AGES_CAMERA_EPIC_CUT)) != 0;
    const bool init_ideal = (node->flags & AGES_CAMERA_FRAMING_INIT_IDEAL) != 0;
    const float dt = nc->dt;
    const Zones z = zones_of(node);

    ages_vec3 target;
    float radius;
    world_target(nc->context, &target, &radius);

    if (first) {
        *state = ages_camera_epic_node_state{};
        u[1] = 1;
        if (init_ideal) {  // start dead on the target
            const View v = view_of(nc->space, *pose, nc->aspect);
            float r, up, fwd;
            v.camera_space(target, &r, &up, &fwd);
            if (dolly) {
                f[0] = r;
                f[1] = up;
            } else if (r * r + up * up + fwd * fwd > 1e-8f) {
                f[0] = dm::atan2(r, fwd);
                f[1] = dm::atan2(up, dm::sqrt(r * r + fwd * fwd));
            }
        }
        f[2] = target.x;
        f[3] = target.y;
        f[4] = target.z;
    }

    // Where the target is, seen from last frame's framing.
    const View view = view_of(nc->space, shot(node, nc->space, *pose, f[0], f[1]), nc->aspect);
    float depth;
    const Point raw = view.project(target, &depth);
    const float distance = dm::distance(view.position, target);

    Point screen = raw;
    const float anticipation = p[14];
    if (anticipation > 0.0f) {
        if (dt <= 0.0f && !first) {
            screen = Point{f[5], f[6]};
        } else {
            uint32_t count = u[2] > kHistory ? kHistory : u[2];
            Point sum = {0.0f, 0.0f};
            for (uint32_t i = 0; i < count; ++i) {
                const float* a = &f[14 + 3 * i];
                const bool newest = i + 1 == count;
                const float nx = newest ? raw.x : a[3], ny = newest ? raw.y : a[4], ndt = newest ? dt : a[5];
                if (ndt > 0.0f) {
                    sum.x += (nx - a[0]) / ndt;
                    sum.y += (ny - a[1]) / ndt;
                }
            }
            sum.x /= float(count + 1);
            sum.y /= float(count + 1);
            if (dm::sqrt(sum.x * sum.x + sum.y * sum.y) >= kExtrapolationEpsilon)
                screen = Point{raw.x + sum.x * anticipation, raw.y + sum.y * anticipation};
            if (count == kHistory) {
                for (uint32_t i = 0; i + 3 < 3 * kHistory; ++i) f[14 + i] = f[14 + i + 3];
                --count;
            }
            f[14 + 3 * count] = raw.x;
            f[15 + 3 * count] = raw.y;
            f[16 + 3 * count] = dt;
            u[2] = count + 1;
        }
    }

    if (dt > 0.0f) {
        const Point old = view.project(ages_vec3{f[2], f[3], f[4]}, nullptr);
        f[11] = dm::sqrt((raw.x - old.x) * (raw.x - old.x) + (raw.y - old.y) * (raw.y - old.y)) / dt;
    }
    f[2] = target.x;
    f[3] = target.y;
    f[4] = target.z;
    f[5] = screen.x;
    f[6] = screen.y;

    // Effective dead zone: the part of it that holds as much of the target's bounds as possible.
    const float d = depth > 1e-3f ? depth : 1e-3f;
    const float half_x = radius / (d * 2.0f * view.tx), half_y = radius / (d * 2.0f * view.ty);
    Zone effective = {z.dead.l + half_x, z.dead.t + half_y, z.dead.r - half_x, z.dead.b - half_y};
    effective.clamp_around(z.ideal.x - kKindaSmall, z.ideal.y - kKindaSmall, z.ideal.x + kKindaSmall, z.ideal.y + kKindaSmall);

    // Damping factor between the low and the normal one, by how far out the target is.
    float damping_alpha = 1.0f;
    if (p[11] > 0.0f) {
        Point dir = {screen.x - z.ideal.x, screen.y - z.ideal.y};
        const float length = dm::sqrt(dir.x * dir.x + dir.y * dir.y);
        damping_alpha = 0.0f;
        if (length > 0.0f) {
            dir = Point{dir.x / length, dir.y / length};
            const Point near = z.dead.intersect(z.ideal, dir), far = z.soft.intersect(z.ideal, dir);
            const float to_current = dm::sqrt((screen.x - near.x) * (screen.x - near.x) + (screen.y - near.y) * (screen.y - near.y));
            const float to_edge = dm::sqrt((far.x - near.x) * (far.x - near.x) + (far.y - near.y) * (far.y - near.y));
            damping_alpha = to_edge > 0.0f ? clampf(to_current / to_edge, 0.0f, 1.0f) : 1.0f;
        }
    }

    // Engage / disengage state machine.
    const float reengage = p[12], disengage = p[13];
    float& left = f[9];
    float& alpha = f[10];
    if (!z.soft.contains(screen)) {
        u[0] = kHardZone;
        left = 0.0f;
        alpha = 1.0f;
        u[3] = 1;
    } else if (!effective.contains(screen) || f[11] > kRestEpsilon) {
        const bool was_dead = u[0] == kDeadZone;
        u[0] = kSoftZone;
        if (was_dead) {
            left = (left > 0.0f && disengage > 0.0f) ? (1.0f - clampf(left / disengage, 0.0f, 1.0f)) * reengage : reengage;
        }
        if (left > 0.0f) {
            left = left > dt ? left - dt : 0.0f;
            alpha = reengage > 0.0f ? 1.0f - clampf(left / reengage, 0.0f, 1.0f) : 1.0f;
        } else {
            alpha = 1.0f;
        }
        u[3] = 1;
    } else {
        const bool was_soft = u[0] == kSoftZone;
        u[0] = kDeadZone;
        if (was_soft) {
            left = (left > 0.0f && reengage > 0.0f) ? (1.0f - clampf(left / reengage, 0.0f, 1.0f)) * disengage : disengage;
        }
        if (left > 0.0f) {
            left = left > dt ? left - dt : 0.0f;
            alpha = disengage > 0.0f ? clampf(left / disengage, 0.0f, 1.0f) : 0.0f;
        } else {
            alpha = 0.0f;
        }
        u[3] = alpha > 0.0f;
    }

    // The screen position wanted this frame.
    Point desired = screen;
    bool correct = false;
    if (first && init_ideal) {
        desired = z.ideal;
        correct = true;
    } else if (u[3] || (absf(f[8]) > kIdealReached && alpha > 0.0f)) {
        Point from = screen;
        if (u[0] == kHardZone)  // straight back to the soft zone's edge, then damp from there
            from = z.soft.intersect(screen, Point{z.ideal.x - screen.x, z.ideal.y - screen.y});
        const Point to_target = {from.x - z.ideal.x, from.y - z.ideal.y};
        const float to_go = dm::sqrt(to_target.x * to_target.x + to_target.y * to_target.y);
        float w0 = p[11] > 0.0f ? lerpf(p[11], p[10], damping_alpha) : p[10];
        if (w0 < kMinDamping) w0 = kMinDamping;
        if (dt != 0.0f) ages_camera_epic_critical_damper(w0, &f[7], &f[8], to_go - f[7], dt);
        const float smooth = alpha * alpha * (3.0f - 2.0f * alpha);
        const float next = lerpf(to_go, f[7], smooth);
        desired = to_go != 0.0f ? Point{z.ideal.x + to_target.x / to_go * next, z.ideal.y + to_target.y / to_go * next}
                                : z.ideal;
        correct = true;
    }

    if (correct) {
        const Point now = view.slope(screen), want = view.slope(desired);
        float dx = 0.0f, dy = 0.0f;
        if (dolly) {  // move sideways and up only, keeping the target's depth
            float r, up, fwd;
            view.camera_space(target, &r, &up, &fwd);
            dx = fwd * (now.x - want.x);
            dy = fwd * (now.y - want.y);
        } else {
            dx = dm::atan2(now.x, 1.0f) - dm::atan2(want.x, 1.0f);
            dy = dm::atan2(now.y, dm::sqrt(now.x * now.x + 1.0f)) - dm::atan2(want.y, dm::sqrt(want.x * want.x + 1.0f));
        }
        if (node->flags & AGES_CAMERA_FRAMING_LATERAL) f[0] += dx;
        if (node->flags & AGES_CAMERA_FRAMING_VERTICAL) f[1] += dy;
    }

    *pose = shot(node, nc->space, *pose, f[0], f[1]);
    pose->target_distance = distance;
}

extern "C" void ages_camera_epic_framing_debug(const ages_camera_node* node, const ages_camera_epic_node_state* state,
                                               ages_camera_debug_framing* out)
{
    const Zones z = zones_of(node);
    out->target_x = state->f[5] - 0.5f;
    out->target_y = 0.5f - state->f[6];
    out->ideal_x = z.ideal.x - 0.5f;
    out->ideal_y = 0.5f - z.ideal.y;
    // Margins from the screen edges, {left, top, right, bottom}.
    const Zone* zone[2] = {&z.dead, &z.soft};
    float* dst[2] = {out->dead_zone, out->soft_zone};
    for (int i = 0; i < 2; ++i) {
        dst[i][0] = zone[i]->l;
        dst[i][1] = zone[i]->t;
        dst[i][2] = 1.0f - zone[i]->r;
        dst[i][3] = 1.0f - zone[i]->b;
    }
}
