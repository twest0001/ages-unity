// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Collision/PBDCollisionSolver.h
//           (FPBDCollisionSolver), Evolution/SolverBody.h (FConstraintSolverBody)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the manifold points live inside the solver record (8 at most); hard
// contacts only (no soft contacts, split impulse, 1D friction or averaged
// restitution, all off by default in 5.9).
#ifndef AGES_PHYS_EPIC_CONTACT_SOLVER_HPP
#define AGES_PHYS_EPIC_CONTACT_SOLVER_HPP

#include "ages/phys/solver.hpp"
#include "constraint.hpp"
#include "systems/phys/common/dmath64.hpp"

namespace ages {
namespace phys {

constexpr SolverReal kPositionStaticFrictionStiffness = 0.5f;
constexpr SolverReal kVelocityStaticFrictionStiffness = 1.0f;

inline SolverVec3 mul(const SolverMatrix33& m, const SolverVec3& v)
{
    return SolverVec3(m.m[0][0] * v.x + m.m[0][1] * v.y + m.m[0][2] * v.z,
                      m.m[1][0] * v.x + m.m[1][1] * v.y + m.m[1][2] * v.z,
                      m.m[2][0] * v.x + m.m[2][1] * v.y + m.m[2][2] * v.z);
}

struct ContactSolverPoint {
    SolverVec3 normal, tangent_u, tangent_v;
    SolverVec3 rxn0, rxu0, rxv0, rxn1, rxu1, rxv1;           // relative position x axis
    SolverVec3 nang0, uang0, vang0, nang1, uang1, vang1;     // inverse inertia times the above
    SolverReal delta_normal, delta_u, delta_v, target_velocity;
    SolverReal mass_normal, mass_u, mass_v;
    SolverReal push_normal, push_u, push_v;                  // net position corrections
    SolverReal impulse_normal, impulse_u, impulse_v;         // net velocity impulses
    SolverReal friction_ratio;                               // 1: stuck, 0: no friction
};

struct ContactSolver {
    ConstraintSolverBody body[2];
    SolverReal inv_m[2];
    SolverReal static_friction, dynamic_friction, velocity_friction;
    SolverReal min_friction_push_out;
    int32_t body_index[2];
    uint32_t num_points;
    uint8_t point_of[kConstraintPoints];   // solver point -> constraint point
    ContactSolverPoint points[kConstraintPoints];

    bool dynamic(int i) const { return body[i].body->inv_m > 0; }

    void mass_properties(SolverReal (&out_inv_m)[2], SolverMatrix33 (&out_inv_i)[2]) const
    {
        for (int k = 0; k < 2; ++k) {
            const ConstraintSolverBody& b = body[k];
            const SolverReal scale = b.inv_m_scale * b.shock_propagation_scale;
            const SolverReal iscale = b.inv_i_scale * b.shock_propagation_scale;
            out_inv_m[k] = b.body->inv_m * scale;
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) out_inv_i[k].m[r][c] = b.body->inv_i.m[r][c] * iscale;
        }
    }

    static SolverReal inverse_mass(SolverReal inverse) { return inverse > SolverReal(1.e-8) ? 1 / inverse : 0; }

    void update_mass()
    {
        SolverMatrix33 inv_i[2];
        mass_properties(inv_m, inv_i);
        for (uint32_t i = 0; i < num_points; ++i) {
            ContactSolverPoint& p = points[i];
            SolverReal n = 0, u = 0, v = 0;
            if (dynamic(0)) {
                p.nang0 = mul(inv_i[0], p.rxn0);
                p.uang0 = mul(inv_i[0], p.rxu0);
                p.vang0 = mul(inv_i[0], p.rxv0);
                n += SolverVec3::dot(p.rxn0, p.nang0) + inv_m[0];
                u += SolverVec3::dot(p.rxu0, p.uang0) + inv_m[0];
                v += SolverVec3::dot(p.rxv0, p.vang0) + inv_m[0];
            }
            if (dynamic(1)) {
                p.nang1 = mul(inv_i[1], p.rxn1);
                p.uang1 = mul(inv_i[1], p.rxu1);
                p.vang1 = mul(inv_i[1], p.rxv1);
                n += SolverVec3::dot(p.rxn1, p.nang1) + inv_m[1];
                u += SolverVec3::dot(p.rxu1, p.uang1) + inv_m[1];
                v += SolverVec3::dot(p.rxv1, p.vang1) + inv_m[1];
            }
            p.mass_normal = inverse_mass(n);
            p.mass_u = inverse_mass(u);
            p.mass_v = inverse_mass(v);
        }
    }

