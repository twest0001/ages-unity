// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/FX/Niagara/Shaders/Private/Stateless/NiagaraStatelessSimulationDefault.usf,
//   Template/GenerateCS_PostModules.ush, NiagaraStatelessCommon.ush,
//   Modules/NiagaraStatelessModule_{InitializeParticle,ShapeLocation,SolveVelocitiesAndForces,ScaleColor,
//   ScaleSpriteSize,ScaleSpriteSizeBySpeed,ScaleMeshSize,SpriteRotationRate,MeshRotationRate,
//   SubUVAnimation}.ush,
//   Engine/Plugins/FX/Niagara/Shaders/Shared/NiagaraStatelessDefinitions.h,
//   Engine/Plugins/FX/Niagara/Source/Niagara/Private/Stateless/Modules/NiagaraStatelessModule_SolveVelocitiesAndForces.cpp
//   (the cone angle range)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// CPU simulation of analytic particles. The HLSL twin must keep the same module
// seeds, call offsets and arithmetic:
//   module seed 0 lifetime(call 0), probability(call 2)
//   1 initialize: color(1) size(3) rotation(4) mesh scale(5)
//   3 shape: calls 0, 1
//   10 solve: mass(0) drag(1) velocity(2) acceleration(4) cone angle(5)
//      cone turn(6) cone speed(7) point fallback(8) point speed(9)
//   16 mesh rotation rate(0)    24 sprite rotation rate(0)    25 flipbook(0)

#include "ages/core/dmath.hpp"
#include "ages/vfx_kernel.h"
#include "ages/vfx_random.h"

