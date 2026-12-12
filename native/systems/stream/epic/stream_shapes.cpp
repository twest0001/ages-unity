// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/WorldPartition/WorldPartitionStreamingSource.h,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionStreamingSource.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// See stream_shapes.hpp for the changes.
#include "epic/stream_shapes.hpp"

#include <math.h>

#include "ages/core/dmath.hpp"

namespace ages {
namespace stream {

namespace dm = ages::dmath;

namespace {

constexpr float kSphereEpsilon = 1e-4f;
constexpr float kNearlyZero = 1e-4f;

float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

}  // namespace

bool sector_is_sphere(float angle) { return angle >= dm::kTwoPi - kSphereEpsilon; }

SectorTest make_sector_test(float axis_u, float axis_v, float angle)
{
    SectorTest t = {};
    const float len = dm::sqrt(axis_u * axis_u + axis_v * axis_v);
    if (sector_is_sphere(angle) || !(len > 1e-6f)) return t;  // a vertical axis cannot be tested on the ground
    t.axis_u = axis_u / len;
    t.axis_v = axis_v / len;
    t.sin_half = dm::sin(angle * 0.5f);
    t.inv_sin_half = dm::sin((dm::kTwoPi - angle) * 0.5f);
    t.mode = angle <= dm::kPi ? 1u : 2u;
    return t;
}

bool sector_angle_intersects_box(const SectorTest& t, float cu, float cv, const float box_min[2],
                                 const float box_max[2])
{
    if (t.mode == 0) return true;

    // Directions from the centre to the four corners.
    float du[4] = {box_min[0] - cu, box_max[0] - cu, box_max[0] - cu, box_min[0] - cu};
    float dv[4] = {box_min[1] - cv, box_min[1] - cv, box_max[1] - cv, box_max[1] - cv};
    float sines[4], cosines[4];
    for (int i = 0; i < 4; ++i) {
        const float len_sq = du[i] * du[i] + dv[i] * dv[i];
        const float inv = len_sq > 1e-16f ? 1.0f / dm::sqrt(len_sq) : 0.0f;
        du[i] *= inv;
        dv[i] *= inv;
        sines[i] = t.axis_u * dv[i] - t.axis_v * du[i];
        cosines[i] = t.axis_u * du[i] + t.axis_v * dv[i];
    }

    if (t.mode == 1) {
        const float s = t.sin_half;
        // Reject completely left or completely right.
        if (sines[0] < -s && sines[1] < -s && sines[2] < -s && sines[3] < -s) return false;
        if (sines[0] > s && sines[1] > s && sines[2] > s && sines[3] > s) return false;
        // Reject the backward half circle.
        if (cosines[0] < 0 && cosines[1] < 0 && cosines[2] < 0 && cosines[3] < 0) return false;
    } else {
        // Include the forward half circle.
        if (cosines[0] >= 0 || cosines[1] >= 0 || cosines[2] >= 0 || cosines[3] >= 0) return true;
        // Reject boxes completely inside the inverted cone.
        const float s = t.inv_sin_half;
        bool inside = true;
        for (int i = 0; i < 4; ++i) {
            const float inv_sine = -sines[i];  // cross(-axis, corner)
            inside = inside && inv_sine > -s && inv_sine < s;
        }
        if (inside) return false;
    }
    return true;
}

bool sector_intersects_box(const SectorTest& t, float cu, float cv, float radius, const float box_min[2],
                           const float box_max[2])
{
    // First check if the box intersects the radius.
    const float u = clampf(cu, box_min[0], box_max[0]) - cu;
    const float v = clampf(cv, box_min[1], box_max[1]) - cv;
    if (u * u + v * v > radius * radius) return false;
    return sector_angle_intersects_box(t, cu, cv, box_min, box_max);
}

ages_quat rotation_about_up(ages_quat q, ages_vec3 up)
{
    const float d = q.x * up.x + q.y * up.y + q.z * up.z;
    const ages_quat twist = {up.x * d, up.y * d, up.z * d, q.w};
    return dm::quat_normalize(twist);
}

bool shape_to_sector(const ages_space& space, const ages_stream_source& source, const ages_stream_shape* shape,
                     float grid_loading_range, bool project_2d, SphericalSector* out)
{
    float radius = grid_loading_range;
    float angle = dm::kTwoPi;
    ages_vec3 offset = {0.0f, 0.0f, 0.0f};
    ages_quat local = dm::quat_identity();
    if (shape) {
        if (shape->flags & AGES_STREAM_SHAPE_GRID_RANGE) radius = grid_loading_range * shape->range_scale;
        else radius = shape->radius;
        if (shape->flags & AGES_STREAM_SHAPE_SECTOR)
            angle = shape->sector_angle < dm::kTwoPi ? shape->sector_angle : dm::kTwoPi;
        offset = shape->local_offset;
        local = dm::quat_normalize(shape->local_rotation);
    }
    radius += source.extra_radius;
    if (!(radius > kNearlyZero) || !(angle > kNearlyZero)) return false;

    ages_quat rotation = dm::quat_normalize(source.rotation);
    if (project_2d) {
        rotation = rotation_about_up(rotation, space.up);
        local = rotation_about_up(local, space.up);
        offset = dm::sub(offset, dm::scale(space.up, dm::dot(offset, space.up)));
    }
    out->center = dm::add(source.position, dm::quat_rotate(rotation, offset));
    out->axis = dm::normalize(dm::quat_rotate(rotation, dm::quat_rotate(local, space.forward)), space.forward);
    out->radius = radius;
    out->angle = angle;
    return true;
}

void update_quantized(QuantizedSource* q, ages_vec3 location, ages_quat rotation, float location_quantum,
                      float rotation_quantum)
{
    // Only update when the value changes enough, to avoid the case where a
    // source sits on the edge of a quantization unit.
    if (!(dm::distance(location, q->location) <= location_quantum)) q->location = location;

    const ages_quat r = dm::quat_normalize(rotation);
    float d = r.x * q->rotation.x + r.y * q->rotation.y + r.z * q->rotation.z + r.w * q->rotation.w;
    d = fabsf(d);
    if (d > 1.0f) d = 1.0f;
    const float between = 2.0f * dm::atan2(dm::sqrt(1.0f - d * d), d);
    if (!(between <= rotation_quantum)) q->rotation = r;
}

uint64_t hash_bytes(uint64_t seed, const void* data, uint64_t size)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = seed;
    for (uint64_t i = 0; i < size; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

uint64_t hash_source(uint64_t seed, const ages_stream_source& source, const ages_stream_shape* shapes,
                     const QuantizedSource& q, float location_quantum)
{
    uint64_t h = seed;
    h = hash_bytes(h, &source.id, sizeof source.id);
    h = hash_bytes(h, &source.target_state, sizeof source.target_state);
    h = hash_bytes(h, &source.flags, sizeof source.flags);
    h = hash_bytes(h, &source.priority, sizeof source.priority);
    h = hash_bytes(h, &source.grid_mask, sizeof source.grid_mask);
    h = hash_bytes(h, &source.extra_radius, sizeof source.extra_radius);
    h = hash_bytes(h, &source.shape_count, sizeof source.shape_count);
    for (uint32_t i = 0; i < source.shape_count; ++i) {
        const ages_stream_shape& s = shapes[source.shape_first + i];
        h = hash_bytes(h, &s.local_offset, sizeof s.local_offset);
        h = hash_bytes(h, &s.radius, sizeof s.radius);
        h = hash_bytes(h, &s.local_rotation, sizeof s.local_rotation);
        h = hash_bytes(h, &s.range_scale, sizeof s.range_scale);
        h = hash_bytes(h, &s.sector_angle, sizeof s.sector_angle);
        h = hash_bytes(h, &s.flags, sizeof s.flags);
    }
    const float location[3] = {q.location.x, q.location.y, q.location.z};
    for (float c : location) {
        const float bucket = location_quantum > 0.0f ? floorf(c / location_quantum) : c;
        h = hash_bytes(h, &bucket, sizeof bucket);
    }
    h = hash_bytes(h, &q.rotation, sizeof q.rotation);
    return h;
}

}  // namespace stream
}  // namespace ages
