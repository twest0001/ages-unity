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
// GPU simulation of analytic particles, the twin of
// native/systems/vfx/epic/vfx_sim.cpp: same module seeds, call offsets, order
// and arithmetic.
//   module seed 0 lifetime(call 0), probability(call 2)
//   1 initialize: color(1) size(3) rotation(4) mesh scale(5)
//   3 shape: calls 0, 1
//   10 solve: mass(0) drag(1) velocity(2) acceleration(4) cone angle(5)
//      cone turn(6) cone speed(7) point fallback(8) point speed(9)
//   16 mesh rotation rate(0)    24 sprite rotation rate(0)    25 flipbook(0)
#ifndef AGES_VFX_SIMULATE_HLSL
#define AGES_VFX_SIMULATE_HLSL

#include "Packages/com.twest.ages.vfx/ShaderLibrary/ages_vfx_records.hlsl"
#include "Packages/com.twest.ages.vfx/ShaderLibrary/ages_vfx_random.hlsl"

#define AGES_VFX_TWO_PI 6.28318530717958647692

StructuredBuffer<AgesVfxEmitterDesc> _AgesVfxEmitters;
StructuredBuffer<float4> _AgesVfxCurves;
StructuredBuffer<AgesVfxSpawnGroup> _AgesVfxGroups;
StructuredBuffer<AgesVfxBatchConstants> _AgesVfxConstants;
RWStructuredBuffer<AgesVfxParticle> _AgesVfxOut;
uint _AgesVfxBatch;
uint _AgesVfxOutFirst;

struct AgesVfxSeeds
{
    uint emitter;
    uint id;
};

uint4 AgesVfxRaw(AgesVfxSeeds s, uint module, uint call)
{
    return AgesVfxPcg4d(uint4(7123u + call, s.emitter, 3581u + s.id, 6405u + module));
}

float4 AgesVfxRand(AgesVfxSeeds s, uint module, uint call)
{
    return AgesVfxUnorm(AgesVfxRaw(s, module, call));
}

float3 AgesVfxNormalize(float3 v, float3 fallback)
{
    float l = length(v);
    return l > 1e-12 ? v / l : fallback;
}

float3 AgesVfxRotate(float4 q, float3 v)
{
    float3 t = cross(q.xyz, v) * 2.0;
    return v + t * q.w + cross(q.xyz, t);
}

float4 AgesVfxQuatMul(float4 a, float4 b)
{
    return float4(a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                  a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                  a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                  a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z);
}

// Two unit vectors that complete `axis` (unit) to an orthonormal basis.
void AgesVfxBasis(float3 axis, out float3 a, out float3 b)
{
    float3 other = abs(axis.x) < 0.9 ? float3(1, 0, 0) : float3(0, 1, 0);
    a = AgesVfxNormalize(cross(other, axis), float3(0, 0, 1));
    b = cross(axis, a);
}

float3 AgesVfxUnitRandom(float4 r)
{
    return AgesVfxNormalize(r.xyz - 0.5, float3(1, 0, 0));
}

