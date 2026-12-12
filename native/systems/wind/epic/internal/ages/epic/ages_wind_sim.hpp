// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/DynamicWind/Shaders/DynamicWindEval.usf,
//           Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Private/DynamicWindProvider.cpp,
//           Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Private/DynamicWindSkeletalData.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Internal interface of the bone wind simulation. Everything here is in metres,
// seconds and newtons, in one instance's local space with the host's axes.
#ifndef AGES_EPIC_WIND_SIM_HPP
#define AGES_EPIC_WIND_SIM_HPP

#include <stdint.h>

#include "ages/ages_wind.h"
#include "../../../../src/wind_asset.hpp"

namespace ages {
namespace wind {
namespace sim {

constexpr uint32_t kShedBands = 64u;
constexpr float kAirDensity = 1.225f;

constexpr uint32_t kBoneTrunk = 1u << 0;
constexpr uint32_t kBoneHardClamp = 1u << 1;

// ---- per species ------------------------------------------------------------
struct BoneParams {
    int32_t parent;               // -1 for the root; parents come first
    uint32_t flags;               // kBone*
    ages_vec3 bind_pos_m;
    ages_vec3 parent_bind_pos_m;  // the root's own position for the root
    float segment_length_m;
    float natural_freq_hz;
    float damping;                // 2 zeta sqrt(k I)
    float inv_inertia;
    float inv_eq_rigidity;        // curvature (rad/m) per N m
    float max_bend;               // curvature, rad/m
    float flutter_freq_mult;
    float drag_area_m2;           // includes the group's wind response
    float drag_coefficient;
    float shed_coefficient;
    ages_vec3 cop_offset_m;
    float clump_phase;            // 0 .. 1
};

// Fills bone_count entries. `groups` is null (class defaults) or header.group_count long.
// `space` gives the basis, so results do not depend on the host's axis names.
void resolve_skeleton(const AssetHeader& header, const AssetBone* bones, const ages_wind_tuning& tuning,
                      const ages_wind_group* groups, const ages_space& space, BoneParams* out);

// ---- per track --------------------------------------------------------------
struct BoneState {
    ages_vec3 bend, bend_vel;        // sway: curvature rotation vector, parent space
    ages_vec3 flutter, flutter_vel;
    ages_vec3 delta_m;               // posed position - bind position
    ages_vec3 velocity_mps;
    ages_quat global_rot;
};

void reset_state(BoneState* state, uint32_t count);

// A force volume moved into instance space, its pressure already modulated.
struct LocalForce {
    uint32_t basis;               // AGES_WIND_FORCE_*
    ages_vec3 origin_m;
    ages_vec3 axis;               // unit
    float pressure_pa;
    float radius_m;
    float falloff_power;
    float lobe_amount;
    float half_height_m;
    float swirl_core_radius_m;
    float cone_half_angle_rad;
    float turbulence_scale;
    float turbulence_rate;
};

struct LocalCapsule {
    ages_vec3 a_m, b_m;
    float radius_m;
    float strength;
    float penetration_falloff;
};

// Wind speed at a posed bone from velocity volumes, instance space, m/s.
typedef ages_vec3 (*VolumeVelocityFn)(const void* user, ages_vec3 position_m);

struct TrackEnv {
    float time_s;
    float dt;                      // > 0 to integrate
    ages_vec3 right, up, forward;  // the host basis
    ages_vec3 wind_mps;            // global wind + sources
    float amplitude;
    float turbulence_scale;
    float flutter_ramp_start_mps, flutter_ramp_end_mps;
    float flutter_frequency_scale_start, flutter_frequency_scale_end;
    float flutter_amplitude_scale_start, flutter_amplitude_scale_end;
    float phase_seed;              // 0 .. 1, per track
    uint32_t noise_seed;
    float meters_per_unit;         // of the output translations
    const LocalForce* forces;
    uint32_t force_count;
    const LocalCapsule* capsules;
    uint32_t capsule_count;
    VolumeVelocityFn volume_velocity;  // may be null
    const void* volume_user;
};

// ---- vortex shedding bank (one per world) -----------------------------------
struct ShedBank {
    float phase[kShedBands];       // cycles, 0 .. 1
    float min_hz;
    float max_hz;
};

void shed_bank_advance(ShedBank* bank, float min_hz, float max_hz, float dt);
float shed_bank_sample(const ShedBank& bank, float frequency_hz, float phase_cycles);

// ---- steps ------------------------------------------------------------------
// Torque about the parent from one wind velocity, instance space.
struct Load {
    ages_vec3 drag_torque;
    ages_vec3 shed_torque;
    float shed_energy;
    float dynamic_pressure_pa;
};

// Everything the external winds do to one bone this step.
struct BoneProbe {
    const BoneParams* bone;
    ages_vec3 position_m;          // posed, last frame
    ages_vec3 parent_position_m;
    ages_quat global_rot;
    ages_vec3 forward;             // unit, parent to bone
    ages_vec3 velocity_mps;
};

// Adds the aerodynamic load of `wind_mps` on the bone to `load`.
void add_wind_load(const TrackEnv& env, const BoneProbe& probe, ages_vec3 wind_mps, float turbulence_scale,
                   float turbulence_rate, Load* load);
// Wind velocity (m/s) a force volume gives a point, without turbulence.
ages_vec3 force_velocity(const LocalForce& force, ages_vec3 point_m);
// Adds every force and capsule of env.
void add_force_loads(const TrackEnv& env, const BoneProbe& probe, Load* load);

// Pressure of a transient event `age_s` seconds after it reached the point.
float event_pressure_pa(const ages_wind_event_desc& event, float age_s);

// Closed-form steps of one bone's two oscillators. `torque` is in parent space.
void step_sway(const BoneParams& bone, ages_vec3 torque, float dt, ages_vec3* bend, ages_vec3* velocity);
void step_flutter(const BoneParams& bone, ages_vec3 torque, float dt, ages_vec3* bend, ages_vec3* velocity);

// Steps one skeleton and writes bone_count transforms. state is updated in
// place. `fade_to` (with fade_alpha in (0,1] and fade_stagger below 1) pulls the
// bends towards a shared track before it is dropped; pass null otherwise.
void step_track(const BoneParams* bones, uint32_t bone_count, const TrackEnv& env, const ShedBank& bank,
                BoneState* state, const BoneState* fade_to, float fade_alpha, float fade_stagger,
                ages_wind_bone_xform* out);

// ---- track lifetime ---------------------------------------------------------
// Ages an instance's own track. False once it has faded out and can be dropped.
bool age_track(bool reached, float dt, float grace_s, float fade_s, float* inactive_s, float* fade_alpha);

// ---- wind sources -----------------------------------------------------------
struct SourceSum {
    ages_vec3 direction;
    float speed_mps;
    float min_gust;
    float max_gust;
    float weight;
};

// Positions are in host units. directional_only skips point sources.
void add_source(const ages_wind_source_desc& source, ages_vec3 position, bool directional_only, SourceSum* sum);
// Weighted average. Gives zero wind and `fallback` as direction when nothing reached the point.
void resolve_sources(const SourceSum& sum, ages_vec3 fallback, ages_vec3* direction, float* speed_mps,
                     float* min_gust, float* max_gust);

// ---- defaults ---------------------------------------------------------------
void default_tuning(ages_wind_tuning* out);
void default_wind(const ages_space& space, ages_wind_params* out);
void default_source(const ages_space& space, uint32_t type, ages_wind_source_desc* out);
void default_force(const ages_space& space, uint32_t basis, ages_wind_force_desc* out);
void default_event(uint32_t type, ages_wind_event_desc* out);
void default_capsule(const ages_space& space, ages_wind_capsule_desc* out);
void default_group(uint32_t flags, ages_wind_group* out);

}  // namespace sim
}  // namespace wind
}  // namespace ages

#endif
