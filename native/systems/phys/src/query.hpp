// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The Track C query seam: scene queries (query_range) and the character query
// provider. B owns World; B resolves ctx and world handles and passes references,
// C validates everything else.
//
// The second half is C's own front end (shared by query.cpp, char_query.cpp and the
// tests): it sees a world only through QueryScene, walks the spatial partition and
// runs the narrow phase. Everything there is RANGE-safe.
#ifndef AGES_PHYS_SRC_QUERY_HPP
#define AGES_PHYS_SRC_QUERY_HPP

#include "ages/ages_phys.h"
#include "ages/phys/geometry.hpp"
#include "ages/phys/spatial.hpp"
#include "units.hpp"

namespace ages {
namespace phys {

struct World;   // Track B, src/world.hpp

// RANGE: runs queries [begin, end) of the batch against `world` (the one batch->world
// names). Allocates nothing, never calls the host.
ages_result query_range(const World& world, const ages_phys_query_batch* batch, uint32_t begin, uint32_t end);

// ---- character query provider (MAIN) ---------------------------------------------
// One registry per context. Provider records are never freed while the registry
// lives, so a released or orphaned provider answers AGES_ERR_INVALID_HANDLE.
struct CharQueryRegistry;
CharQueryRegistry* char_query_registry_new(const ages_host_api* host);   // null on out of memory
void char_query_registry_delete(CharQueryRegistry* registry);            // nullptr is allowed

// The ABI entry: config null releases the world's provider (*out zeroed).
ages_result char_query_provider(CharQueryRegistry& registry, World& world, ages_phys_world world_id,
                                const ages_phys_char_query_config* config, ages_phys_char_provider* out);
// Call from world_destroy (and for every world when the context shuts down).
void char_query_world_destroyed(CharQueryRegistry& registry, const World& world);

// ---- front end ---------------------------------------------------------------------

// One shape of one body, as a query sees it.
struct QueryShape {
    GeomRef geom;
    RigidTransform3 world_tm;      // shape -> world, scale 1 (scale is in geom)
    uint64_t block_mask;
    uint64_t overlap_mask;
    uint32_t channel;
    uint32_t mask_filter;
    uint32_t flags;                // AGES_PHYS_SHAPE_*
    uint32_t shape_index;
    ages_phys_body body;           // hit order uses the slot index (low 32 bits)
    uint64_t shape_user;
    uint64_t body_user;
    int32_t body_type;             // AGES_PHYS_BODY_*
    float walkable_slope_cos;
    bool body_has_complex;         // the body has AGES_PHYS_SHAPE_COMPLEX shapes
};

// What a world exposes to queries. All callbacks are RANGE-safe.
struct QueryScene {
    const SpatialPartition* partition;
    const void* user;
    Units units;
    const ages_space* space;
    // A partition entry stands for one body. shape_count is 0 to skip it (disabled
    // body); shape returns false to skip one shape (not visible to queries).
    uint32_t (*shape_count)(const void* user, uint64_t user_data);
    bool (*shape)(const void* user, uint64_t user_data, uint32_t index, QueryShape& out);
    // Registered convex hull at scale 1 and its cooked margin, or false.
    bool (*convex)(const void* user, uint64_t geometry_id, GeomRef& out);
    // Material surface_type of a hit (face_index < 0: the shape's material).
    uint32_t (*surface)(const void* user, uint64_t user_data, uint32_t shape_index, int32_t face_index);
};

// The query geometry and path, in internal units.
struct QueryProbe {
    int32_t kind;                  // AGES_PHYS_QUERY_*
    GeomRef geom;                  // sweep and overlap
    RigidTransform3 tm;            // geometry pose; translation is the origin
    Vec3 dir;                      // unit, ray and sweep
    Real length;                   // ray and sweep
    bool mtd;                      // report depth and normal of initial overlaps
    bool backfaces;                // rays hit mesh back faces
};

struct CandidateHit {
    Real distance;                 // internal; <= 0 for initial overlaps
    Real depth;                    // >= 0, initial overlaps with mtd
    Vec3 position;                 // world
    Vec3 normal;                   // world
    Vec3 face_normal;              // world
    int32_t face_index;
    bool initial;
};

// Calls visit(shape) for every shape of one partition entry until it returns false.
template <class F>
bool query_shapes(const QueryScene& scene, uint64_t user_data, F&& visit)
{
    const uint32_t count = scene.shape_count(scene.user, user_data);
    for (uint32_t i = 0; i < count; ++i) {
        QueryShape s;
        if (scene.shape(scene.user, user_data, i, s) && !visit(static_cast<const QueryShape&>(s))) return false;
    }
    return true;
}

// Narrow phase of one candidate along `length`.
bool query_narrow(const QueryProbe& probe, const QueryShape& shape, Real length, CandidateHit& out);

// Visit every partition entry the probe can reach. `visit(user_data, in_out_length)`
// may shorten the length; returning false stops the walk.
template <class F>
void query_walk(const QueryScene& scene, const QueryProbe& probe, F&& visit)
{
    struct Ctx {
        F* f;
        static VisitResult ray(void* user, uint64_t user_data, const AABB3&, Real* length)
        {
            return (*static_cast<Ctx*>(user)->f)(user_data, length) ? VisitResult::Continue : VisitResult::Stop;
        }
        static VisitResult over(void* user, uint64_t user_data, const AABB3&)
        {
            Real unused = 0;
            return (*static_cast<Ctx*>(user)->f)(user_data, &unused) ? VisitResult::Continue : VisitResult::Stop;
        }
    } ctx{&visit};
    if (probe.kind == AGES_PHYS_QUERY_RAY) {
        RaycastVisitor v{&ctx, &Ctx::ray};
        scene.partition->raycast(probe.tm.translation, probe.dir, probe.length, v);
        return;
    }
    const AABB3 bounds = geom_world_bounds(probe.geom, probe.tm);
    if (probe.kind == AGES_PHYS_QUERY_SWEEP) {
        SweepVisitor v{&ctx, &Ctx::ray};
        scene.partition->sweep(bounds.center(), probe.dir, probe.length, bounds.extents() * Real(0.5), v);
        return;
    }
    OverlapVisitor v{&ctx, &Ctx::over};
    scene.partition->overlap(bounds, v);
}

// Build a sphere, box or capsule query geometry (internal units) with `margin` kept
// inside the box. Returns false for sizes that are negative or not finite.
bool query_geom_sphere(Real radius, GeomRef& out);
bool query_geom_box(const Vec3& half, Real margin, GeomRef& out);
bool query_geom_capsule(const Vec3& x0, const Vec3& x1, Real radius, GeomRef& out);

// The scene of a world (the adapter over src/world.hpp).
bool query_scene_of(const World& world, QueryScene& out);

// query_range on a scene.
ages_result query_run(const QueryScene& scene, const ages_phys_query_batch* batch, uint32_t begin, uint32_t end);

// The character query function on a scene (`config_flags` = AGES_PHYS_CQ_*). Invalid
// queries get a zeroed result and make the call return AGES_ERR_INVALID_ARG.
ages_result char_query_run(const QueryScene& scene, uint32_t config_flags, const ages_phys_char_query* queries,
                           uint32_t count, ages_phys_char_query_result* out_results);

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_SRC_QUERY_HPP