namespace {

namespace dm = ::ages::dmath;

struct Rand4 {
    float x, y, z, w;
    uint32_t u;  // raw first word
};

struct Seeds {
    uint32_t emitter, id;
    Rand4 get(uint32_t module, uint32_t call) const
    {
        uint32_t v[4] = {7123u + call, emitter, 3581u + id, 6405u + module};
        ages_vfx_pcg4d(v);
        return Rand4{ages_vfx_unorm(v[0]), ages_vfx_unorm(v[1]), ages_vfx_unorm(v[2]), ages_vfx_unorm(v[3]), v[0]};
    }
};

float mix(float lo, float hi, float r) { return lo + (hi - lo) * r; }

ages_vec3 mix3(const float lo[3], const float hi[3], const Rand4& r)
{
    return dm::v3(mix(lo[0], hi[0], r.x), mix(lo[1], hi[1], r.y), mix(lo[2], hi[2], r.z));
}

ages_vec3 vec(const float v[3]) { return dm::v3(v[0], v[1], v[2]); }

ages_vec3 rotate(ages_quat q, ages_vec3 v)
{
    const ages_vec3 u = dm::v3(q.x, q.y, q.z);
    const ages_vec3 t = dm::scale(dm::cross(u, v), 2.0f);
    return dm::add(dm::add(v, dm::scale(t, q.w)), dm::cross(u, t));
}

// Two unit vectors that complete `axis` (unit) to an orthonormal basis.
void basis(ages_vec3 axis, ages_vec3* a, ages_vec3* b)
{
    const ages_vec3 other = __builtin_fabsf(axis.x) < 0.9f ? dm::v3(1.0f, 0.0f, 0.0f) : dm::v3(0.0f, 1.0f, 0.0f);
    *a = dm::normalize(dm::cross(other, axis), dm::v3(0.0f, 0.0f, 1.0f));
    *b = dm::cross(axis, *a);
}

ages_vec3 unit_random(const Rand4& r)
{
    return dm::normalize(dm::v3(r.x - 0.5f, r.y - 0.5f, r.z - 0.5f), dm::v3(1.0f, 0.0f, 0.0f));
}

ages_vec3 shape_location(const ages_vfx_shape& s, const Seeds& seeds)
{
    const bool surface = (s.flags & AGES_VFX_SHAPE_SURFACE_ONLY) != 0;
    ages_vec3 p = dm::v3(0.0f, 0.0f, 0.0f);
    if (s.type == AGES_VFX_SHAPE_SPHERE) {
        const float radius = surface ? s.size[0] : s.size[0] * seeds.get(3, 1).x;
        p = dm::scale(unit_random(seeds.get(3, 0)), radius);
    } else if (s.type == AGES_VFX_SHAPE_BOX) {
        const Rand4 r = seeds.get(3, 0);
        float c[3] = {r.x - 0.5f, r.y - 0.5f, r.z - 0.5f};
        if (surface) {
            const uint32_t face = seeds.get(3, 1).u % 6u;
            c[face / 2] = (face & 1u) ? -0.5f : 0.5f;
        }
        p = dm::v3(2.0f * s.size[0] * c[0], 2.0f * s.size[1] * c[1], 2.0f * s.size[2] * c[2]);
    } else if (s.type == AGES_VFX_SHAPE_CYLINDER) {
        const Rand4 r = seeds.get(3, 0);
        const ages_vec3 axis = dm::normalize(vec(s.axis), dm::v3(0.0f, 1.0f, 0.0f));
        ages_vec3 a, b;
        basis(axis, &a, &b);
        const float radius = s.size[0], half = s.size[1];
        float radial = radius * r.z;
        float along = r.w * 2.0f * half - half;
        if (surface) {
            const uint32_t edge = seeds.get(3, 1).u & 3u;  // 0, 1 the caps; 2, 3 the side
            if (edge == 0u) along = -half;
            if (edge == 1u) along = half;
            if (edge >= 2u) radial = radius;
        }
        float x = r.x - 0.5f, y = r.y - 0.5f;
        const float len = dm::sqrt(x * x + y * y);
        if (len > 1e-6f) {
            x /= len;
            y /= len;
        } else {
            x = 1.0f;
            y = 0.0f;
        }
        p = dm::add(dm::add(dm::scale(a, x * radial), dm::scale(b, y * radial)), dm::scale(axis, along));
    } else if (s.type == AGES_VFX_SHAPE_RING) {
        const ages_vec3 axis = dm::normalize(vec(s.axis), dm::v3(0.0f, 1.0f, 0.0f));
        ages_vec3 a, b;
        basis(axis, &a, &b);
        const float radius = surface ? s.size[0] : mix(s.size[1], s.size[0], seeds.get(3, 0).x);
        float sn, cs;
        dm::sincos(seeds.get(3, 1).x * dm::kTwoPi, &sn, &cs);
        p = dm::add(dm::scale(a, cs * radius), dm::scale(b, sn * radius));
    }
    return dm::add(p, vec(s.offset));
}

// Motion under constant acceleration with linear drag toward the wind-driven
// terminal velocity. `v` is the velocity at age 0.
void solve(ages_vec3 v, ages_vec3 wind, ages_vec3 a, float drag, float age, ages_vec3* position, ages_vec3* velocity)
{
    if (drag > 0.0001f) {
        const ages_vec3 terminal = dm::add(dm::scale(a, 1.0f / drag), wind);
        const ages_vec3 rest = dm::sub(v, terminal);
        const float decay = __builtin_expf(-(age * drag));
        const float lambda = (1.0f - decay) / drag;
        *position = dm::add(*position, dm::add(dm::scale(rest, lambda), dm::scale(terminal, age)));
        *velocity = dm::add(dm::scale(rest, decay), terminal);
    } else {
        const ages_vec3 v0 = dm::add(v, wind);
        *position = dm::add(*position, dm::add(dm::scale(v0, age), dm::scale(a, 0.5f * age * age)));
        *velocity = dm::add(v0, dm::scale(a, age));
    }
}

void sample_curve(const ages_vfx_curve& c, float x, float out[4])
{
    const float f = (x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f) * float(AGES_VFX_CURVE_SAMPLES - 1);
    uint32_t i = uint32_t(f);
    if (i > AGES_VFX_CURVE_SAMPLES - 2) i = AGES_VFX_CURVE_SAMPLES - 2;
    const float t = f - float(i);
    for (int k = 0; k < 4; ++k) out[k] = mix(c.rgba[i * 4 + k], c.rgba[(i + 1) * 4 + k], t);
}

float safe_div(float a, float b) { return b != 0.0f ? a / b : 0.0f; }

ages_quat about(int axis, float angle)
{
    float s, c;
    dm::sincos(0.5f * angle, &s, &c);
    return ages_quat{axis == 0 ? s : 0.0f, axis == 1 ? s : 0.0f, axis == 2 ? s : 0.0f, c};
}

// One slot. False if it holds no live particle.
bool simulate(const ages_vfx_emitter_desc& d, const ages_vfx_curve* curves, const ages_vfx_batch_constants& c,
              const ages_vfx_spawn_group& g, uint32_t index, ages_vfx_particle* out)
{
    const float age = g.age_first - float(index) * g.interval;
    if (!(age >= 0.0f)) return false;
    const Seeds seeds = {c.seed, g.id_first + index};
    if (!(seeds.get(0, 2).x < g.probability)) return false;
    const float lifetime = mix(g.lifetime_min, g.lifetime_max, seeds.get(0, 0).x);
    if (!(lifetime > 0.0f) || age >= lifetime) return false;
    const float normalized = age / lifetime;

    // initialize
    Rand4 color_r = seeds.get(1, 1);
    if (d.flags & AGES_VFX_EMITTER_UNIFORM_COLOR) color_r.y = color_r.z = color_r.w = color_r.x;
    float color[4] = {mix(d.color_min[0], d.color_max[0], color_r.x), mix(d.color_min[1], d.color_max[1], color_r.y),
                      mix(d.color_min[2], d.color_max[2], color_r.z), mix(d.color_min[3], d.color_max[3], color_r.w)};
    const Rand4 size_r = seeds.get(1, 3);
    const bool uniform_size = (d.flags & AGES_VFX_EMITTER_UNIFORM_SIZE) != 0;
    float size[2] = {mix(d.size_min[0], d.size_max[0], size_r.x),
                     mix(d.size_min[1], d.size_max[1], uniform_size ? size_r.x : size_r.y)};
    float roll_angle = mix(d.rotation_min, d.rotation_max, seeds.get(1, 4).x);
    const Rand4 scale_r = seeds.get(1, 5);
    const bool uniform_scale = (d.flags & AGES_VFX_EMITTER_UNIFORM_MESH_SCALE) != 0;
    float mesh_scale[3];
    for (int i = 0; i < 3; ++i) {
        const float r = uniform_scale ? scale_r.x : (i == 0 ? scale_r.x : (i == 1 ? scale_r.y : scale_r.z));
        mesh_scale[i] = mix(d.mesh_scale_min[i], d.mesh_scale_max[i], r);
    }

    // shape location
    ages_vec3 position = shape_location(d.shape, seeds);

    // velocities and forces, in the instance's frame
    const ages_quat rotation = {c.rotation[0], c.rotation[1], c.rotation[2], c.rotation[3]};
    const ages_quat inverse = {-rotation.x, -rotation.y, -rotation.z, rotation.w};
    ages_vec3 gravity = rotate(inverse, vec(d.gravity));
    ages_vec3 wind = rotate(inverse, dm::scale(vec(c.wind), d.wind_scale));
    gravity = dm::v3(safe_div(gravity.x, c.scale[0]), safe_div(gravity.y, c.scale[1]), safe_div(gravity.z, c.scale[2]));
    wind = dm::v3(safe_div(wind.x, c.scale[0]), safe_div(wind.y, c.scale[1]), safe_div(wind.z, c.scale[2]));

    const float mass = mix(d.mass_min, d.mass_max, seeds.get(10, 0).x);
    const float drag = mix(d.drag_min, d.drag_max, seeds.get(10, 1).x);
    ages_vec3 v = mix3(d.velocity_min, d.velocity_max, seeds.get(10, 2));
    ages_vec3 acceleration = dm::scale(mix3(d.acceleration_min, d.acceleration_max, seeds.get(10, 4)),
                                       1.0f / (mass > 0.0001f ? mass : 0.0001f));
    acceleration = dm::add(acceleration, gravity);

    if (d.flags & AGES_VFX_EMITTER_CONE_VELOCITY) {
        const float angle = mix(d.cone_inner_angle, d.cone_angle, seeds.get(10, 5).x);
        float sa, ca, sr, cr;
        dm::sincos(angle, &sa, &ca);
        dm::sincos(seeds.get(10, 6).x * dm::kTwoPi, &sr, &cr);
        const ages_vec3 axis = dm::normalize(vec(d.cone_axis), dm::v3(0.0f, 1.0f, 0.0f));
        ages_vec3 a, b;
        basis(axis, &a, &b);
        const ages_vec3 dir = dm::add(dm::add(dm::scale(a, cr * sa), dm::scale(b, sr * sa)), dm::scale(axis, ca));
        float speed = mix(d.cone_speed_min, d.cone_speed_max, seeds.get(10, 7).x);
        if (d.cone_falloff > 0.0f) {
            const float along = ca > 0.0f ? (ca < 1.0f ? ca : 1.0f) : 0.0f;
            speed *= mix(1.0f, __builtin_powf(along, d.cone_falloff * 10.0f), d.cone_falloff);
        }
        v = dm::add(v, dm::scale(dir, speed));
    }
    if (d.flags & AGES_VFX_EMITTER_POINT_VELOCITY) {
        const ages_vec3 dir = dm::normalize(dm::sub(position, vec(d.point_origin)), unit_random(seeds.get(10, 8)));
        v = dm::add(v, dm::scale(dir, mix(d.point_speed_min, d.point_speed_max, seeds.get(10, 9).x)));
    }

    ages_vec3 velocity = v;
    solve(v, wind, acceleration, drag, age, &position, &velocity);

    // to world space
    const ages_vec3 instance_scale = vec(c.scale);
    position = dm::add(rotate(rotation, dm::mul(position, instance_scale)), vec(c.position));
    velocity = rotate(rotation, dm::mul(velocity, instance_scale));

    // mesh rotation rate
    const ages_vec3 spin =
        dm::scale(mix3(d.mesh_rotation_rate_min, d.mesh_rotation_rate_max, seeds.get(16, 0)), age);
    const ages_quat local = dm::quat_mul(about(2, spin.z), dm::quat_mul(about(1, spin.y), about(0, spin.x)));
    const ages_quat orientation = dm::quat_mul(rotation, local);

    // over life
    float curve[4];
    if (d.color_curve != AGES_VFX_NO_CURVE) {
        sample_curve(curves[d.color_curve], normalized, curve);
        for (int i = 0; i < 4; ++i) color[i] *= curve[i];
    }
    if (d.size_curve != AGES_VFX_NO_CURVE) {
        sample_curve(curves[d.size_curve], normalized, curve);
        size[0] *= curve[0];
        size[1] *= curve[1];
    }
    if (d.size_speed_curve != AGES_VFX_NO_CURVE) {
        const float range = d.size_speed_max - d.size_speed_min;
        sample_curve(curves[d.size_speed_curve],
                     range > 0.0f ? (dm::length(velocity) - d.size_speed_min) / range : 0.0f, curve);
        size[0] *= curve[0];
        size[1] *= curve[1];
    }
    if (d.mesh_scale_curve != AGES_VFX_NO_CURVE) {
        sample_curve(curves[d.mesh_scale_curve], normalized, curve);
        for (int i = 0; i < 3; ++i) mesh_scale[i] *= curve[i];
    }
    roll_angle += age * mix(d.rotation_rate_min, d.rotation_rate_max, seeds.get(24, 0).x);

    // flipbook
    const float frames = float(d.sub_images_x * d.sub_images_y);
    float t = (d.flags & AGES_VFX_EMITTER_RANDOM_START_FRAME) ? seeds.get(25, 0).x : 0.0f;
    if (d.sub_image_rate > 0.0f) {
        t += age * d.sub_image_rate / frames;
        t -= __builtin_floorf(t);
    } else {
        t += normalized;
        if (t > 1.0f) t = 1.0f;
    }
    float sub_image = t * frames;
    if (sub_image > frames - 0.001f) sub_image = frames - 0.001f;

    out->position[0] = position.x;
    out->position[1] = position.y;
    out->position[2] = position.z;
    out->normalized_age = normalized;
    out->velocity[0] = velocity.x;
    out->velocity[1] = velocity.y;
    out->velocity[2] = velocity.z;
    out->lifetime = lifetime;
    for (int i = 0; i < 4; ++i) out->color[i] = color[i];
    out->size[0] = size[0];
    out->size[1] = size[1];
    out->rotation = roll_angle;
    out->sub_image = sub_image;
    out->orientation[0] = orientation.x;
    out->orientation[1] = orientation.y;
    out->orientation[2] = orientation.z;
    out->orientation[3] = orientation.w;
    for (int i = 0; i < 3; ++i) out->mesh_scale[i] = mesh_scale[i];
    out->id = seeds.id;
    return true;
}

}  // namespace

uint32_t ages_vfx_kernel_simulate(const ages_vfx_emitter_desc* desc, const ages_vfx_curve* curves,
                                  const ages_vfx_batch_constants* constants, const ages_vfx_spawn_group* groups,
                                  uint32_t slot_begin, uint32_t slot_count, void* out, uint32_t stride)
{
    uint8_t* at = static_cast<uint8_t*>(out);
    uint32_t written = 0, g = 0;
    for (uint32_t n = 0; n < slot_count; ++n) {
        const uint32_t slot = slot_begin + n;
        while (g < constants->group_count && slot >= groups[g].slot_first + groups[g].slot_count) ++g;
        if (g == constants->group_count) break;
        ages_vfx_particle p;
        if (!simulate(*desc, curves, *constants, groups[g], slot - groups[g].slot_first, &p)) continue;
        __builtin_memcpy(at, &p, sizeof(p));
        at += stride;
        ++written;
    }
    return written;
}
