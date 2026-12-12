// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/Private/riglogic/rbf/cpu/RBFSolver.cpp, InterpolativeRBFSolver.cpp, AdditiveRBFSolver.cpp, CPURBFBehaviorEvaluator.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Pose drivers: radial basis function solvers and the pose controllers fed by
// their weights.

#include "ages/epic/ages_facerig_epic.h"
#include "ages/core/dmath.hpp"

#include <stddef.h>

namespace dm = ages::dmath;

namespace {

float absolute(float v) { return v < 0.0f ? -v : v; }

// e^x for x <= 0, the same bits on every platform (libm's differ).
float exp_nonpositive(float x)
{
    if (!(x > -87.0f)) return 0.0f;
    const int32_t k = int32_t(x * 1.44269504f - 0.5f);
    const float r = (x - float(k) * 0.693145752f) - float(k) * 1.42860677e-6f;
    const float p = 1.0f + r * (1.0f + r * (0.5f + r * (1.0f / 6.0f + r * (1.0f / 24.0f
                    + r * (1.0f / 120.0f + r * (1.0f / 720.0f))))));
    const uint32_t bits = uint32_t(k + 127) << 23;
    float scale;
    __builtin_memcpy(&scale, &bits, sizeof(scale));
    return p * scale;
}

// Leaves the swing of q about `axis`. A half turn about a perpendicular axis has
// no defined swing here (the source divides by zero); q is then left alone.
void to_swing(float* q, uint32_t axis)
{
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float t = axis == 0 ? x : (axis == 1 ? y : z);
    const float s = -dm::sqrt(t * t + w * w);
    if (s == 0.0f) return;
    q[3] = s;
    if (axis == 0) {
        q[2] = (w * z + x * y) / s;
        q[1] = (w * y - x * z) / s;
        q[0] = 0.0f;
    } else if (axis == 1) {
        q[2] = (w * z - y * x) / s;
        q[1] = 0.0f;
        q[0] = (w * x + y * z) / s;
    } else {
        q[2] = 0.0f;
        q[1] = (w * y + z * x) / s;
        q[0] = (w * x - z * y) / s;
    }
}

void to_twist(float* q, uint32_t axis)
{
    q[(axis + 1u) % 3u] = 0.0f;
    q[(axis + 2u) % 3u] = 0.0f;
    const float magnitude = dm::sqrt(q[axis] * q[axis] + q[3] * q[3]);
    if (magnitude == 0.0f) {
        q[axis] = 0.0f;
        q[3] = 1.0f;
        return;
    }
    q[axis] /= magnitude;
    q[3] /= magnitude;
}

void convert(float* values, uint32_t count, uint32_t method, uint32_t axis)
{
    for (uint32_t i = 0; i + 4u <= count; i += 4u) {
        if (method == AGES_FACERIG_DISTANCE_SWING) to_swing(values + i, axis);
        else if (method == AGES_FACERIG_DISTANCE_TWIST) to_twist(values + i, axis);
    }
}

// Twist angle in [-pi, pi] of a quaternion made by to_twist.
float twist_angle(const float* q)
{
    float angle = 2.0f * dm::atan2(q[0] + q[1] + q[2], q[3]);
    if (angle > dm::kPi) angle -= dm::kTwoPi;
    else if (angle < -dm::kPi) angle += dm::kTwoPi;
    return angle;
}

float arc_length(const float* a, const float* b)
{
    const float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    const float dot_sq = dot * dot;
    if (dot_sq > 1.0f) return 0.0f;
    const float c = 2.0f * dot_sq - 1.0f;
    return dm::atan2(dm::sqrt(1.0f - c * c), c);
}

float distance(const float* target, const float* input, uint32_t count, uint32_t method)
{
    float sum = 0.0f;
    if (method == AGES_FACERIG_DISTANCE_EUCLIDEAN) {
        for (uint32_t i = 0; i < count; ++i) sum += (target[i] - input[i]) * (target[i] - input[i]);
    } else {
        for (uint32_t i = 0; i + 4u <= count; i += 4u) {
            const float d = method == AGES_FACERIG_DISTANCE_TWIST ? twist_angle(target + i) - twist_angle(input + i)
                                                                  : arc_length(target + i, input + i);
            sum += d * d;
        }
    }
    return dm::sqrt(sum);
}

float kernel(float value, float width, uint32_t function)
{
    float r;
    switch (function) {
    case AGES_FACERIG_KERNEL_GAUSSIAN: return exp_nonpositive(-value / (width * width));
    case AGES_FACERIG_KERNEL_EXPONENTIAL: return exp_nonpositive(-2.0f * value / width);
    case AGES_FACERIG_KERNEL_CUBIC: {
        const float t = value / width;
        r = 1.0f - t * (t * t);
        break;
    }
    case AGES_FACERIG_KERNEL_QUINTIC: {
        const float t = value / width;
        r = 1.0f - t * (t * (t * (t * t)));
        break;
    }
    default: r = 1.0f - value / width; break;
    }
    return r > 0.0f ? r : 0.0f;
}

// LU decomposition with implicit pivoting; false for a matrix with a zero row.
bool decompose(float* a, uint32_t n, uint32_t* permute, float* scale)
{
    for (uint32_t i = 0; i < n; ++i) {
        float row_max = 0.0f;
        for (uint32_t j = 0; j < n; ++j)
            if (absolute(a[i * n + j]) > row_max) row_max = absolute(a[i * n + j]);
        if (row_max == 0.0f) return false;
        scale[i] = 1.0f / row_max;
    }
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < j; ++i) {
            float sum = a[i * n + j];
            for (uint32_t k = 0; k < i; ++k) sum -= a[i * n + k] * a[k * n + j];
            a[i * n + j] = sum;
        }
        uint32_t i_max = 0;
        float col_max = 0.0f;
        for (uint32_t i = j; i < n; ++i) {
            float sum = a[i * n + j];
            for (uint32_t k = 0; k < j; ++k) sum -= a[i * n + k] * a[k * n + j];
            a[i * n + j] = sum;
            const float t = scale[i] * absolute(sum);
            if (t >= col_max) {
                col_max = t;
                i_max = i;
            }
        }
        if (j != i_max) {
            for (uint32_t k = 0; k < n; ++k) {
                const float t = a[i_max * n + k];
                a[i_max * n + k] = a[j * n + k];
                a[j * n + k] = t;
            }
            scale[i_max] = scale[j];
        }
        permute[j] = i_max;
        if (a[j * n + j] == 0.0f) a[j * n + j] = 1.0e-20f;
        if (j != n - 1u) {
            const float t = 1.0f / a[j * n + j];
            for (uint32_t i = j + 1u; i < n; ++i) a[i * n + j] *= t;
        }
    }
    return true;
}

