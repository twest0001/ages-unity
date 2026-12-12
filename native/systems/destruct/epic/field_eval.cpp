// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Field/FieldSystemNodes.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Differences from 5.9: nodes are records in a flat array; noise and random
// vectors are our own seeded hashes (5.9 uses its Perlin noise and a global
// random stream); the box takes half extents. The field_eval caller validates
// that child indices are below their parent's and of the right result type.
#include "ages/epic/ages_destruct_epic.h"

#include <stddef.h>

#include "ages/core/dmath.hpp"

namespace ages::destruct::epic {

namespace {

float falloff(int32_t type, float f)
{
    switch (type) {
    case AGES_DESTRUCT_FALLOFF_LINEAR: return f;
    case AGES_DESTRUCT_FALLOFF_SQUARED: return f * f;
    case AGES_DESTRUCT_FALLOFF_INVERSE: return 2.0f * (1.0f - 1.0f / (f + 1.0f));
    case AGES_DESTRUCT_FALLOFF_LOGARITHMIC: {
        // log2(f + 1) for f in [0, 1], without libm (a series in x = f / (f + 2)).
        const float x = f / (f + 2.0f), x2 = x * x;
        const float ln = 2.0f * x * (1.0f + x2 * (1.0f / 3.0f + x2 * (0.2f + x2 * (1.0f / 7.0f + x2 / 9.0f))));
        return ln * 1.44269504f;
    }
    default: return 1.0f;
    }
}

// magnitude * (min + (max - min) * f), as 5.9's ScaleFunctionResult.
float scaled(const ages_destruct_field_node& n, float f)
{
    return n.magnitude * (n.min_range + (n.max_range - n.min_range) * falloff(n.falloff, f));
}

uint32_t hash(uint64_t seed, int32_t x, int32_t y, int32_t z)
{
    uint64_t h = seed ^ 0x9E3779B97F4A7C15ull;
    h = (h ^ uint32_t(x)) * 0xBF58476D1CE4E5B9ull;
    h = (h ^ uint32_t(y)) * 0x94D049BB133111EBull;
    h = (h ^ uint32_t(z)) * 0xBF58476D1CE4E5B9ull;
    return uint32_t(h >> 32);
}

float hash_unit(uint32_t h) { return float(h >> 8) * (1.0f / 16777216.0f); }

int32_t floor_int(float v)
{
    if (!(v > -2.0e9f)) return -2000000000;
    if (v > 2.0e9f) return 2000000000;
    const int32_t i = int32_t(v);
    return float(i) > v ? i - 1 : i;
}

// Value noise in [0, 1].
float noise(uint64_t seed, ages_vec3 p, float size)
{
    const float s = size > 0.0f ? 1.0f / size : 1.0f;
    const float x = p.x * s, y = p.y * s, z = p.z * s; // AGES-AXIS-OK: isotropic lattice
    const int32_t ix = floor_int(x), iy = floor_int(y), iz = floor_int(z);
    const float fx = x - float(ix), fy = y - float(iy), fz = z - float(iz);
    const float ux = fx * fx * (3.0f - 2.0f * fx), uy = fy * fy * (3.0f - 2.0f * fy), uz = fz * fz * (3.0f - 2.0f * fz);
    float corner[8];
    for (int32_t c = 0; c < 8; ++c)
        corner[c] = hash_unit(hash(seed, ix + (c & 1), iy + ((c >> 1) & 1), iz + ((c >> 2) & 1)));
    const float a = corner[0] + (corner[1] - corner[0]) * ux, b = corner[2] + (corner[3] - corner[2]) * ux;
    const float c = corner[4] + (corner[5] - corner[4]) * ux, d = corner[6] + (corner[7] - corner[6]) * ux;
    const float low = a + (b - a) * uy, high = c + (d - c) * uy;
    return low + (high - low) * uz;
}

float combine(int32_t op, float a, float b)
{
    switch (op) {
    case AGES_DESTRUCT_OP_MULTIPLY: return a * b;
    case AGES_DESTRUCT_OP_DIVIDE: return b != 0.0f ? a / b : 0.0f;
    case AGES_DESTRUCT_OP_ADD: return a + b;
    default: return a - b;
    }
}

bool node_is_vector(const ages_destruct_field_node* nodes, uint32_t index)
{
    // Walk culls down to the node that decides the type (children are below parents).
    while (nodes[index].type == AGES_DESTRUCT_FIELD_CULL && nodes[index].child_a >= 0)
        index = uint32_t(nodes[index].child_a);
    const int32_t t = nodes[index].type;
    return t == AGES_DESTRUCT_FIELD_UNIFORM_VECTOR || t == AGES_DESTRUCT_FIELD_RADIAL_VECTOR ||
           t == AGES_DESTRUCT_FIELD_RANDOM_VECTOR || t == AGES_DESTRUCT_FIELD_SUM_VECTOR;
}

} // namespace

bool field_is_vector(const ages_destruct_field_node* nodes, uint32_t node_count)
{
    return node_count > 0 && node_is_vector(nodes, node_count - 1);
}

void evaluate_field(const ages_destruct_field_node* nodes, uint32_t node_count, uint64_t seed,
                    const ages_vec3* positions, uint32_t count, float* out, float* scratch, uint32_t first_sample)
{
    if (!node_count || !count) return;
    // Each node owns count * 3 floats; scalar nodes use the first third.
    for (uint32_t k = 0; k < node_count; ++k) {
        const ages_destruct_field_node& n = nodes[k];
        float* r = scratch + size_t(k) * count * 3;
        const float* a = n.child_a >= 0 ? scratch + size_t(n.child_a) * count * 3 : nullptr;
        const float* b = n.child_b >= 0 ? scratch + size_t(n.child_b) * count * 3 : nullptr;
        for (uint32_t i = 0; i < count; ++i) {
            const ages_vec3 p = positions[i];
            ages_vec3 v{0.0f, 0.0f, 0.0f};
            float s = n.default_value;
            switch (n.type) {
            case AGES_DESTRUCT_FIELD_UNIFORM_SCALAR:
                s = n.magnitude;
                break;
            case AGES_DESTRUCT_FIELD_RADIAL_FALLOFF: {
                const float d = dmath::distance(p, n.position);
                if (n.radius > 0.0f && d < n.radius) s = scaled(n, 1.0f - d / n.radius);
                break;
            }
            case AGES_DESTRUCT_FIELD_PLANE_FALLOFF: {
                const float d = dmath::dot(dmath::sub(p, n.position), dmath::normalize(n.vector));
                if (n.radius > 0.0f && d < -1e-8f && d > -n.radius) s = scaled(n, 1.0f + d / n.radius);
                break;
            }
            case AGES_DESTRUCT_FIELD_BOX_FALLOFF: {
                const ages_vec3 local = dmath::quat_rotate(dmath::quat_conjugate(dmath::quat_normalize(n.rotation)),
                                                           dmath::sub(p, n.position));
                // Distance to the nearest face as a share of that axis' half extent.
                float f = 1.0f;
                const float l[3] = {local.x, local.y, local.z};    // AGES-AXIS-OK: box-local
                const float h[3] = {n.vector.x, n.vector.y, n.vector.z}; // AGES-AXIS-OK: box-local
                for (int axis = 0; axis < 3; ++axis) {
                    const float inside = h[axis] > 0.0f ? 1.0f - __builtin_fabsf(l[axis]) / h[axis] : -1.0f;
                    if (inside < f) f = inside;
                }
                if (f >= 0.0f) s = scaled(n, f);
                break;
            }
            case AGES_DESTRUCT_FIELD_NOISE:
                s = n.min_range + (n.max_range - n.min_range) * noise(seed, p, n.radius);
                break;
            case AGES_DESTRUCT_FIELD_UNIFORM_VECTOR:
                v = dmath::scale(n.vector, n.magnitude);
                break;
            case AGES_DESTRUCT_FIELD_RADIAL_VECTOR:
                v = dmath::scale(dmath::normalize(dmath::sub(p, n.position)), n.magnitude);
                break;
            case AGES_DESTRUCT_FIELD_RANDOM_VECTOR: {
                const int32_t sample = int32_t(first_sample + i);
                const ages_vec3 u{hash_unit(hash(seed, sample, 0, int32_t(k))) * 2.0f - 1.0f,
                                  hash_unit(hash(seed, sample, 1, int32_t(k))) * 2.0f - 1.0f,
                                  hash_unit(hash(seed, sample, 2, int32_t(k))) * 2.0f - 1.0f};
                v = dmath::scale(dmath::normalize(u), n.magnitude);
                break;
            }
            case AGES_DESTRUCT_FIELD_SUM_SCALAR:
                s = a && b ? combine(n.op, a[i], b[i]) : n.default_value;
                break;
            case AGES_DESTRUCT_FIELD_SUM_VECTOR:
                // child_a op child_b, component by component; magnitude scales the result.
                if (a && b)
                    v = dmath::scale(ages_vec3{combine(n.op, a[i * 3], b[i * 3]), combine(n.op, a[i * 3 + 1], b[i * 3 + 1]),
                                               combine(n.op, a[i * 3 + 2], b[i * 3 + 2])}, n.magnitude);
                break;
            case AGES_DESTRUCT_FIELD_CULL: {
                // Keep child_a where the culling field child_b is zero (INSIDE) or non-zero (OUTSIDE).
                const bool keep = !b || ((b[i] == 0.0f) == (n.op == AGES_DESTRUCT_CULL_INSIDE));
                if (node_is_vector(nodes, k)) {
                    if (a && keep) v = ages_vec3{a[i * 3], a[i * 3 + 1], a[i * 3 + 2]};
                } else if (a && keep) {
                    s = a[i];
                }
                break;
            }
            default:
                break;
            }
            if (node_is_vector(nodes, k)) {
                r[i * 3] = v.x;     // AGES-AXIS-OK: component storage
                r[i * 3 + 1] = v.y; // AGES-AXIS-OK: component storage
                r[i * 3 + 2] = v.z; // AGES-AXIS-OK: component storage
            } else {
                r[i] = s;
            }
        }
    }
    const uint32_t floats = field_is_vector(nodes, node_count) ? count * 3 : count;
    const float* result = scratch + size_t(node_count - 1) * count * 3;
    for (uint32_t i = 0; i < floats; ++i) out[i] = result[i];
}

} // namespace ages::destruct::epic