float3 AgesVfxShapeLocation(AgesVfxShape shape, AgesVfxSeeds seeds)
{
    bool surface = (shape.flags & AGES_VFX_SHAPE_SURFACE_ONLY) != 0u;
    float3 p = 0.0;
    if (shape.type == AGES_VFX_SHAPE_SPHERE)
    {
        float radius = surface ? shape.size.x : shape.size.x * AgesVfxRand(seeds, 3u, 1u).x;
        p = AgesVfxUnitRandom(AgesVfxRand(seeds, 3u, 0u)) * radius;
    }
    else if (shape.type == AGES_VFX_SHAPE_BOX)
    {
        float3 c = AgesVfxRand(seeds, 3u, 0u).xyz - 0.5;
        if (surface)
        {
            uint face = AgesVfxRaw(seeds, 3u, 1u).x % 6u;
            float edge = (face & 1u) != 0u ? -0.5 : 0.5;
            uint axisIndex = face / 2u;
            c = axisIndex == 0u ? float3(edge, c.y, c.z) : (axisIndex == 1u ? float3(c.x, edge, c.z) : float3(c.x, c.y, edge));
        }
        p = 2.0 * shape.size * c;
    }
    else if (shape.type == AGES_VFX_SHAPE_CYLINDER)
    {
        float4 r = AgesVfxRand(seeds, 3u, 0u);
        float3 axis = AgesVfxNormalize(shape.axis, float3(0, 1, 0));
        float3 a, b;
        AgesVfxBasis(axis, a, b);
        float radius = shape.size.x;
        float halfHeight = shape.size.y;
        float radial = radius * r.z;
        float along = r.w * 2.0 * halfHeight - halfHeight;
        if (surface)
        {
            uint edge = AgesVfxRaw(seeds, 3u, 1u).x & 3u; // 0, 1 the caps; 2, 3 the side
            if (edge == 0u) along = -halfHeight;
            if (edge == 1u) along = halfHeight;
            if (edge >= 2u) radial = radius;
        }
        float2 xy = r.xy - 0.5;
        float len = length(xy);
        xy = len > 1e-6 ? xy / len : float2(1, 0);
        p = a * (xy.x * radial) + b * (xy.y * radial) + axis * along;
    }
    else if (shape.type == AGES_VFX_SHAPE_RING)
    {
        float3 axis = AgesVfxNormalize(shape.axis, float3(0, 1, 0));
        float3 a, b;
        AgesVfxBasis(axis, a, b);
        float radius = surface ? shape.size.x : lerp(shape.size.y, shape.size.x, AgesVfxRand(seeds, 3u, 0u).x);
        float s, c;
        sincos(AgesVfxRand(seeds, 3u, 1u).x * AGES_VFX_TWO_PI, s, c);
        p = a * (c * radius) + b * (s * radius);
    }
    return p + shape.offset;
}

// Constant acceleration with linear drag toward the wind-driven terminal
// velocity. `v` is the velocity at age 0.
void AgesVfxSolve(float3 v, float3 wind, float3 a, float drag, float age, inout float3 position, out float3 velocity)
{
    if (drag > 0.0001)
    {
        float3 terminal = a / drag + wind;
        float3 rest = v - terminal;
        float decay = exp(-(age * drag));
        float lambda = (1.0 - decay) / drag;
        position += rest * lambda + terminal * age;
        velocity = rest * decay + terminal;
    }
    else
    {
        float3 v0 = v + wind;
        position += v0 * age + a * (0.5 * age * age);
        velocity = v0 + a * age;
    }
}

float4 AgesVfxSampleCurve(uint curve, float x)
{
    float f = saturate(x) * float(AGES_VFX_CURVE_SAMPLES - 1u);
    uint i = min(uint(f), AGES_VFX_CURVE_SAMPLES - 2u);
    uint first = curve * AGES_VFX_CURVE_SAMPLES + i;
    return lerp(_AgesVfxCurves[first], _AgesVfxCurves[first + 1u], f - float(i));
}

float3 AgesVfxSafeDiv(float3 a, float3 b)
{
    return float3(b.x != 0.0 ? a.x / b.x : 0.0, b.y != 0.0 ? a.y / b.y : 0.0, b.z != 0.0 ? a.z / b.z : 0.0);
}

float4 AgesVfxAbout(uint axis, float angle)
{
    float s, c;
    sincos(0.5 * angle, s, c);
    return float4(axis == 0u ? s : 0.0, axis == 1u ? s : 0.0, axis == 2u ? s : 0.0, c);
}

