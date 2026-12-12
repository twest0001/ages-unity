// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/HairStrands/Shaders/Private/NiagaraCosseratRodMaterial.ush,
//           NiagaraDataInterfaceHairStrandsTemplate.ush (ComputeNodeInertia)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Cosserat rod constraints (M3). Not called by the solver yet: orientations need
// their own state, advection and rest Darboux vectors first. orientation[i - 1]
// is the frame of edge (i - 1, i), its local z along the edge.
#include "ages/core/dmath.hpp"
#include "ages/epic/ages_hair_epic.h"

using namespace ages::dmath;

namespace {

const float kPiF = 3.14159265358979323846f;

ages_quat quat_add(ages_quat a, ages_quat b) { return ages_quat{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
ages_quat quat_scale(ages_quat q, float s) { return ages_quat{q.x * s, q.y * s, q.z * s, q.w * s}; }
float quat_dot(ages_quat a, ages_quat b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
ages_vec3 xyz(ages_quat q) { return v3(q.x, q.y, q.z); }
ages_quat quat_of(ages_vec3 v, float w) { return ages_quat{v.x, v.y, v.z, w}; }

// The rod's third director: local z of the frame.
ages_vec3 director(ages_quat q)
{
    return v3(2.0f * (q.x * q.z + q.w * q.y), 2.0f * (q.y * q.z - q.w * q.x),
              q.w * q.w - q.x * q.x - q.y * q.y + q.z * q.z);
}

// Stretch and shear: the edge follows the director; moves positions only.
void update_stretch(const ages_hair_epic_guide* guide, uint32_t i, float rest_length, float dt, float damping,
                    float compliance, float weight, bool project, ages_vec3* multiplier)
{
    if (!(rest_length > 0.0f)) return;
    const ages_vec3 target = director(guide->orientation[i - 1u]);
    const ages_vec3 edge = sub(guide->position[i], guide->position[i - 1u]);
    const ages_vec3 delta_velocity =
        scale(sub(edge, sub(guide->previous[i], guide->previous[i - 1u])), 1.0f / dt);
    const ages_vec3 error =
        add(add(sub(scale(edge, 1.0f / rest_length), target), scale(*multiplier, compliance)),
            scale(delta_velocity, damping / rest_length));
    const ages_vec3 delta_lambda = scale(error, -weight);
    *multiplier = add(*multiplier, delta_lambda);

    const ages_vec3 position_delta = scale(delta_lambda, 1.0f / rest_length);
    guide->position[i] = add(guide->position[i], scale(position_delta, guide->inv_mass[i]));
    if (!project) {
        guide->position[i - 1u] = sub(guide->position[i - 1u], scale(position_delta, guide->inv_mass[i - 1u]));
    }
}

// The same constraint seen by the frame: turns orientation[i - 1] onto the edge.
void update_align(const ages_hair_epic_guide* guide, uint32_t i, const ages_quat* previous_orientation,
                  const float* inv_inertia, float rest_length, float dt, float damping, float compliance,
                  float weight, ages_vec3* multiplier)
{
    if (!(rest_length > 0.0f)) return;
    const ages_quat q0 = guide->orientation[i - 1u];
    const ages_vec3 target = director(q0);
    const ages_quat qebar = {-q0.y, q0.x, -q0.w, q0.z};
    const ages_vec3 edge = sub(guide->position[i], guide->position[i - 1u]);
    const ages_quat delta_quat = quat_scale(quat_add(q0, quat_scale(previous_orientation[i - 1u], -1.0f)), 1.0f / dt);

    const ages_quat eqbar = quat_conjugate(qebar);
    const ages_vec3 quat_damping =
        scale(sub(add(scale(xyz(eqbar), delta_quat.w), scale(xyz(delta_quat), eqbar.w)),
                  cross(xyz(eqbar), xyz(delta_quat))),
              -2.0f);
    const ages_vec3 error = add(add(sub(scale(edge, 1.0f / rest_length), target), scale(*multiplier, compliance)),
                                scale(quat_damping, damping));
    const ages_vec3 delta_lambda = scale(error, -weight);
    *multiplier = add(*multiplier, delta_lambda);

    const ages_quat delta = quat_scale(
        quat_of(add(scale(delta_lambda, qebar.w), cross(delta_lambda, xyz(qebar))), -dot(delta_lambda, xyz(qebar))),
        -2.0f);
    guide->orientation[i - 1u] = quat_normalize(quat_add(q0, quat_scale(delta, inv_inertia[i - 1u])));
}

// Bend and twist between the frames of two edges.
void update_bend(const ages_hair_epic_guide* guide, uint32_t i, const ages_quat* previous_orientation,
                 const float* inv_inertia, float rest_length, ages_quat rest_darboux, float dt, float damping,
                 float compliance, float weight, bool project, ages_vec3* multiplier)
{
    if (!(rest_length > 0.0f)) return;
    const ages_quat q0 = guide->orientation[i - 1u];
    const ages_quat q1 = guide->orientation[i];
    const ages_quat darboux = quat_mul(quat_conjugate(q0), q1);
    const float inv_length = 2.0f / rest_length;

    const ages_quat plus = quat_scale(quat_add(darboux, rest_darboux), inv_length);
    const ages_quat minus = quat_scale(quat_add(darboux, quat_scale(rest_darboux, -1.0f)), inv_length);

    const ages_quat dq0 = quat_scale(quat_add(q0, quat_scale(previous_orientation[i - 1u], -1.0f)), 1.0f / dt);
    const ages_quat dq1 = quat_scale(quat_add(q1, quat_scale(previous_orientation[i], -1.0f)), 1.0f / dt);
    const ages_vec3 damping_0 =
        sub(add(scale(xyz(q0), -dq1.w), scale(xyz(dq1), q0.w)), cross(xyz(q0), xyz(dq1)));
    const ages_vec3 damping_1 =
        add(sub(scale(xyz(q1), dq0.w), scale(xyz(dq0), q1.w)), cross(xyz(q1), xyz(dq0)));
    const ages_vec3 quat_damping = add(damping_0, damping_1);

    // The shorter of the two signs of the rest rotation.
    const ages_quat omega = quat_dot(plus, plus) > quat_dot(minus, minus) ? minus : plus;
    const ages_vec3 error = add(add(xyz(omega), scale(*multiplier, compliance)),
                                scale(quat_damping, damping * inv_length));
    const ages_vec3 delta = scale(error, -weight);
    *multiplier = add(*multiplier, delta);

    const ages_quat turn1 = quat_of(add(scale(delta, q0.w), cross(xyz(q0), delta)), -dot(xyz(q0), delta));
    guide->orientation[i] = quat_normalize(quat_add(q1, quat_scale(turn1, inv_inertia[i] * inv_length)));
    if (!project) {
        const ages_quat turn0 = quat_of(add(scale(delta, q1.w), cross(xyz(q1), delta)), -dot(xyz(q1), delta));
        guide->orientation[i - 1u] =
            quat_normalize(quat_add(q0, quat_scale(turn0, -inv_inertia[i - 1u] * inv_length)));
    }
}

float weight_of(float sum_inverse_mass, float compliance, float dt, float damping)
{
    const float schur = (1.0f + damping / dt) * sum_inverse_mass + compliance;
    return schur != 0.0f ? 1.0f / schur : 0.0f;
}

} // namespace

extern "C" ages_vec3 ages_hair_epic_node_inertia(float density_g_cm3, float thickness_cm, float strand_length_cm,
                                                 uint32_t point_count)
{
    if (point_count < 3u) return v3(0.0f, 0.0f, 0.0f);
    const float edge_length = strand_length_cm / (float)(point_count - 2u);
    const float radius = 0.5f * thickness_cm;
    const float mass = density_g_cm3 * edge_length * kPiF * radius * radius;
    const float radial = mass * (3.0f * radius * radius + edge_length * edge_length) / 12.0f;
    return v3(radial, radial, mass * radius * radius * 0.5f);
}

// Stretch compliance and weight are those of ages_hair_epic_spring_setup.
extern "C" void ages_hair_epic_align_setup(float young_cgs, float thickness_cm, float rest_length_cm, float dt,
                                           float damping, float inv_inertia, float* out_compliance, float* out_weight)
{
    *out_compliance = 0.0f;
    *out_weight = 0.0f;
    const float denominator = young_cgs * kPiF * thickness_cm * rest_length_cm * thickness_cm * dt * dt;
    if (!(denominator > 0.0f)) return;
    *out_compliance = 4.0f / denominator;
    *out_weight = weight_of(inv_inertia * 4.0f, *out_compliance, dt, damping);
}

// inv_inertia_sum: both frames when solving, frame i alone when projecting.
extern "C" void ages_hair_epic_bend_rod_setup(float young_cgs, float rest_length_cm, float dt, float damping,
                                              float inv_inertia, float inv_inertia_sum, float* out_compliance,
                                              float* out_weight)
{
    *out_compliance = 0.0f;
    *out_weight = 0.0f;
    const float denominator = young_cgs * dt * dt;
    if (!(denominator > 0.0f) || !(rest_length_cm > 0.0f)) return;
    *out_compliance = inv_inertia / denominator;
    *out_weight = weight_of(inv_inertia_sum * 4.0f / (rest_length_cm * rest_length_cm), *out_compliance, dt, damping);
}

// Even nodes first, then odd, as the original solves them in parallel.
extern "C" void ages_hair_epic_stretch_rod_solve(const ages_hair_epic_guide* guide, const float* rest_length_cm,
                                                 float dt, float damping, const float* compliance,
                                                 const float* weight, ages_vec3* multipliers, int32_t project)
{
    if (!(dt > 0.0f)) return;
    for (uint32_t colour = 0u; colour < (project ? 1u : 2u); ++colour) {
        for (uint32_t i = 2u; i < guide->count; ++i) {
            if (!project && (i & 1u) != colour) continue;
            update_stretch(guide, i, rest_length_cm[i], dt, damping, compliance[i], weight[i], project != 0,
                           &multipliers[i]);
        }
    }
}

extern "C" void ages_hair_epic_align_rod_solve(const ages_hair_epic_guide* guide,
                                               const ages_quat* previous_orientation, const float* inv_inertia,
                                               const float* rest_length_cm, float dt, float damping,
                                               const float* compliance, const float* weight, ages_vec3* multipliers,
                                               int32_t project)
{
    if (!(dt > 0.0f)) return;
    for (uint32_t colour = 0u; colour < (project ? 1u : 2u); ++colour) {
        for (uint32_t i = 2u; i < guide->count; ++i) {
            if (!project && (i & 1u) != colour) continue;
            update_align(guide, i, previous_orientation, inv_inertia, rest_length_cm[i], dt, damping, compliance[i],
                         weight[i], &multipliers[i]);
        }
    }
}

// Call ages_hair_epic_material_frames_update first. The last node has no edge
// after it, so its frame is not part of any bend constraint.
extern "C" void ages_hair_epic_bend_rod_solve(const ages_hair_epic_guide* guide,
                                              const ages_quat* previous_orientation, const float* inv_inertia,
                                              const float* rest_length_cm, const ages_quat* rest_darboux, float dt,
                                              float damping, const float* compliance, const float* weight,
                                              ages_vec3* multipliers, int32_t project)
{
    if (!(dt > 0.0f)) return;
    for (uint32_t colour = 0u; colour < (project ? 1u : 2u); ++colour) {
        for (uint32_t i = 1u; i + 1u < guide->count; ++i) {
            if (!project && (i & 1u) != colour) continue;
            update_bend(guide, i, previous_orientation, inv_inertia, rest_length_cm[i], rest_darboux[i], dt, damping,
                        compliance[i], weight[i], project != 0, &multipliers[i]);
        }
    }
}