void substitute(const float* a, uint32_t n, const uint32_t* permute, float* b)
{
    uint32_t ii = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t ip = permute[i];
        float sum = b[ip];
        b[ip] = b[i];
        if (ii) {
            for (uint32_t j = ii - 1u; j < i; ++j) sum -= a[i * n + j] * b[j];
        } else if (sum != 0.0f) {
            ii = i + 1u;
        }
        b[i] = sum;
    }
    for (uint32_t i = n; i-- > 0;) {
        float sum = b[i];
        for (uint32_t j = i + 1u; j < n; ++j) sum -= a[i * n + j] * b[j];
        b[i] = sum / a[i * n + i];
    }
}

// weights [pose_count]; scratch [pose_count]; input is converted in place.
void solve(const ages_facerig_epic_pose_data& data, const ages_facerig_epic_solver& s, float* input,
           float* scratch, float* weights)
{
    const uint32_t n = s.pose_count;
    convert(input, s.input_count, s.distance_method, s.twist_axis);
    const bool interpolative = s.solver_type == AGES_FACERIG_POSE_INTERPOLATIVE;
    float* raw = interpolative ? scratch : weights;
    const float* targets = data.floats + s.target_offset;
    for (uint32_t t = 0; t < n; ++t)
        raw[t] = kernel(distance(targets + size_t(t) * s.input_count, input, s.input_count, s.distance_method),
                        s.radius, s.weight_function);
    if (interpolative) {
        const float* coefficients = data.floats + s.coefficient_offset;
        for (uint32_t i = 0; i < n; ++i) {
            float w = 0.0f;
            for (uint32_t j = 0; j < n; ++j) w += coefficients[i * n + j] * raw[j];
            weights[i] = w < 0.0f ? 0.0f : (w > 1.0f ? 1.0f : w);
        }
    }
    float sum = 0.0f;
    for (uint32_t i = 0; i < n; ++i) sum += weights[i];
    float ratio = 1.0f;
    if (sum > 1.0f || s.normalize_method == AGES_FACERIG_NORMALIZE_ALWAYS) ratio = 1.0f / sum;
    for (uint32_t i = 0; i < n; ++i) {
        const float w = weights[i] * ratio * data.poses[data.solver_poses[s.pose_offset + i]].scale;
        weights[i] = w > s.weight_threshold ? w : 0.0f;
    }
}

}  // namespace

