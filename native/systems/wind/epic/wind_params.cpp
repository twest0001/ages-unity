// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Private/DynamicWindSkeletalData.cpp,
//           Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Private/DynamicWindProvider.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Default values and the resolution of per-bone physics parameters.
#include "ages/epic/ages_wind_sim.hpp"

#include "../src/wind_math.hpp"

namespace ages {
namespace wind {
namespace sim {
namespace {

using namespace ages::dmath;

constexpr float kDegrees = kPi / 180.0f;

// A group value below 0 selects the class default; scales default to 1.
float pick(float group_value, float class_value) { return group_value < 0.0f ? class_value : group_value; }
float scale_or_one(float group_value) { return group_value < 0.0f ? 1.0f : group_value; }

struct Tapered {
    float frequency_hz;
    float settling_s;
};

Tapered tapered(const ages_wind_class_tuning& c, const ages_wind_group& g, float t)
{
    Tapered out;
    out.frequency_hz = flerp(c.base_frequency_hz, c.tip_frequency_hz, t) *
                       flerp(scale_or_one(g.base_frequency_scale), scale_or_one(g.tip_frequency_scale), t);
    out.settling_s = flerp(c.base_settling_s, c.tip_settling_s, t) *
                     flerp(scale_or_one(g.base_settling_scale), scale_or_one(g.tip_settling_scale), t);
    return out;
}

// Keeps the ramped frequencies of the group's base and tip inside [min, max],
// without narrowing a range the author already placed outside it.
float clamp_ramp_multiplier(float multiplier, float min_hz, float max_hz, float base_hz, float tip_hz)
{
    const float lo = fmax2(fmin2(base_hz, tip_hz), 1e-4f);
    const float hi = fmax2(fmax2(base_hz, tip_hz), 1e-4f);
    const float min_multiplier = fmin2(min_hz, lo) / lo;
    const float max_multiplier = fmax2(max_hz, hi) / hi;
    return min_multiplier <= max_multiplier ? fclamp(multiplier, min_multiplier, max_multiplier) : multiplier;
}

}  // namespace

void resolve_skeleton(const AssetHeader& header, const AssetBone* bones, const ages_wind_tuning& tuning,
                      const ages_wind_group* groups, const ages_space& space, BoneParams* out)
{
    for (uint32_t i = 0; i < header.bone_count; ++i) {
        const AssetBone& bone = bones[i];
        ages_wind_group group;
        if (groups) {
            group = groups[bone.group];
        } else {
            default_group(bone.group == 0u ? AGES_WIND_GROUP_TRUNK : 0u, &group);
        }
        const bool trunk = (group.flags & AGES_WIND_GROUP_TRUNK) != 0u;
        const ages_wind_class_tuning& c = trunk ? tuning.trunk : tuning.branch;

        // Taper along the trunk by height, along a branch by its chain.
        const float ratio = saturate(trunk ? bone.height_ratio : bone.chain_ratio);
        const float falloff_power = pick(group.tip_falloff_power, c.tip_falloff_power);
        const float t = pow_(ratio, 1.0f / fmax2(falloff_power, 1e-4f));

        const Tapered here = tapered(c, group, t);
        const Tapered at_base = tapered(c, group, 0.0f);
        const Tapered at_tip = tapered(c, group, 1.0f);
        const float bend_budget = flerp(pick(group.base_max_bend_rad, c.base_max_bend_rad),
                                        pick(group.tip_max_bend_rad, c.tip_max_bend_rad), t);

        // Length ramp: shorter parts sway faster.
        const float longest = fmax2(bone.longest_path_m, 0.01f);
        float variation = pick(group.length_frequency_variation, c.length_frequency_variation);
        if (trunk && tuning.trunk_knee_end_m > tuning.trunk_knee_start_m) {
            const float knee = smoothstep(tuning.trunk_knee_start_m, tuning.trunk_knee_end_m, bone.longest_path_m);
            variation = flerp(tuning.trunk_knee_variation, variation, knee);
        }
        const float multiplier = clamp_ramp_multiplier(
            pow_(fmax2(c.length_reference_m, 0.01f) / longest, variation), c.length_frequency_min_hz,
            c.length_frequency_max_hz, at_base.frequency_hz, at_tip.frequency_hz);
        const float frequency = fmax2(here.frequency_hz * multiplier, 1e-4f);

        // The settle time follows the frequency ramp, bounded.
        const float exponent = fclamp(tuning.settling_ramp_exponent, 0.0f, 2.0f);
        float settle_scale = 1.0f / fmax2(pow_(multiplier, exponent), 1e-4f);
        const float max_settle = fmax2(c.max_settling_s, 0.1f);
        const float settle_lo = fmax2(fmin2(at_base.settling_s, at_tip.settling_s), 1e-4f);
        const float settle_hi = fmax2(fmax2(at_base.settling_s, at_tip.settling_s), 1e-4f);
        const float max_scale = max_settle / settle_hi;
        const float min_scale = 0.1f / settle_lo;
        settle_scale = fmin2(settle_scale, max_scale);
        settle_scale = fmax2(settle_scale, fmin2(min_scale, max_scale));
        const float settling = here.settling_s * settle_scale;

        float damping_ratio = (settling > 1e-3f && frequency > 1e-3f) ? 3.0f / (kTwoPi * frequency * settling) : 0.5f;
        damping_ratio = fmax2(damping_ratio, 0.005f);

        // Stiffness that gives the target frequency to the outboard inertia.
        const ages_vec3 parent_bind = bone.parent >= 0 ? bones[bone.parent].bind_pos_m : bone.bind_pos_m;
        const ages_vec3 arm = sub(add(bone.bind_pos_m, bone.subtree_com_offset_m), parent_bind);
        const float inertia = fmax2(bone.subtree_inertia_com + bone.subtree_mass_kg * length_sq(arm), 1e-8f);
        const float omega = kTwoPi * frequency;
        const float stiffness = omega * omega * inertia;
        const float reference_length = fmax2(fmax2(0.243f * longest, bone.segment_length_m), 0.15f);
        const float gain = pow_(multiplier, 2.0f * saturate(c.stiffness_compensation)) *
                           fmax2(scale_or_one(group.stiffness_compensation_scale), 0.0f);

        BoneParams& p = out[i];
        p.parent = bone.parent;
        p.flags = trunk ? kBoneTrunk : kBoneHardClamp;
        p.bind_pos_m = bone.bind_pos_m;
        p.parent_bind_pos_m = parent_bind;
        p.segment_length_m = bone.segment_length_m;
        p.natural_freq_hz = sqrt(fmax2(stiffness / inertia, 1e-8f)) / kTwoPi;
        p.damping = 2.0f * damping_ratio * sqrt(fmax2(stiffness * inertia, 1e-8f));
        p.inv_inertia = 1.0f / inertia;
        p.inv_eq_rigidity = gain / fmax2(stiffness * reference_length, 1e-8f);
        p.max_bend = bend_budget / fmax2(bone.longest_path_m, 1e-3f);
        p.flutter_freq_mult = pick(group.flutter_frequency, c.flutter_frequency);
        p.drag_area_m2 = bone.subtree_drag_area_m2 *
                         fmax2(c.wind_response_scale * scale_or_one(group.wind_response_scale), 0.0f);
        p.drag_coefficient = c.drag_coefficient;
        const float segment = fmax2(bone.segment_length_m, 0.01f);
        p.shed_coefficient = trunk ? 0.2f : (bone.subtree_drag_area_m2 / (segment * segment) > 1.0f ? 1.2f : 0.5f);
        p.cop_offset_m = bone.subtree_cop_offset_m;

        // Bones in the same 15 cm cell shed in step.
        const float cell = 100.0f / 15.0f;
        p.clump_phase = frac(ffloor(dot(bone.bind_pos_m, space.forward) * cell) * 12.9898f +
                             ffloor(dot(bone.bind_pos_m, space.right) * cell) * 78.233f +
                             ffloor(dot(bone.bind_pos_m, space.up) * cell) * 37.719f);
    }
}

void default_tuning(ages_wind_tuning* out)
{
    *out = ages_wind_tuning{};
    out->size = sizeof(*out);
    out->version = AGES_WIND_STRUCT_VERSION;

    ages_wind_class_tuning& trunk = out->trunk;
    trunk.base_frequency_hz = 4.5f;
    trunk.tip_frequency_hz = 6.0f;
    trunk.base_settling_s = 1.2f;
    trunk.tip_settling_s = 0.6f;
    trunk.base_max_bend_rad = 0.0f;
    trunk.tip_max_bend_rad = 90.0f * kDegrees;
    trunk.tip_falloff_power = 1.0f;
    trunk.wind_response_scale = 1.0f;
    trunk.flutter_frequency = 1.0f;
    trunk.length_reference_m = 1.0f;
    trunk.length_frequency_variation = 1.0f;
    trunk.length_frequency_min_hz = 0.5f;
    trunk.length_frequency_max_hz = 6.0f;
    trunk.max_settling_s = 6.0f;
    trunk.stiffness_compensation = 0.5f;
    trunk.drag_coefficient = 0.9f;

    ages_wind_class_tuning& branch = out->branch;
    branch = trunk;
    branch.base_frequency_hz = 3.0f;
    branch.tip_frequency_hz = 4.0f;
    branch.tip_settling_s = 0.8f;
    branch.base_max_bend_rad = 60.0f * kDegrees;
    branch.tip_max_bend_rad = 115.0f * kDegrees;
    branch.length_frequency_variation = 0.3f;
    branch.length_frequency_min_hz = 1.5f;
    branch.drag_coefficient = 1.2f;

    out->trunk_knee_start_m = 6.0f;
    out->trunk_knee_end_m = 14.0f;
    out->trunk_knee_variation = 0.2f;
    out->settling_ramp_exponent = 1.7f;
    out->demote_grace_s = 3.0f;
    out->demote_fade_s = 1.0f;  // the console variable's default; UE's guide says 0.4
    out->demote_fade_stagger = 2.0f / 3.0f;
    out->speed_rate_mps2 = 10.0f;
    out->amplitude_rate_per_s = 0.5f;
    out->volume_speed_threshold_mps = 3.0f;
    out->noise_seed = 1u;
}

void default_wind(const ages_space& space, ages_wind_params* out)
{
    *out = ages_wind_params{};
    out->size = sizeof(*out);
    out->version = AGES_WIND_STRUCT_VERSION;
    out->direction = space.forward;
    out->speed_mps = 5.0f;
    out->amplitude = 1.0f;
    out->min_flutter_hz = 0.5f;
    out->max_flutter_hz = 12.0f;
    out->flutter_ramp_start_mps = 3.0f;
    out->flutter_ramp_end_mps = 20.0f;
    out->flutter_frequency_scale_start = 0.25f;
    out->flutter_frequency_scale_end = 1.0f;
    out->flutter_amplitude_scale_start = 1.0f;
    out->flutter_amplitude_scale_end = 1.0f;
    out->turbulence_scale = 1.0f;
}

void default_source(const ages_space& space, uint32_t type, ages_wind_source_desc* out)
{
    *out = ages_wind_source_desc{};
    out->size = sizeof(*out);
    out->version = AGES_WIND_STRUCT_VERSION;
    out->type = type;
    out->enabled = 1u;
    out->direction = space.forward;
    out->strength = 0.1f;
    out->speed_mps = 0.1f;
    out->min_gust = 0.1f;
    out->max_gust = 0.2f;
    out->radius = 10.0f / space.meters_per_unit;
}

void default_force(const ages_space& space, uint32_t basis, ages_wind_force_desc* out)
{
    const float units = 1.0f / space.meters_per_unit;
    *out = ages_wind_force_desc{};
    out->size = sizeof(*out);
    out->version = AGES_WIND_STRUCT_VERSION;
    out->basis = basis;
    out->flags = AGES_WIND_FORCE_ENABLED;
    out->direction = basis == AGES_WIND_FORCE_SWIRL ? space.up : space.forward;
    out->pressure_pa = 100.0f;
    out->radius = 8.0f * units;
    out->falloff_power = 2.0f;
    out->swirl_core_radius = 1.0f * units;
    out->cone_half_angle_rad = 30.0f * kDegrees;
    out->turbulence_scale = 1.0f;
    out->turbulence_rate = 1.0f;
    out->propagation_speed_mps = 34.0f;
    out->strength_variance_hz = 0.5f;
}

void default_event(uint32_t type, ages_wind_event_desc* out)
{
    *out = ages_wind_event_desc{};
    out->size = sizeof(*out);
    out->version = AGES_WIND_STRUCT_VERSION;
    out->type = type;
    // UDynamicWindForceComponent's event properties; the pressure is its
    // default Strength, which scales every event there.
    out->pressure_pa = 100.0f;
    out->duration_s = 0.12f;
    out->suction = 1.0f;
    out->attack_s = 0.05f;
    out->hold_s = 0.1f;
    out->decay_s = 0.2f;
}

void default_capsule(const ages_space& space, ages_wind_capsule_desc* out)
{
    *out = ages_wind_capsule_desc{};
    out->size = sizeof(*out);
    out->version = AGES_WIND_STRUCT_VERSION;
    out->radius = 0.5f / space.meters_per_unit;
    out->strength = 1000.0f;
    out->penetration_falloff = 1.0f;
    out->enabled = 1u;
}

void default_group(uint32_t flags, ages_wind_group* out)
{
    out->flags = flags;
    out->base_frequency_scale = 1.0f;
    out->tip_frequency_scale = 1.0f;
    out->base_settling_scale = 1.0f;
    out->tip_settling_scale = 1.0f;
    out->base_max_bend_rad = -1.0f;
    out->tip_max_bend_rad = -1.0f;
    out->tip_falloff_power = -1.0f;
    out->length_frequency_variation = -1.0f;
    out->flutter_frequency = -1.0f;
    out->wind_response_scale = 1.0f;
    out->stiffness_compensation_scale = 1.0f;
}

}  // namespace sim
}  // namespace wind
}  // namespace ages