// One slot. False if it holds no live particle.
bool AgesVfxSimulateSlot(AgesVfxEmitterDesc d, AgesVfxBatchConstants c, AgesVfxSpawnGroup g, uint index,
                         out AgesVfxParticle particle)
{
    particle = (AgesVfxParticle)0;
    float age = g.age_first - float(index) * g.interval;
    if (!(age >= 0.0)) return false;
    AgesVfxSeeds seeds;
    seeds.emitter = c.seed;
    seeds.id = g.id_first + index;
    if (!(AgesVfxRand(seeds, 0u, 2u).x < g.probability)) return false;
    float lifetime = lerp(g.lifetime_min, g.lifetime_max, AgesVfxRand(seeds, 0u, 0u).x);
    if (!(lifetime > 0.0) || age >= lifetime) return false;
    float normalized = age / lifetime;

    // initialize
    float4 colorRandom = AgesVfxRand(seeds, 1u, 1u);
    if ((d.flags & AGES_VFX_EMITTER_UNIFORM_COLOR) != 0u) colorRandom = colorRandom.x;
    float4 color = lerp(d.color_min, d.color_max, colorRandom);
    float2 sizeRandom = AgesVfxRand(seeds, 1u, 3u).xy;
    if ((d.flags & AGES_VFX_EMITTER_UNIFORM_SIZE) != 0u) sizeRandom.y = sizeRandom.x;
    float2 size = lerp(d.size_min, d.size_max, sizeRandom);
    float roll = lerp(d.rotation_min, d.rotation_max, AgesVfxRand(seeds, 1u, 4u).x);
    float3 scaleRandom = AgesVfxRand(seeds, 1u, 5u).xyz;
    if ((d.flags & AGES_VFX_EMITTER_UNIFORM_MESH_SCALE) != 0u) scaleRandom = scaleRandom.x;
    float3 meshScale = lerp(d.mesh_scale_min, d.mesh_scale_max, scaleRandom);

    // shape location
    float3 position = AgesVfxShapeLocation(d.shape, seeds);

    // velocities and forces, in the instance's frame
    float4 inverse = float4(-c.rotation.xyz, c.rotation.w);
    float3 gravity = AgesVfxSafeDiv(AgesVfxRotate(inverse, d.gravity), c.scale);
    float3 wind = AgesVfxSafeDiv(AgesVfxRotate(inverse, c.wind * d.wind_scale), c.scale);

    float mass = lerp(d.mass_min, d.mass_max, AgesVfxRand(seeds, 10u, 0u).x);
    float drag = lerp(d.drag_min, d.drag_max, AgesVfxRand(seeds, 10u, 1u).x);
    float3 v = lerp(d.velocity_min, d.velocity_max, AgesVfxRand(seeds, 10u, 2u).xyz);
    float3 acceleration = lerp(d.acceleration_min, d.acceleration_max, AgesVfxRand(seeds, 10u, 4u).xyz)
                          * (1.0 / (mass > 0.0001 ? mass : 0.0001));
    acceleration += gravity;

    if ((d.flags & AGES_VFX_EMITTER_CONE_VELOCITY) != 0u)
    {
        float sa, ca, sr, cr;
        sincos(lerp(d.cone_inner_angle, d.cone_angle, AgesVfxRand(seeds, 10u, 5u).x), sa, ca);
        sincos(AgesVfxRand(seeds, 10u, 6u).x * AGES_VFX_TWO_PI, sr, cr);
        float3 axis = AgesVfxNormalize(d.cone_axis, float3(0, 1, 0));
        float3 a, b;
        AgesVfxBasis(axis, a, b);
        float3 dir = a * (cr * sa) + b * (sr * sa) + axis * ca;
        float speed = lerp(d.cone_speed_min, d.cone_speed_max, AgesVfxRand(seeds, 10u, 7u).x);
        if (d.cone_falloff > 0.0)
        {
            float along = saturate(ca);
            speed *= lerp(1.0, along > 0.0 ? pow(along, d.cone_falloff * 10.0) : 0.0, d.cone_falloff);
        }
        v += dir * speed;
    }
    if ((d.flags & AGES_VFX_EMITTER_POINT_VELOCITY) != 0u)
    {
        float3 dir = AgesVfxNormalize(position - d.point_origin, AgesVfxUnitRandom(AgesVfxRand(seeds, 10u, 8u)));
        v += dir * lerp(d.point_speed_min, d.point_speed_max, AgesVfxRand(seeds, 10u, 9u).x);
    }

    float3 velocity;
    AgesVfxSolve(v, wind, acceleration, drag, age, position, velocity);

    // to world space
    position = AgesVfxRotate(c.rotation, position * c.scale) + c.position;
    velocity = AgesVfxRotate(c.rotation, velocity * c.scale);

    // mesh rotation rate
    float3 spin = lerp(d.mesh_rotation_rate_min, d.mesh_rotation_rate_max, AgesVfxRand(seeds, 16u, 0u).xyz) * age;
    float4 local = AgesVfxQuatMul(AgesVfxAbout(2u, spin.z),
                                  AgesVfxQuatMul(AgesVfxAbout(1u, spin.y), AgesVfxAbout(0u, spin.x)));
    float4 orientation = AgesVfxQuatMul(c.rotation, local);

    // over life
    if (d.color_curve != AGES_VFX_NO_CURVE) color *= AgesVfxSampleCurve(d.color_curve, normalized);
    if (d.size_curve != AGES_VFX_NO_CURVE) size *= AgesVfxSampleCurve(d.size_curve, normalized).xy;
    if (d.size_speed_curve != AGES_VFX_NO_CURVE)
    {
        float range = d.size_speed_max - d.size_speed_min;
        float at = range > 0.0 ? (length(velocity) - d.size_speed_min) / range : 0.0;
        size *= AgesVfxSampleCurve(d.size_speed_curve, at).xy;
    }
    if (d.mesh_scale_curve != AGES_VFX_NO_CURVE) meshScale *= AgesVfxSampleCurve(d.mesh_scale_curve, normalized).xyz;
    roll += age * lerp(d.rotation_rate_min, d.rotation_rate_max, AgesVfxRand(seeds, 24u, 0u).x);

    // flipbook
    float frames = float(d.sub_images_x * d.sub_images_y);
    float t = (d.flags & AGES_VFX_EMITTER_RANDOM_START_FRAME) != 0u ? AgesVfxRand(seeds, 25u, 0u).x : 0.0;
    if (d.sub_image_rate > 0.0)
    {
        t += age * d.sub_image_rate / frames;
        t -= floor(t);
    }
    else
    {
        t = min(t + normalized, 1.0);
    }

    particle.position = position;
    particle.normalized_age = normalized;
    particle.velocity = velocity;
    particle.lifetime = lifetime;
    particle.color = color;
    particle.size = size;
    particle.rotation = roll;
    particle.sub_image = min(t * frames, frames - 0.001);
    particle.orientation = orientation;
    particle.mesh_scale = meshScale;
    particle.id = seeds.id;
    return true;
}

// The particle of `slot` of this batch, and where in the output it goes.
bool AgesVfxSimulateBatch(uint slot, out AgesVfxParticle particle)
{
    particle = (AgesVfxParticle)0;
    AgesVfxBatchConstants c = _AgesVfxConstants[_AgesVfxBatch];
    if (slot >= c.slot_count) return false;
    uint found = c.group_count;
    [loop]
    for (uint i = 0u; i < c.group_count; ++i)
    {
        AgesVfxSpawnGroup candidate = _AgesVfxGroups[c.first_group + i];
        if (slot < candidate.slot_first + candidate.slot_count)
        {
            found = i;
            break;
        }
    }
    if (found >= c.group_count) return false;
    AgesVfxSpawnGroup g = _AgesVfxGroups[c.first_group + found];
    return AgesVfxSimulateSlot(_AgesVfxEmitters[c.emitter_index], c, g, slot - g.slot_first, particle);
}

#endif
