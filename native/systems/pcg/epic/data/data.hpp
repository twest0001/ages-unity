// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/PCGData.h, Public/Data/PCGSpatialData.h,
//   PCGBasePointData.h, PCGParamData.h, PCGSplineData.h, PCGLandscapeData.h, PCGVolumeData.h,
//   PCGUnionData.h, PCGIntersectionData.h, PCGDifferenceData.h, PCGProjectionData.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The data kinds behind DataVTable. Items are immutable once published; point
// indices are built lazily and installed atomically.
#ifndef AGES_PCG_EPIC_DATA_HPP
#define AGES_PCG_EPIC_DATA_HPP

#include "ages/ages_pcg_nodes.h"
#include "epic/data/selector.hpp"
#include "src/iface/pcg_data.hpp"
#include "src/iface/pcg_node.hpp"

namespace ages {
namespace pcg {

struct PointIndex;

struct PcgData : Data {
    ages::Host host;
    Frame frame;
    AttrTable elements;  // per point / row / vertex / control point
    AttrTable domain;    // the data domain, one row
    Selector last;       // most recently written attribute ("@Last")
    double seed_quantum; // host units per step of position-derived seeds
};

struct PointData : PcgData {
    PointArray points;
    PointIndex* index;  // atomic; see point_index()
};

struct ParamData : PcgData {};

struct HeightfieldData : PcgData {
    Xform transform;  // local -> world, canonical
    uint32_t nx, ny;
    double sx, sy;                // canonical spacing along right / forward
    ages::Array<double> heights;  // canonical local up, nx * ny, row-major (j, i)
    ages::Array<Vec3> normals;    // world unit normals (canonical); empty = from heights
    ages::Array<uint32_t> layer_names;
    ages::Array<float> layer_weights;  // layer, then sample
};

struct SplinePoint {
    Vec3 position, arrive, leave;  // canonical, local
    Quat rotation;
    Vec3 scale;
    int32_t interp;
    int32_t _pad;
};
struct SplineData : PcgData {
    Xform transform;
    bool closed;
    ages::Array<SplinePoint> control;
    ages::Array<float> reparam;  // arc length at evenly spaced keys
    uint32_t reparam_steps;      // per segment
};

struct VolumeData : PcgData {
    Xform transform;  // box frame, canonical
    Vec3 half_extents;
    float steepness;
    Box clip;  // canonical world box also required (half-open); the INPUT node's cell
};

struct MeshData : PcgData {
    Xform transform;
    ages::Array<Vec3> positions;  // canonical, local
    ages::Array<Vec3> normals;    // optional
    ages::Array<Vec4> colors;     // optional
    ages::Array<Vec2> uvs;        // optional
    ages::Array<uint32_t> indices;
};

struct HostSurfaceData : PcgData {
    Box volume;  // canonical world box the surface covers
    Vec3 ray_direction;
    double ray_length;
    uint32_t layer_mask, query_flags, hit_object_name;
    uint64_t serial;  // new for every item: what the host's world holds can change
};

enum : uint32_t { COMPOSITE_UNION = 1, COMPOSITE_INTERSECTION, COMPOSITE_DIFFERENCE, COMPOSITE_PROJECTION };

struct CompositeData : PcgData {
    uint32_t type;
    // difference: children[0] is the source, the rest are subtracted.
    // projection: children[0] is the source, children[1] the target.
    ages::Array<Data*> children;
    uint32_t union_type, density_function;
    uint32_t keep_zero_density;  // difference and intersection
    ages_pcg_projection_settings projection;
    ages::Array<uint32_t> projection_attributes;  // include/exclude list
};

/* ---- creation (refs 0, crc 0) ---------------------------------------------- */
PointData* point_data_new(ages::Host& host, const Frame& frame);
ParamData* param_data_new(ages::Host& host, const Frame& frame);
HeightfieldData* heightfield_data_new(ages::Host& host, const Frame& frame);
SplineData* spline_data_new(ages::Host& host, const Frame& frame);
VolumeData* volume_data_new(ages::Host& host, const Frame& frame);
MeshData* mesh_data_new(ages::Host& host, const Frame& frame);
HostSurfaceData* host_surface_data_new(ages::Host& host, const Frame& frame);
CompositeData* composite_data_new(ages::Host& host, const Frame& frame, uint32_t type);
void data_free(Data* d);  // for items never published

// Tags, data-domain attributes and "@Last" of `src` onto `dst`.
bool data_inherit(PcgData* dst, const PcgData* src);
// A point item that shares `src`'s columns (for nodes that modify points).
PointData* point_data_clone(const PointData* src);
// An unpublished copy of any item, to give it other tags or attributes. A
// composite copy holds the same children without references to them.
PcgData* data_clone(const Data* src);
// Points `indices[0..n)` of `src`, with their attributes.
PointData* point_data_gather(const PointData* src, const uint32_t* indices, uint32_t n);

AccessTarget access(PcgData* d);
inline AccessTarget access(const PcgData* d) { return access(const_cast<PcgData*>(d)); }

inline uint32_t data_kind(const Data* d) { return d->vt->kind; }
inline bool is_points(const Data* d) { return d->vt->kind == AGES_PCG_DATA_POINT; }
inline const PointData* as_points(const Data* d) { return static_cast<const PointData*>(d); }
inline const PcgData* as_pcg(const Data* d) { return static_cast<const PcgData*>(d); }

}  // namespace pcg
}  // namespace ages

#endif
