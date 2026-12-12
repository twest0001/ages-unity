// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// HLSL twins of the GPU records in ages_vfx.h, field for field. All 32-bit fields,
// tightly packed in structured buffers.
#ifndef AGES_VFX_RECORDS_HLSL
#define AGES_VFX_RECORDS_HLSL

#define AGES_VFX_CURVE_SAMPLES 64u
#define AGES_VFX_NO_CURVE 0xFFFFFFFFu

#define AGES_VFX_SHAPE_SPHERE 1u
#define AGES_VFX_SHAPE_BOX 2u
#define AGES_VFX_SHAPE_CYLINDER 3u
#define AGES_VFX_SHAPE_RING 4u
#define AGES_VFX_SHAPE_SURFACE_ONLY 1u

#define AGES_VFX_EMITTER_UNIFORM_SIZE 1u
#define AGES_VFX_EMITTER_UNIFORM_MESH_SCALE 2u
#define AGES_VFX_EMITTER_CONE_VELOCITY 4u
#define AGES_VFX_EMITTER_POINT_VELOCITY 8u
#define AGES_VFX_EMITTER_RANDOM_START_FRAME 16u
#define AGES_VFX_EMITTER_UNIFORM_COLOR 32u

struct AgesVfxShape
{
    uint type;
    uint flags;
    float3 size;
    float3 offset;
    float3 axis;
    uint pad0;
};

struct AgesVfxEmitterDesc // 448 bytes
{
    uint name_id;
    uint flags;
    uint sim_target;
    uint max_particles;
    uint renderer;
    uint material_key;
    uint mesh_key;
    uint facing;
    float spawn_rate_min;
    float spawn_rate_max;
    float spawn_probability;
    float loop_duration;
    float loop_delay;
    uint loop_count;
    uint first_burst;
    uint burst_count;
    float lifetime_min;
    float lifetime_max;
    float mass_min;
    float mass_max;
    float4 color_min;
    float4 color_max;
    float2 size_min;
    float2 size_max;
    float rotation_min;
    float rotation_max;
    float rotation_rate_min;
    float rotation_rate_max;
    float3 mesh_scale_min;
    float3 mesh_scale_max;
    float3 mesh_rotation_rate_min;
    float3 mesh_rotation_rate_max;
    AgesVfxShape shape;
    float3 velocity_min;
    float3 velocity_max;
    float3 cone_axis;
    float cone_angle;
    float cone_speed_min;
    float cone_speed_max;
    float cone_falloff;
    float3 point_origin;
    float point_speed_min;
    float point_speed_max;
    float3 gravity;
    float drag_min;
    float drag_max;
    float3 acceleration_min;
    float3 acceleration_max;
    float wind_scale;
    uint color_curve;
    uint size_curve;
    uint size_speed_curve;
    float size_speed_min;
    float size_speed_max;
    uint sub_images_x;
    uint sub_images_y;
    float sub_image_rate;
    float3 facing_axis;
    float velocity_stretch;
    float3 bounds_min;
    float3 bounds_max;
    float cone_inner_angle;
    uint mesh_scale_curve;
    uint2 reserved;
};

struct AgesVfxSpawnGroup // 32 bytes
{
    uint slot_first;
    uint slot_count;
    uint id_first;
    float age_first;
    float interval;
    float probability;
    float lifetime_min;
    float lifetime_max;
};

struct AgesVfxBatchConstants // 80 bytes
{
    float4 rotation;
    float3 position;
    float delta_time;
    float3 scale;
    uint seed;
    float3 wind;
    uint group_count;
    uint first_group;
    uint slot_count;
    uint effect_id;
    uint emitter_index;
};

struct AgesVfxParticle // 96 bytes
{
    float3 position;
    float normalized_age;
    float3 velocity;
    float lifetime;
    float4 color;
    float2 size;
    float rotation;
    float sub_image;
    float4 orientation;
    float3 mesh_scale;
    uint id;
};

#endif