    void update_mass_normal()
    {
        SolverMatrix33 inv_i[2];
        mass_properties(inv_m, inv_i);
        for (uint32_t i = 0; i < num_points; ++i) {
            ContactSolverPoint& p = points[i];
            SolverReal n = 0;
            if (dynamic(0)) {
                p.nang0 = mul(inv_i[0], p.rxn0);
                n += SolverVec3::dot(p.rxn0, p.nang0) + inv_m[0];
            }
            if (dynamic(1)) {
                p.nang1 = mul(inv_i[1], p.rxn1);
                n += SolverVec3::dot(p.rxn1, p.nang1) + inv_m[1];
            }
            p.mass_normal = inverse_mass(n);
        }
    }

    // Shock propagation: the body nearer the ground gets less mobile.
    void set_shock_propagation(SolverReal scale)
    {
        SolverReal s0 = 1, s1 = 1;
        if (dynamic(0) && dynamic(1) && body[0].body->level != body[1].body->level)
            (body[0].body->level < body[1].body->level ? s0 : s1) = scale;
        if (s0 != body[0].shock_propagation_scale || s1 != body[1].shock_propagation_scale) {
            body[0].shock_propagation_scale = s0;
            body[1].shock_propagation_scale = s1;
            update_mass_normal();
        }
    }

    void solve_position_normal()
    {
        SolverBodyState& b0 = *body[0].body;
        SolverBodyState& b1 = *body[1].body;
        const bool d0 = dynamic(0), d1 = dynamic(1);
        for (uint32_t i = 0; i < num_points; ++i) {
            ContactSolverPoint& p = points[i];
            SolverReal delta = p.delta_normal;
            if (d0) delta += SolverVec3::dot(b0.dp, p.normal) + SolverVec3::dot(b0.dq, p.rxn0);
            if (d1) delta -= SolverVec3::dot(b1.dp, p.normal) + SolverVec3::dot(b1.dq, p.rxn1);
            if (!(delta < 0 || p.push_normal > SolverReal(1.e-8))) continue;
            SolverReal push = -delta * p.mass_normal;
            if (!(p.push_normal + push > 0)) push = -p.push_normal;
            p.push_normal += push;
            if (d0) {
                b0.dp += p.normal * (inv_m[0] * push);
                b0.dq += p.nang0 * push;
            }
            if (d1) {
                b1.dp += p.normal * (inv_m[1] * -push);
                b1.dq += p.nang1 * -push;
            }
        }
    }

    void solve_position(bool apply_friction)
    {
        solve_position_normal();
        if (!apply_friction) return;
        SolverBodyState& b0 = *body[0].body;
        SolverBodyState& b1 = *body[1].body;
        const bool d0 = dynamic(0), d1 = dynamic(1);
        for (uint32_t i = 0; i < num_points; ++i) {
            ContactSolverPoint& p = points[i];
            const SolverReal max_push =
                min_friction_push_out > p.push_normal ? min_friction_push_out : p.push_normal;
            if (!(max_push > 0 || p.push_u != 0 || p.push_v != 0)) continue;
            SolverReal error_u = p.delta_u, error_v = p.delta_v;
            if (d0) {
                error_u += SolverVec3::dot(b0.dp, p.tangent_u) + SolverVec3::dot(b0.dq, p.rxu0);
                error_v += SolverVec3::dot(b0.dp, p.tangent_v) + SolverVec3::dot(b0.dq, p.rxv0);
            }
            if (d1) {
                error_u -= SolverVec3::dot(b1.dp, p.tangent_u) + SolverVec3::dot(b1.dq, p.rxu1);
                error_v -= SolverVec3::dot(b1.dp, p.tangent_v) + SolverVec3::dot(b1.dq, p.rxv1);
            }
            SolverReal push_u = -kPositionStaticFrictionStiffness * p.mass_u * error_u;
            SolverReal push_v = -kPositionStaticFrictionStiffness * p.mass_v * error_v;

            // Friction cone: outside the static cone, clip to the dynamic one.
            if (max_push < SolverReal(1.e-4)) {
                push_u = -p.push_u;
                push_v = -p.push_v;
                p.push_u = p.push_v = 0;
                p.friction_ratio = 0;
            } else {
                SolverReal net_u = p.push_u + push_u, net_v = p.push_v + push_v;
                const SolverReal net_sq = net_u * net_u + net_v * net_v;
                const SolverReal limit = static_friction * max_push;
                p.friction_ratio = 1;
                if (net_sq > limit * limit) {
                    const SolverReal multiplier = dynamic_friction * max_push / dm::sqrt(net_sq);
                    net_u *= multiplier;
                    net_v *= multiplier;
                    push_u = net_u - p.push_u;
                    push_v = net_v - p.push_v;
                    p.friction_ratio = multiplier;
                }
                p.push_u = net_u;
                p.push_v = net_v;
            }
            const SolverVec3 push = p.tangent_u * push_u + p.tangent_v * push_v;
            if (d0) {
                b0.dp += push * inv_m[0];
                b0.dq += p.uang0 * push_u + p.vang0 * push_v;
            }
            if (d1) {
                b1.dp += push * -inv_m[1];
                b1.dq += p.uang1 * -push_u + p.vang1 * -push_v;
            }
        }
    }

