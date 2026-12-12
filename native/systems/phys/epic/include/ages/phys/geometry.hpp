// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/ImplicitObjectType.h, ImplicitObject.h,
//           Sphere.h, Box.h, Capsule.h, Convex.h, TriangleMeshImplicitObject.h, HeightField.h,
//           ImplicitObjectScaled.h, MassProperties.h, GeometryQueries.h, Collision/ContactPoint.h,
//           Collision/ContactPointsMiscShapes.h; Private/Chaos/CollisionOneShotManifolds*.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
//
// ages_physcore internal contract (lead-owned): the collision layer Track A builds and
// Track B (and later cloth, vehicle, destruction) consume.
//
// ADAPT notes: Chaos's FImplicitObject class hierarchy (virtual queries, ref-counted
// pointers, TImplicitObjectScaled/Instanced wrappers) becomes one tagged GeomRef that
// points at immutable cooked data, with free functions that switch on the type. No
// virtual functions anywhere (they would pull __cxa_pure_virtual / operator delete
// from libstdc++). One-shot manifold builders write into a ManifoldSink instead of
// FPBDCollisionConstraint::AddOneshotManifoldContact, so this layer knows nothing about
// the solver.
#ifndef AGES_PHYS_GEOMETRY_HPP
#define AGES_PHYS_GEOMETRY_HPP

#include "ages/phys/math.hpp"

namespace ages {
namespace phys {

// Values match Chaos::ImplicitObjectType for the kinds we keep (debug readability only).
enum class GeomType : uint8_t {
    Sphere = 0,
    Box = 1,
    Capsule = 3,
    Convex = 8,
    TriangleMesh = 11,
    HeightField = 12,
};

// Cooked, immutable, pointer-free data (layout owned by Track A, inside the cooked
// blob; DESIGN section 4.1). Views are created once at geometry_register.
struct ConvexData;      // FConvex: planes, vertices, half-edge structure (FConvexStructureData), margin, local bounds, volume, CoM, inertia
struct MeshData;        // FTriangleMeshImplicitObject: vertices, triangles (16- or 32-bit), BVH (FTrimeshBVH), material indices, flags
struct HeightFieldData; // FHeightField: heights (quantised uint16 + scale), material indices, min/max BVH, cell holes

// A shape's geometry as the solver and queries see it: a primitive by value (TSphere,
// TBox, FCapsule), or a cooked asset by pointer, with the instance scale
// (TImplicitObjectScaled) and margin.
struct GeomRef {
    GeomType type;
    uint8_t flags;            // kGeomFlag*
    uint16_t _pad0;
    uint32_t _pad1;
    const void* data;         // Convex: ConvexData; TriangleMesh: MeshData; HeightField: HeightFieldData
    Vec3 p0;                  // Sphere: centre; Box: min (core box shrunk by margin); Capsule: x0
    Vec3 p1;                  // Box: max; Capsule: x1
    Real radius;              // Sphere, Capsule
    Real margin;              // Box, Convex (and scaled convex)
    Vec3 scale{1, 1, 1};      // primitives have scale folded in at shape creation

