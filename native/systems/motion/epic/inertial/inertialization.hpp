// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Animation/AnimNode_Inertialization.cpp
//           Engine/Source/Runtime/Engine/Classes/Animation/AnimNode_Inertialization.h
//           Engine/Source/Runtime/Engine/Classes/Animation/AnimInertializationRequest.h
//           Engine/Source/Runtime/Engine/Private/Animation/AnimNode_DeadBlending.cpp
//           Engine/Source/Runtime/Engine/Classes/Animation/AnimNode_DeadBlending.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The two post-process blends on a stream of LOCAL poses, on flat caller-owned
// memory: no anim graph, no skeleton object, no allocation.
#ifndef AGES_MOTION_EPIC_INERTIALIZATION_HPP
#define AGES_MOTION_EPIC_INERTIALIZATION_HPP

#include <stdint.h>

#include "ages/ages_abi.h"

namespace ages {
namespace motion {
namespace inertial {

constexpr uint32_t kMethodInertialize = 0;
constexpr uint32_t kMethodDeadBlend = 1;
constexpr int32_t kSpaceLocal = 0;
constexpr int32_t kSpaceWorld = 1;
constexpr int32_t kSpaceWorldRotation = 2;

// Immutable settings of one instance.
struct Config {
    uint32_t bone_count;
    uint32_t curve_count;
    uint32_t method;                 // kMethod*
    int32_t default_ease;            // AGES_EASE_*
    float default_duration;
    float half_life, half_life_min, half_life_max;
    float max_translation_velocity;  // host units/s
    float max_rotation_velocity;     // rad/s
    float max_scale_velocity;
    float max_curve_velocity;
    float blend_time_multiplier;
    float translation_epsilon;       // 1e-4 cm in host units
    uint32_t linear_scales;
    const float* bone_scale;         // [bone_count] duration factor
    const uint8_t* filtered;         // [bone_count] 1 = never blended
    const uint8_t* is_root;          // [bone_count]
};

// Scalar state. Only 4-byte fields: it is written to the state blob as it is.
struct State {
    uint32_t active;
    uint32_t pending;
    int32_t pending_space;
    int32_t pending_ease;
    int32_t ease;
    uint32_t history;       // recorded output poses, 0..2
    uint32_t newest;        // which snapshot slot is the newest
    float pending_duration;
    float elapsed;
    float duration;
    float max_duration;
    float deficit;
    float snapshot_dt[2];
};

struct BoneDiff {
    ages_vec3 translation_direction;
    float translation_magnitude, translation_speed;
    ages_vec3 rotation_axis;
    float rotation_angle, rotation_speed;
    ages_vec3 scale_axis;
    float scale_magnitude, scale_speed;
};
struct CurveDiff {
    float delta, derivative;
};
struct DeadBone {
    ages_vec3 translation;
    ages_quat rotation;
    ages_quat rotation_direction;
    ages_vec3 scale;
    ages_vec3 translation_velocity, rotation_velocity, scale_velocity;
    ages_vec3 translation_half_life, rotation_half_life, scale_half_life;
};
struct DeadCurve {
    float value, velocity, half_life;
};

// Pointers into the instance's block (see bind()).
struct Buffers {
    ages_transform* snapshot_pose[2];
    ages_transform* snapshot_world;  // [2]
    float* snapshot_curves[2];
    float* duration;                 // [bone_count] of the running blend
    float* pending_duration;         // [bone_count] of the queued request
    BoneDiff* diff;                  // inertialize
    CurveDiff* curve_diff;
    DeadBone* dead;                  // dead blend
    DeadCurve* dead_curve;
};

// Size in bytes of the block of one instance, and the pointers into it
// (`block` is 16-byte aligned; pass null to measure only).
uint64_t bind(const Config& config, uint8_t* block, Buffers* out);

// Queue a request for the next evaluate(). duration < 0 means the default;
// scale overrides Config::bone_scale for this request when not null.
void request(const Config& config, State& state, Buffers& buffers, float duration, int32_t space, int32_t ease,
             const float* scale);

// One frame: pose and curves hold the new target on input and the blended output
// on return. `world` is the character's transform. True while a blend runs.
bool evaluate(const Config& config, State& state, Buffers& buffers, float dt, bool reset, ages_transform* pose,
              float* curves, const ages_transform& world);

// The quintic from (x0, v0) to rest at t1. velocity_epsilon is in x0's units per second.
float inertial_float(float x0, float v0, float t, float t1, float velocity_epsilon);

// A snapshot's root bone expressed in the current character space.
ages_transform rebase_root(int32_t space, const ages_transform& snapshot_world, const ages_transform& world,
                           const ages_transform& root);

// dead_blending.cpp
void dead_blend_init(const Config& config, State& state, Buffers& buffers, const ages_transform* pose,
                     const float* curves, const ages_transform& world, int32_t space);
void dead_blend_apply(const Config& config, const State& state, Buffers& buffers, ages_transform* pose,
                      float* curves);

}  // namespace inertial
}  // namespace motion
}  // namespace ages

#endif
