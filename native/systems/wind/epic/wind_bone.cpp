// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/DynamicWind/Shaders/DynamicWindEval.usf,
//           Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Private/DynamicWindProvider.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// One skeleton's step: aerodynamic load per bone, a drag-driven sway oscillator,
// a shedding-driven flutter oscillator, then the pose from root to tips.
#include "ages/epic/ages_wind_sim.hpp"

#include "../src/wind_math.hpp"
#include "../src/wind_noise.hpp"

namespace ages {
namespace wind {
namespace sim {
namespace {

using namespace ages::dmath;

constexpr float kSoftLimitScale = 0.9f;
constexpr float kFlutterMaxBend = 1.2f;
constexpr float kTrunkFlutterRate = 0.1f;

// A periodic wave in [-1, 1], period 2.
float turbulence_wave(float t)
{
    const float u = (t - 2.0f * ffloor(t * 0.5f)) * kPi;
    return (cos(u) + 0.5f * cos(3.0f * u) + 0.25f * cos(5.0f * u) + 0.125f * cos(7.0f * u)) / 1.875f;
}

ages_vec3 any_perpendicular(ages_vec3 n)
{
    const ages_vec3 a = fabsf_(n.x) < 0.9f ? v3(1.0f, 0.0f, 0.0f) : v3(0.0f, 1.0f, 0.0f);  // AGES-AXIS-OK: helper axis
    return normalize(cross(n, a), a);
}

void soft_limit(ages_vec3* v, float limit)
{
    const float magnitude = length(*v);
    if (magnitude < 1e-6f || limit < 1e-6f) return;
    *v = scale(*v, limit * tanh_(magnitude / limit) / magnitude);
}

// Projects onto the limit and removes outward velocity.
void clamp_bend(ages_vec3* bend, ages_vec3* velocity, float limit)
{
    const float magnitude_sq = length_sq(*bend);
    if (!(magnitude_sq > limit * limit && magnitude_sq > 1e-8f)) return;
    const ages_vec3 outward = scale(*bend, 1.0f / sqrt(magnitude_sq));
    *bend = scale(outward, limit);
    const float speed = dot(*velocity, outward);
    if (speed > 0.0f) *velocity = sub(*velocity, scale(outward, speed));
}

}  // namespace

void reset_state(BoneState* state, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        state[i] = BoneState{};
        state[i].global_rot = quat_identity();
    }
}

void shed_bank_advance(ShedBank* bank, float min_hz, float max_hz, float dt)
{
    bank->min_hz = fmax2(min_hz, 0.01f);
    bank->max_hz = fmax2(max_hz, bank->min_hz * 1.0001f);
    const float ratio = bank->max_hz / bank->min_hz;
    for (uint32_t i = 0; i < kShedBands; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kShedBands - 1u);
        bank->phase[i] = frac(bank->phase[i] + bank->min_hz * pow_(ratio, t) * dt);
    }
}

float shed_bank_sample(const ShedBank& bank, float frequency_hz, float phase_cycles)
{
    if (!(bank.min_hz > 0.0f)) return 0.0f;
    const float last = static_cast<float>(kShedBands - 1u);
    float band = fclamp(last * log2_(fmax2(frequency_hz, 1e-4f) / bank.min_hz) /
                            log2_(fmax2(bank.max_hz / bank.min_hz, 1.0001f)),
                        0.0f, last);
    if (!(band >= 0.0f)) band = 0.0f;  // NaN
    const uint32_t low = static_cast<uint32_t>(band);
    const uint32_t high = low + 1u < kShedBands ? low + 1u : kShedBands - 1u;
    const float w = band - static_cast<float>(low);
    return flerp(sin((bank.phase[low] + phase_cycles) * kTwoPi), sin((bank.phase[high] + phase_cycles) * kTwoPi), w);
}

void add_wind_load(const TrackEnv& env, const BoneProbe& probe, ages_vec3 wind_mps, float turbulence_scale,
                   float turbulence_rate, Load* load)
{
    const float base_speed = length(wind_mps);
    if (!(base_speed > 1e-3f)) return;
    const BoneParams& bone = *probe.bone;
    const ages_vec3 direction = scale(wind_mps, 1.0f / base_speed);

    const float seed = env.phase_seed + length(bone.bind_pos_m);
    const float turbulence_time = env.time_s * turbulence_rate;
    const float octaves = turbulence_wave(turbulence_time * 0.08f + seed * 0.5f) +
                          turbulence_wave(turbulence_time * 0.2f + seed * 1.3f) * 0.7f * turbulence_scale +
                          turbulence_wave(turbulence_time * 0.6f + seed * 2.7f) * 0.4f * turbulence_scale;
    const float speed_turbulence = octaves * 0.23f;
    const float gust = flerp(0.5f, 1.5f, 0.5f + 0.5f * turbulence_wave(env.time_s * 0.02f + env.phase_seed * 0.13f));

    // Sideways turbulence from a noise field scrolling with the wind (one tile per 10 m).
    const float scroll = turbulence_time * 0.25f + env.phase_seed * 0.05f;
    const float u = dot(bone.bind_pos_m, env.forward) * 0.1f + dot(direction, env.forward) * scroll + bone.clump_phase;
    const float v = dot(bone.bind_pos_m, env.right) * 0.1f + dot(direction, env.right) * scroll +
                    frac(bone.clump_phase * 7.0f);
    float noise_u, noise_v, unused;
    noise2(u, v, env.noise_seed, &noise_u, &unused);
    noise2(u + 0.13f, v + 0.13f, env.noise_seed, &unused, &noise_v);
    const ages_vec3 raw = add(scale(env.forward, noise_u), scale(env.right, noise_v));
    const ages_vec3 across = sub(raw, scale(direction, dot(raw, direction)));

    const ages_vec3 wind = add(scale(direction, base_speed * (1.0f + speed_turbulence) * gust),
                               scale(across, base_speed * 0.2f * turbulence_scale * gust));
    const ages_vec3 apparent = sub(wind, probe.velocity_mps);
    const float speed = length(apparent);
    const float pressure = 0.5f * kAirDensity * speed * speed;
    load->dynamic_pressure_pa += pressure;
    if (!(speed > 1e-3f)) return;

    const ages_vec3 flow = scale(apparent, 1.0f / speed);
    const float cosine = fabsf_(dot(probe.forward, flow));
    const float projected = sqrt(saturate(1.0f - cosine * cosine));
    const ages_vec3 drag = scale(flow, pressure * bone.drag_area_m2 * bone.drag_coefficient * projected);
    ages_vec3 lift = v3(0.0f, 0.0f, 0.0f);
    if (bone.shed_coefficient > 0.0f) {
        const ages_vec3 lateral = normalize(cross(flow, probe.forward), any_perpendicular(flow));
        lift = scale(lateral, bone.shed_coefficient * pressure * bone.drag_area_m2 * projected);
    }

    const ages_vec3 point = add(probe.position_m, quat_rotate(probe.global_rot, bone.cop_offset_m));
    const ages_vec3 lever = sub(point, probe.parent_position_m);
    load->drag_torque = add(load->drag_torque, cross(lever, drag));
    const ages_vec3 shed = cross(lever, lift);
    load->shed_torque = add(load->shed_torque, shed);
    load->shed_energy += length(shed);
}

void step_sway(const BoneParams& bone, ages_vec3 torque, float dt, ages_vec3* bend, ages_vec3* velocity)
{
    // A near-zero limit means rigid; the soft limit alone would let it through.
    const bool hard = (bone.flags & kBoneHardClamp) != 0u || bone.max_bend <= 0.01f;
    const float omega = kTwoPi * bone.natural_freq_hz;
    if (dt > 0.0f && omega > 1e-4f) {
        const float zeta = saturate(bone.damping * bone.inv_inertia / (2.0f * omega));
        const float zeta_omega = zeta * omega;
        const float omega_d = omega * sqrt(fmax2(1.0f - zeta * zeta, 1e-8f));
        ages_vec3 equilibrium = scale(torque, bone.inv_eq_rigidity);
        if (!hard) soft_limit(&equilibrium, bone.max_bend * kSoftLimitScale);

        const float decay = exp_(-zeta_omega * dt);
        float s, c;
        sincos(omega_d * dt, &s, &c);
        const ages_vec3 a = sub(*bend, equilibrium);
        const ages_vec3 b = scale(add(*velocity, scale(a, zeta_omega)), 1.0f / omega_d);
        *bend = add(equilibrium, scale(add(scale(a, c), scale(b, s)), decay));
        *velocity = add(scale(sub(*bend, equilibrium), -zeta_omega),
                        scale(sub(scale(b, c), scale(a, s)), omega_d * decay));
    }
    if (hard) clamp_bend(bend, velocity, bone.max_bend);
}

void step_flutter(const BoneParams& bone, ages_vec3 torque, float dt, ages_vec3* bend, ages_vec3* velocity)
{
    const float multiplier = fmax2(bone.flutter_freq_mult, 1e-4f);
    const float omega = kTwoPi * bone.natural_freq_hz * multiplier;
    if (dt > 0.0f && omega > 1e-4f) {
        // Critically damped.
        const ages_vec3 equilibrium = scale(torque, bone.inv_eq_rigidity / (multiplier * multiplier));
        const ages_vec3 y0 = sub(*bend, equilibrium);
        const ages_vec3 w = add(*velocity, scale(y0, omega));
        const float decay = exp_(-omega * dt);
        const ages_vec3 y = scale(add(y0, scale(w, dt)), decay);
        *bend = add(equilibrium, y);
        *velocity = sub(scale(w, decay), scale(y, omega));
    }
    const bool trunk = (bone.flags & kBoneTrunk) != 0u;
    clamp_bend(bend, velocity, bone.max_bend * (trunk ? 1.0f : kFlutterMaxBend));
}

void step_track(const BoneParams* bones, uint32_t bone_count, const TrackEnv& env, const ShedBank& bank,
                BoneState* state, const BoneState* fade_to, float fade_alpha, float fade_stagger,
                ages_wind_bone_xform* out)
{
    // Loads and oscillators. Posed positions are read from the last frame; the
    // pose pass below is the only writer of delta_m and global_rot.
    for (uint32_t i = 0; i < bone_count; ++i) {
        const BoneParams& bone = bones[i];
        BoneState& s = state[i];
        BoneProbe probe;
        probe.bone = &bone;
        probe.position_m = add(bone.bind_pos_m, s.delta_m);
        probe.global_rot = s.global_rot;
        probe.velocity_mps = s.velocity_mps;
        ages_quat parent_rot = quat_identity();
        probe.parent_position_m = probe.position_m;
        if (bone.parent >= 0) {
            probe.parent_position_m = add(bones[bone.parent].bind_pos_m, state[bone.parent].delta_m);
            parent_rot = state[bone.parent].global_rot;
        }
        probe.forward = normalize(sub(probe.position_m, probe.parent_position_m), env.up);

        Load load = {};
        add_wind_load(env, probe, env.wind_mps, env.turbulence_scale, 1.0f, &load);
        if (env.volume_velocity) {
            add_wind_load(env, probe, env.volume_velocity(env.volume_user, probe.position_m), 1.0f, 1.0f, &load);
        }
        add_force_loads(env, probe, &load);

        // Into parent space, so the bend composes under the parent's rotation.
        const ages_quat to_local = quat_conjugate(parent_rot);
        const ages_vec3 sway_torque = scale(quat_rotate(to_local, load.drag_torque), env.amplitude);
        const ages_vec3 shed_dir = quat_rotate(
            to_local, length(load.shed_torque) > 1e-4f
                          ? normalize(load.shed_torque)
                          : normalize(cross(probe.forward, env.up), any_perpendicular(probe.forward)));

        const float equivalent_speed = sqrt(fmax2(2.0f * load.dynamic_pressure_pa / kAirDensity, 0.0f));
        const float ramp = saturate((equivalent_speed - env.flutter_ramp_start_mps) /
                                    fmax2(env.flutter_ramp_end_mps - env.flutter_ramp_start_mps, 1e-3f));
        const float f0 = fmax2(env.flutter_frequency_scale_start, 0.01f);
        const float f1 = fmax2(env.flutter_frequency_scale_end, 0.01f);
        const float a0 = fmax2(env.flutter_amplitude_scale_start, 0.01f);
        const float a1 = fmax2(env.flutter_amplitude_scale_end, 0.01f);
        const float frequency_scale = f0 * pow_(f1 / f0, ramp);
        const float amplitude_scale = a0 * pow_(a1 / a0, ramp) * env.amplitude;

        const float shed_hz = fclamp(bone.natural_freq_hz * bone.flutter_freq_mult * frequency_scale, bank.min_hz,
                                     bank.max_hz);
        const float phase = frac(length(bone.bind_pos_m) + 0.15f * bone.clump_phase + env.phase_seed);
        const float shed = shed_bank_sample(bank, shed_hz, phase);
        // Trunks only flutter in strong wind, and then weakly.
        const float trunk_scale = (bone.flags & kBoneTrunk) != 0u ? kTrunkFlutterRate * ramp : 1.0f;
        const ages_vec3 flutter_torque =
            scale(shed_dir, shed * load.shed_energy * amplitude_scale * trunk_scale);

        step_sway(bone, sway_torque, env.dt, &s.bend, &s.bend_vel);
        step_flutter(bone, flutter_torque, env.dt, &s.flutter, &s.flutter_vel);
    }

    // Pose, root to tips.
    const float units_per_metre = 1.0f / env.meters_per_unit;
    for (uint32_t i = 0; i < bone_count; ++i) {
        const BoneParams& bone = bones[i];
        BoneState& s = state[i];
        ages_vec3 sway = s.bend;
        ages_vec3 flutter = s.flutter;
        if (fade_to && fade_alpha > 0.0f) {
            const float alpha = (bone.flags & kBoneTrunk) != 0u
                                    ? saturate(fade_alpha)
                                    : saturate(fade_alpha / fmax2(1.0f - fade_stagger, 1e-6f));
            sway = ages::dmath::lerp(sway, fade_to[i].bend, alpha);
            flutter = ages::dmath::lerp(flutter, fade_to[i].flutter, alpha);
        }
        const ages_vec3 bend = scale(add(sway, flutter), bone.segment_length_m);
        ages_quat local = quat_identity();
        const float angle_sq = length_sq(bend);
        if (angle_sq > 1e-8f) {
            const float angle = sqrt(angle_sq);
            local = quat_axis_angle(scale(bend, 1.0f / angle), angle);
        }

        ages_quat rot = local;
        ages_vec3 position = bone.bind_pos_m;  // the root stays at its bind position
        if (bone.parent >= 0) {
            const BoneState& parent = state[bone.parent];
            rot = quat_normalize(quat_mul(parent.global_rot, local));
            position = add(add(bones[bone.parent].bind_pos_m, parent.delta_m),
                           quat_rotate(parent.global_rot, sub(bone.bind_pos_m, bone.parent_bind_pos_m)));
        }
        const ages_vec3 delta = sub(position, bone.bind_pos_m);
        if (env.dt > 0.0f) s.velocity_mps = scale(sub(delta, s.delta_m), 1.0f / fmax2(env.dt, 1e-4f));
        s.delta_m = delta;
        s.global_rot = rot;

        out[i].rot = rot;
        out[i].trans = scale(sub(position, quat_rotate(rot, bone.bind_pos_m)), units_per_metre);
        out[i]._pad0 = 0.0f;
    }
}

}  // namespace sim
}  // namespace wind
}  // namespace ages