    const ConvexData* convex() const { return static_cast<const ConvexData*>(data); }
    const MeshData* mesh() const { return static_cast<const MeshData*>(data); }
    const HeightFieldData* height_field() const { return static_cast<const HeightFieldData*>(data); }
};
constexpr uint8_t kGeomFlagScaled = 1;          // scale != 1 (TImplicitObjectScaled path)
constexpr uint8_t kGeomFlagCullBackfaceRays = 2;

// Mass properties (FMassProperties): inertia diagonal in the rotation_of_mass frame.
struct MassProperties {
    Vec3 inertia_tensor_diagonal;
    Rotation3 rotation_of_mass;
    Vec3 center_of_mass;
    Real volume;
    Real mass;
};

// --- shape-level queries (GeometryQueries.h, FImplicitObject::Raycast/Overlap/Sweep) ---
AABB3 geom_bounds(const GeomRef& g);                                         // local bounds
AABB3 geom_world_bounds(const GeomRef& g, const RigidTransform3& tm);
bool geom_mass_properties(const GeomRef& g, Real density, MassProperties& out);
Vec3 geom_support(const GeomRef& g, const Vec3& dir, Real thickness, int32_t& in_out_vertex);   // convex kinds only

struct RayHit {
    Real time;           // distance along dir
    Vec3 position;       // shape-local
    Vec3 normal;         // shape-local
    int32_t face_index;  // kIndexNone if not applicable
    int32_t _pad0;
};
bool geom_raycast(const GeomRef& g, const Vec3& local_start, const Vec3& local_dir, Real length, Real thickness,
                  RayHit& out_hit);

struct MTDInfo {         // FMTDInfo
    Vec3 normal;
    Real penetration;
};
// Overlap of a convex query geometry b (sphere, box, capsule, convex) against g.
bool geom_overlap(const GeomRef& g, const RigidTransform3& g_tm, const GeomRef& b, const RigidTransform3& b_tm,
                  Real thickness, MTDInfo* out_mtd);

struct SweepHit {
    Real time;           // distance along dir; < 0 with compute_mtd means initial penetration depth
    Vec3 position;       // world
    Vec3 normal;         // world
    int32_t face_index;
    int32_t _pad0;
    Vec3 face_normal;
};
// Sweep of a convex query geometry b from b_tm along dir against g.
bool geom_sweep(const GeomRef& g, const RigidTransform3& g_tm, const GeomRef& b, const RigidTransform3& b_tm,
                const Vec3& dir, Real length, Real thickness, bool compute_mtd, SweepHit& out_hit);

// --- contacts (Collision/ContactPoint.h, ContactPointsMiscShapes.h, CollisionOneShotManifolds*) ---
enum class ContactPointType : int8_t { Unknown, VertexPlane, EdgeEdge, PlaneVertex, VertexVertex };

template <class T>
struct TContactPoint {                       // TContactPoint<T>
    TVec3<T> shape_contact_points[2];        // in each shape's local space
    TVec3<T> shape_contact_normal;           // in shape 1's local space, from 1 towards 0
    T phi;                                   // separation; InvalidPhi when unset
    int32_t face_index;
    ContactPointType contact_type;
    int8_t local_triangle_edge_index;
    int16_t _pad0;
    bool is_set() const { return phi != invalid_phi(); }
    static T invalid_phi() { return T(3.402823466e+38); }
};
using ContactPoint = TContactPoint<Real>;
using ContactPointf = TContactPoint<RealSingle>;

// Receives one-shot manifold points (replaces FPBDCollisionConstraint::AddOneshotManifoldContact).
struct ManifoldSink {
    ContactPointf* points;   // caller-owned
    int32_t capacity;        // kMaxManifoldPoints for convex pairs; larger for mesh pairs
    int32_t count;
    void add(const ContactPointf& p)
    {
        if (count < capacity) points[count] = p;
        ++count;   // count > capacity reports overflow (the caller prunes, as MeshContactGenerator does)
    }
};
constexpr int32_t kMaxManifoldPoints = 4;     // p.Chaos.Collision.MaxManifoldPoints default
constexpr int32_t kMaxMeshManifoldPoints = 64;

struct ManifoldSettings {
    Real cull_distance;               // FCollisionContext / constraint cull distance (internal units)
    Real mesh_back_face_cull_tolerance;
    uint32_t flags;                   // kManifold*
    uint32_t _pad0;
};
constexpr uint32_t kManifoldUseIncremental = 1;   // single-point GJK path (bUseManifold = false)
constexpr uint32_t kManifoldSmoothEdges = 2;      // FMeshContactGenerator smooth edge collisions
constexpr uint32_t kManifoldCullBackFaces = 4;    // FMeshContactGeneratorSettings::bCullBackFaces

// Per-worker scratch for mesh and height-field pairs (FMeshContactGenerator triangle
// lists). Sized on MAIN, used on workers; never allocates.
struct ContactScratch;
uint64_t contact_scratch_bytes(uint32_t max_triangles);
ContactScratch* contact_scratch_init(void* memory, uint64_t bytes);

// Build the one-shot manifold of shape pair (a, b), the 5.9 dispatch of
// CollisionResolution::ConstructConstraints* / UpdateConstraint by type pair.
// `gjk_warm_start` is the pair's persistent FGJKSimplexData (may be null).
struct GjkWarmStart;   // FGJKSimplexData, 5.9 layout, stored per collision constraint by Track B
bool generate_manifold(const GeomRef& a, const RigidTransform3& a_tm, const GeomRef& b, const RigidTransform3& b_tm,
                       const ManifoldSettings& settings, GjkWarmStart* gjk_warm_start, ContactScratch* scratch,
                       ManifoldSink& out);

// Swept (CCD) contact: the 5.9 GJK*SweptContactPoint family; returns TOI in [0, 1].
bool generate_swept_contact(const GeomRef& a, const RigidTransform3& a_start, const RigidTransform3& a_end,
                            const GeomRef& b, const RigidTransform3& b_tm, Real ignore_penetration,
                            Real target_penetration, ContactPoint& out_point, Real& out_toi);

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_GEOMETRY_HPP
