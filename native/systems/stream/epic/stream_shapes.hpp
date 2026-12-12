// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Public/WorldPartition/WorldPartitionStreamingSource.h,
//           Engine/Source/Runtime/Engine/Private/WorldPartition/WorldPartitionStreamingSource.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Streaming source shapes: spherical sector against a ground box, shape to
// sector conversion, and the quantized change hash.
// Changes: ages_ types, radians, float; the box test takes a unit ground-plane
// axis with precomputed sines; the "2D" projection keeps the rotation about
// ages_space.up; the hash is FNV-1a over our source record, with one rotation
// angle between quaternions in place of the rotator Manhattan distance; replay
// and remote flags are gone.
#ifndef AGES_STREAM_EPIC_STREAM_SHAPES_HPP
#define AGES_STREAM_EPIC_STREAM_SHAPES_HPP

#include "ages/ages_stream.h"

namespace ages {
namespace stream {

// A sector in host space. angle >= 2*pi is a full sphere.
struct SphericalSector {
    ages_vec3 center;
    ages_vec3 axis;  // unit
    float radius;
    float angle;  // full cone angle, radians
};

// The angle part of the sector test, prepared for repeated boxes.
struct SectorTest {
    float axis_u, axis_v;  // unit ground-plane axis
    float sin_half;        // sin(angle / 2)
    float inv_sin_half;    // sin((2*pi - angle) / 2)
    uint32_t mode;         // 0 sphere, 1 angle <= pi, 2 angle > pi
};

bool sector_is_sphere(float angle);
SectorTest make_sector_test(float axis_u, float axis_v, float angle);

// True when the sector's angle does not exclude the box; the caller has already
// checked the radius. `cu, cv` is the sector centre.
bool sector_angle_intersects_box(const SectorTest& test, float cu, float cv, const float box_min[2],
                                 const float box_max[2]);

// Radius and angle together (a circle test, then the angle test).
bool sector_intersects_box(const SectorTest& test, float cu, float cv, float radius, const float box_min[2],
                           const float box_max[2]);

// `q` reduced to its rotation about the unit axis `up`.
ages_quat rotation_about_up(ages_quat q, ages_vec3 up);

// One shape of a source as a sector. `shape` null = the default sphere of the
// grid's loading range. False when the result is empty (zero radius or angle).
bool shape_to_sector(const ages_space& space, const ages_stream_source& source, const ages_stream_shape* shape,
                     float grid_loading_range, bool project_2d, SphericalSector* out);

// Source location and rotation as last used for the change hash: they only move
// when the source has moved further than the quantum, so a source sitting on a
// bucket edge does not flip the hash every frame.
struct QuantizedSource {
    ages_vec3 location;
    ages_quat rotation;
};

void update_quantized(QuantizedSource* q, ages_vec3 location, ages_quat rotation, float location_quantum,
                      float rotation_quantum);

uint64_t hash_bytes(uint64_t seed, const void* data, uint64_t size);  // FNV-1a 64

// Folds one source and its shapes into the query hash.
uint64_t hash_source(uint64_t seed, const ages_stream_source& source, const ages_stream_shape* shapes,
                     const QuantizedSource& q, float location_quantum);

}  // namespace stream
}  // namespace ages

#endif
