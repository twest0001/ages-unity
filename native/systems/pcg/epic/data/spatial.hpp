// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Data/PCGSpatialData.h, Private/Data/PCGSpatialData.cpp,
//   PCGBasePointData.cpp, PCGLandscapeData.cpp, ../Grid/PCGLandscapeCache.cpp, PCGSplineData.cpp,
//   PCGSplineStruct.cpp, PCGVolumeData.cpp, PCGUnionData.cpp, PCGIntersectionData.cpp,
//   PCGDifferenceData.cpp, PCGProjectionData.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Spatial queries. Query transforms, boxes and resulting points are canonical;
// point items themselves keep host axes. All queries are const and thread safe.
#ifndef AGES_PCG_EPIC_SPATIAL_HPP
#define AGES_PCG_EPIC_SPATIAL_HPP

#include "epic/data/data.hpp"

namespace ages {
namespace pcg {

// Attribute values picked up while sampling one point.
struct AttrRow {
    struct Item {
        uint32_t name_id;
        uint32_t _pad;
        Value value;
    };
    ages::Array<Item> items;

    void init(ages::Host host) { items.init(host, AGES_MEM_TEMP); }
    void clear() { items.clear(); }
    int32_t find(uint32_t name_id) const
    {
        for (uint32_t i = 0; i < items.size(); ++i)
            if (items[i].name_id == name_id) return int32_t(i);
        return -1;
    }
    bool set(uint32_t name_id, const Value& v)
    {
        const int32_t at = find(name_id);
        if (at >= 0) {
            items[uint32_t(at)].value = v;
            return true;
        }
        return items.push(Item{name_id, 0, v});
    }
    // Write all of `row` of `table`, creating columns (default = zero) as needed.
    // Columns this row lacks get the default.
    bool apply(AttrTable& table, uint32_t row, const Frame& frame) const;
};

enum : uint32_t { MERGE_MIN = 0, MERGE_MAX, MERGE_SUB, MERGE_ADD, MERGE_MUL, MERGE_DIV, MERGE_SOURCE, MERGE_TARGET };
// Combines `other` into `into` (metadata operation `op`, AGES_PCG_MDOP_*).
bool attr_row_merge(AttrRow& into, const AttrRow& other, uint32_t op, const Frame& frame);

// Canonical world bounds.
Box spatial_bounds(const Data* d);
// 0 points, 1 curves, 2 surfaces, 3 volumes.
int spatial_dimension(const Data* d);
// True if the data can be queried synchronously (no host surfaces inside).
bool spatial_samplable(const Data* d);

// Density at a query box. False when there is nothing there (density 0).
bool spatial_sample(const Data* d, const Xform& query, const Box& local_bounds, Point* out, AttrRow* attrs);
// Moves a query onto the data (surfaces along up, curves to the nearest point).
bool spatial_project(const Data* d, const Xform& query, const Box& local_bounds, const ProjectionFlags& flags, Point* out,
                     AttrRow* attrs);
// A point item representing the data (refs 0). Point items are cloned.
PointData* spatial_to_points(const Data* d);

/* ---- spline evaluation (canonical local) ------------------------------------ */
uint32_t spline_segments(const SplineData* s);
Vec3 spline_position(const SplineData* s, double key);
Vec3 spline_derivative(const SplineData* s, double key);
// World transform: forward along the curve, up from the control rotations.
Xform spline_transform(const SplineData* s, double key);
double spline_length(const SplineData* s);
double spline_key_at_distance(const SplineData* s, double distance);
double spline_distance_at_key(const SplineData* s, double key);
double spline_nearest_key(const SplineData* s, Vec3 world);
bool spline_build_reparam(SplineData* s);
// Inside the closed curve seen from above.
bool spline_interior(const SplineData* s, Vec3 world);
// Control point attributes interpolated at `key`.
bool spline_attributes(const SplineData* s, double key, AttrRow* attrs);
// Appends a canonical point and its attributes.
bool push_point(PointData* out, const Point& canonical, const AttrRow* attrs);

/* ---- heightfields ------------------------------------------------------------ */
// Height (local up) and world normal at a local (right, forward) position.
bool heightfield_at(const HeightfieldData* h, double lx, double ly, double* height, Vec3* normal, AttrRow* layers);
// Surface frame from a normal, as the original builds landscape tangents.
Quat surface_rotation(Vec3 normal);

/* ---- seeds ------------------------------------------------------------------- */
// Host units per position-seed step used by data built from sources.
double default_seed_quantum(const ages_space& space);

}  // namespace pcg
}  // namespace ages

#endif