void ages_facerig_epic_rbf_prepare(ages_facerig_epic_solver* solver, int32_t automatic_radius,
                                   float* targets, float* coefficients, float* work, uint32_t* permute)
{
    const uint32_t n = solver->pose_count, width = solver->input_count;
    const uint32_t method = solver->distance_method;
    for (uint32_t t = 0; t < n; ++t) convert(targets + size_t(t) * width, width, method, solver->twist_axis);
    if (automatic_radius) {
        float sum = 0.0f;
        for (uint32_t i = 0; i < n; ++i)
            for (uint32_t j = i + 1u; j < n; ++j)
                sum += distance(targets + size_t(j) * width, targets + size_t(i) * width, width, method);
        const float pairs = float(n) * float(n - 1u) / 2.0f;
        solver->radius = pairs > 0.0f ? sum / pairs : 0.0f; // the caller rejects 0
    }
    if (solver->solver_type != AGES_FACERIG_POSE_INTERPOLATIVE || !(solver->radius > 0.0f)) return;
    for (uint32_t i = 0; i < n; ++i)
        for (uint32_t j = i; j < n; ++j) {
            const float d = distance(targets + size_t(j) * width, targets + size_t(i) * width, width, method);
            coefficients[i * n + j] = coefficients[j * n + i] = kernel(d, solver->radius, solver->weight_function);
        }
    // Invert: LU into `work`, then one substitution per column.
    float* scale = work + size_t(n) * n;
    float* column = scale + n;
    for (uint32_t i = 0; i < n * n; ++i) work[i] = coefficients[i];
    if (!decompose(work, n, permute, scale)) return;
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) column[i] = i == j ? 1.0f : 0.0f;
        substitute(work, n, permute, column);
        for (uint32_t i = 0; i < n; ++i) coefficients[i * n + j] = column[i];
    }
}

uint32_t ages_facerig_epic_ext_scratch_floats(const ages_facerig_epic_rig* rig)
{
    const auto* data = static_cast<const ages_facerig_epic_pose_data*>(rig->pose_drivers);
    uint32_t most = 0;
    for (uint32_t i = 0; data && i < data->solver_count; ++i) {
        const uint32_t need = data->solvers[i].input_count + 2u * data->solvers[i].pose_count;
        if (need > most) most = need;
    }
    return most;
}

void ages_facerig_epic_pose_drivers(const ages_facerig_epic_rig* rig, uint32_t lod, float* inputs,
                                    float* scratch)
{
    const auto* data = static_cast<const ages_facerig_epic_pose_data*>(rig->pose_drivers);
    if (!data) return;
    for (uint32_t index = 0; index < data->lod_solver_counts[lod]; ++index) {
        const ages_facerig_epic_solver& s = data->solvers[index];
        const uint16_t* poses = data->solver_poses + s.pose_offset;
        for (uint32_t i = 0; i < s.pose_count; ++i) {
            const ages_facerig_epic_pose& pose = data->poses[poses[i]];
            for (uint32_t o = 0; o < pose.output_count; ++o) inputs[data->outputs[pose.output_offset + o]] = 0.0f;
        }
        float* input = scratch;
        float* weights = input + s.input_count;
        float* kernels = weights + s.pose_count;
        for (uint32_t i = 0; i < s.input_count; ++i) input[i] = inputs[data->indices[s.input_offset + i]];
        solve(*data, s, input, kernels, weights);
        for (uint32_t i = 0; i < s.pose_count; ++i) {
            const ages_facerig_epic_pose& pose = data->poses[poses[i]];
            float multiplier = 1.0f;
            for (uint32_t k = 0; k < pose.input_count; ++k) multiplier *= inputs[data->indices[pose.input_offset + k]];
            for (uint32_t o = 0; o < pose.output_count; ++o)
                inputs[data->outputs[pose.output_offset + o]] +=
                    data->weights[pose.output_offset + o] * weights[i] * multiplier;
        }
    }
}