    SolverReal velocity_error(const SolverVec3& axis, const SolverVec3& rx0, const SolverVec3& rx1) const
    {
        const SolverBodyState& b0 = *body[0].body;
        const SolverBodyState& b1 = *body[1].body;
        return SolverVec3::dot(b0.v - b1.v, axis) + SolverVec3::dot(b0.w, rx0) - SolverVec3::dot(b1.w, rx1);
    }

    void solve_velocity(SolverReal dt, bool apply_friction)
    {
        const SolverReal friction = (apply_friction && dt > 0) ? velocity_friction : 0;
        SolverBodyState& b0 = *body[0].body;
        SolverBodyState& b1 = *body[1].body;
        const bool d0 = dynamic(0), d1 = dynamic(1);
        for (uint32_t i = 0; i < num_points; ++i) {
            ContactSolverPoint& p = points[i];
            const bool solve_normal = p.push_normal > 0;
            const bool solve_tangent = friction > 0 && (solve_normal || p.delta_normal < 0);
            if (!solve_normal && !solve_tangent) continue;
            const SolverReal min_impulse = -p.push_normal / dt < 0 ? -p.push_normal / dt : 0;

            const SolverReal error_n =
                solve_normal ? -p.target_velocity + velocity_error(p.normal, p.rxn0, p.rxn1) : 0;
            SolverReal error_u = 0, error_v = 0;
            if (solve_tangent) {
                error_u = velocity_error(p.tangent_u, p.rxu0, p.rxu1);
                error_v = velocity_error(p.tangent_v, p.rxv0, p.rxv1);
            }

            SolverReal normal = -p.mass_normal * error_n;
            if (p.impulse_normal + normal < min_impulse) normal = min_impulse - p.impulse_normal;
            p.impulse_normal += normal;

            SolverReal impulse_u = 0, impulse_v = 0;
            if (solve_tangent) {
                impulse_u = -kVelocityStaticFrictionStiffness * p.mass_u * error_u;
                impulse_v = -kVelocityStaticFrictionStiffness * p.mass_v * error_v;
                const SolverReal total_normal = p.impulse_normal + p.push_normal / dt;
                const SolverReal floor = min_friction_push_out / dt;
                const SolverReal limit = friction * (floor > total_normal ? floor : total_normal);
                const SolverReal net_u = p.impulse_u + p.push_u / dt;
                const SolverReal net_v = p.impulse_v + p.push_v / dt;
                const SolverReal sq = (net_u + impulse_u) * (net_u + impulse_u) +
                                      (net_v + impulse_v) * (net_v + impulse_v);
                if (sq > limit * limit + SolverReal(1.e-8)) {
                    const SolverReal scale = limit / dm::sqrt(sq);
                    impulse_u = (net_u + impulse_u) * scale - net_u;
                    impulse_v = (net_v + impulse_v) * scale - net_v;
                    p.friction_ratio = scale;
                }
                p.impulse_u += impulse_u;
                p.impulse_v += impulse_v;
            }

            const SolverVec3 impulse = p.normal * normal + p.tangent_u * impulse_u + p.tangent_v * impulse_v;
            if (d0) {
                b0.v += impulse * inv_m[0];
                b0.w += p.nang0 * normal + p.uang0 * impulse_u + p.vang0 * impulse_v;
            }
            if (d1) {
                b1.v += impulse * -inv_m[1];
                b1.w += p.nang1 * -normal + p.uang1 * -impulse_u + p.vang1 * -impulse_v;
            }
        }
    }
};

}  // namespace phys
}  // namespace ages

#endif
