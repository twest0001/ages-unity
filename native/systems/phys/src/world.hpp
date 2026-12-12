// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Track B's internal seam: the context, registries, worlds, bodies and shapes of
// the phys plugin. Track C reads it (queries, character provider, joints, CCD).
//
// Everything here is in internal units (cm, kg, s; DESIGN section 8) on the
// host's axes. Bodies live in ages::Array columns indexed by handle slot
// (HandlePool::index of the body id); nothing holds a pointer to a body across
// steps. Every order is a function of slots and shape indices.
#ifndef AGES_PHYS_SRC_WORLD_HPP
#define AGES_PHYS_SRC_WORLD_HPP

#include "ages/ages_phys.h"
#include "ages/core/array.hpp"
#include "ages/core/handle_pool.hpp"
#include "ages/core/hash_map.hpp"
#include "ages/core/host.hpp"
#include "ages/phys/geometry.hpp"
#include "ages/phys/solver.hpp"
#include "ages/phys/spatial.hpp"
#include "units.hpp"

namespace ages {
namespace phys {

struct JointSet;             // Track C (joints_api.hpp)
struct CharQueryRegistry;    // Track C (query.hpp)
struct CollisionState;       // epic/solver: constraints, islands, solver scratch

constexpr uint32_t kNoBody = 0xFFFFFFFFu;

// ---- registries (context wide; not part of state) -----------------------------
// A validated, opened geometry blob. Filled by the epic/solver bridge
// (solver_api.hpp) from ages_physcore's view; internal units.
struct GeometryAsset {
    GeomType type;
    uint8_t geom_flags;      // kGeomFlag* to OR into every GeomRef
    const void* data;        // what GeomRef.data points at
    uint32_t vertex_count;
    uint32_t face_count;
    Real margin;
    AABB3 bounds;            // shape-local, scale 1
    MassProperties mass;     // at density 1 kg/cm^3
    uint64_t content_hash;
    void* view;              // bridge-owned
};

struct GeometryRecord {
    uint64_t id;
    uint8_t* owned;          // our copy of the blob, or null with AGES_PHYS_REG_RETAIN
    uint64_t blob_size;
    GeometryAsset asset;
    uint32_t use_count;      // shapes referring to it
    uint32_t _pad0;
};

struct Material {            // internal units
    ages_phys_material host;  // as set (host units), for queries
    Real friction, static_friction, restitution, density;   // density kg/cm^3
    Real linear_drag, angular_drag;
    Real sleep_linear, sleep_angular;
    Real base_friction_impulse;
    int32_t sleep_counter;
    int32_t friction_combine, restitution_combine;
    uint32_t surface_type;
};

// ---- shapes -------------------------------------------------------------------
// The authored values (internal units), saved as they are. No padding.
struct ShapeDef {
    Vec3 local_pos;
    Rotation3 local_rot;
    Vec3 scale;
    Vec3 p0;                 // BOX half extents; CAPSULE segment start
    Vec3 p1;                 // CAPSULE segment end
    Real radius;
    Real margin;
    Real walkable_slope_cos;
    uint64_t geometry_id;
    uint64_t material_id;
    uint64_t user;
    ages_phys_filter filter;
    int32_t kind;            // AGES_PHYS_GEOM_*
    uint32_t flags;          // AGES_PHYS_SHAPE_*
    uint32_t face_material_count;
    uint32_t _pad0;
};

struct Shape {
    ShapeDef def;
    GeomRef geom;            // derived from def and the geometry registry
    RigidTransform3 local;   // shape local -> actor, scale 1
    uint64_t* face_materials;   // def.face_material_count entries, owned
    GeometryRecord* asset;      // null for primitives
};

// ---- body columns -------------------------------------------------------------
struct BodyConfig {
    uint64_t user;
    Shape* shapes;           // shape_count entries, owned
    uint32_t shape_count;
    int32_t type;            // AGES_PHYS_BODY_STATIC/KINEMATIC/DYNAMIC
    uint32_t flags;          // AGES_PHYS_BODY_* flags
    int32_t collision_group;
    Real mass_override;      // > 0 with EXPLICIT_MASS
    Vec3 inertia_override;   // EXPLICIT_INERTIA
    Rotation3 inertia_rotation_override;
    Vec3 com_override;       // EXPLICIT_COM
    Real linear_damping, angular_damping;
    Real max_linear_speed, max_angular_speed;   // 0 = unlimited
    Real sleep_threshold_scale;
};

struct BodyMass {            // derived from config + shapes + materials
    Real mass;               // 0 for static and kinematic
    Real inv_m;
    Vec3 inertia;
    Vec3 inv_i;
    Vec3 com;                // actor space
    Rotation3 rom;           // rotation of mass, actor space
    AABB3 local_bounds;      // actor space, all shapes
    Real linear_drag, angular_drag;                 // damping + first material's drag
    Real sleep_linear_sq, sleep_angular_sq;
    int32_t sleep_counter_threshold;
    uint32_t shape_flags;    // OR of every shape's flags
};

enum KinematicMode : int32_t { kTargetNone = 0, kTargetReset = 1, kTargetPosition = 2, kTargetVelocity = 3 };

struct BodyMotion {          // saved as it is; no padding
    Vec3 x; Rotation3 r;     // actor transform at the start of the substep (X, R)
    Vec3 p; Rotation3 q;     // predicted actor transform (P, Q)
    Vec3 v, w;               // centre-of-mass velocity
    Vec3 pre_v, pre_w;
    Vec3 v_smooth, w_smooth;
    Vec3 accel, ang_accel;   // external force and torque as accelerations, this step only
    Vec3 impulse_v, impulse_w;   // velocity changes applied at the next substep
    Vec3 target_x; Rotation3 target_r;
};

constexpr uint32_t kBodyAsleep = 1;
constexpr uint32_t kBodyDisabled = 2;
constexpr uint32_t kBodyMoved = 4;           // transform changed in the last step
constexpr uint32_t kBodyReportedAsleep = 8;  // last state told through events

struct BodyStatus {          // saved as it is
    uint32_t bits;           // kBody*
    int32_t kinematic_mode;
    int32_t sleep_counter;
    int32_t island_sleep_counter;
};

struct BodyStep {            // per-step, not saved
    uint32_t island;         // island index of the last step, kNoBody if none
    int32_t level;           // shock-propagation level
};

struct WorldConfig {         // saved as it is
    Vec3 gravity;            // cm/s^2
    Real max_depenetration_speed;   // cm/s, 0 = unlimited
    Real cull_distance;             // cm
    Real contact_event_threshold;   // kg cm/s
    uint32_t flags;                 // AGES_PHYS_WORLD_*
    int32_t position_iterations;
    int32_t velocity_iterations;
    int32_t projection_iterations;
    uint32_t event_capacity;
    uint32_t _pad0;
};

struct Context;

struct World {
    Context* ctx = nullptr;
    uint64_t id = 0;
    WorldConfig config = {};

    HandlePool bodies;
    Array<BodyConfig> body_config;
    Array<BodyMass> body_mass;
    Array<BodyMotion> body_motion;
    Array<BodyStatus> body_status;
    Array<BodyStep> body_step;
    Array<SpatialHandle> body_spatial;
    Array<AABB3> body_bounds;           // world bounds as given to the partition

    Array<uint64_t> ignore_pairs;       // sorted (low slot << 32 | high slot)

    // One entry per body with at least one query or simulation shape; user_data is
    // the body slot. Static bodies are SpatialCategory::Static, kinematic and
    // dynamic ones Dynamic, bodies without simulation or probe shapes QueryOnly.
    SpatialPartition partition;
    JointSet* joints = nullptr;
    CollisionState* collisions = nullptr;

    Array<ages_phys_event> events;      // queued, oldest first, from event_head on
    uint32_t event_head = 0;
    uint32_t step_count = 0;
    ages_phys_stats stats = {};

    // ---- helpers ----
    uint32_t slot_count() const { return bodies.slot_count(); }
    // kNoBody for a null, stale or foreign handle.
    uint32_t slot_of(ages_phys_body body) const
    {
        return bodies.valid(body.id) ? HandlePool::index(body.id) : kNoBody;
    }
    ages_phys_body handle_of(uint32_t slot) const
    {
        ages_phys_body h = {bodies.id_of_index(slot)};
        return h;
    }
    bool is_dynamic(uint32_t s) const { return body_config[s].type == AGES_PHYS_BODY_DYNAMIC; }
    bool is_disabled(uint32_t s) const { return (body_status[s].bits & kBodyDisabled) != 0; }
    bool is_asleep(uint32_t s) const { return (body_status[s].bits & kBodyAsleep) != 0; }
    // Dynamic, enabled and not asleep.
    bool is_awake(uint32_t s) const
    {
        return is_dynamic(s) && (body_status[s].bits & (kBodyAsleep | kBodyDisabled)) == 0;
    }
    bool is_moving_kinematic(uint32_t s) const
    {
        const BodyMotion& m = body_motion[s];
        return body_config[s].type == AGES_PHYS_BODY_KINEMATIC &&
               (m.v.x != 0 || m.v.y != 0 || m.v.z != 0 || m.w.x != 0 || m.w.y != 0 || m.w.z != 0);
    }
    // Actor-to-world transform at the end of the last step plus MAIN changes since.
    RigidTransform3 actor_transform(uint32_t s) const
    {
        RigidTransform3 t;
        t.rotation = body_motion[s].r;
        t.translation = body_motion[s].x;
        return t;
    }
    void wake(uint32_t s)
    {
        if (!is_dynamic(s)) return;
        body_status[s].bits &= ~kBodyAsleep;
        body_status[s].sleep_counter = 0;
        body_status[s].island_sleep_counter = 0;
    }
};

// ---- context ------------------------------------------------------------------
struct Context {
    Host host;
    Units units;
    Vec3 up, forward, right;

    HandlePool world_pool;
    Array<World*> worlds;                  // by slot

    HashMap64 geometry_index;              // id -> index in geometries
    Array<GeometryRecord*> geometries;     // null = free entry
    HashMap64 material_index;              // id -> index in materials
    Array<Material> materials;             // entry 0 is the built-in default
    Array<uint32_t> free_materials;

    CharQueryRegistry* char_queries = nullptr;

    // The material of a shape (face_index: mesh triangle or height-field cell, or -1).
    const Material& material_of(const Shape& shape, int32_t face_index) const;
    World* world_of(ages_phys_world w) const
    {
        return world_pool.valid(w.id) ? worlds[HandlePool::index(w.id)] : nullptr;
    }
};

// ---- registry.cpp --------------------------------------------------------------
void context_init_materials(Context& ctx);
ages_result geometry_register(Context& ctx, uint64_t id, const void* blob, uint64_t size, uint32_t flags);
ages_result geometry_unregister(Context& ctx, uint64_t id);
GeometryRecord* geometry_find(const Context& ctx, uint64_t id);
void geometry_release_all(Context& ctx);
ages_result material_set(Context& ctx, uint64_t id, const ages_phys_material& m);
ages_result material_remove(Context& ctx, uint64_t id);

// ---- bodies.cpp -----------------------------------------------------------------
// Builds shapes (validated, internal units) from ABI descs; frees with shapes_free.
ages_result shapes_build(Context& ctx, const ages_phys_shape_desc* descs, uint32_t count, int32_t body_type,
                         Shape** out_shapes);
// Rebuilds geom, local and asset from def (state load). Takes a use on the asset.
ages_result shape_derive(Context& ctx, Shape& shape);
void shapes_free(Context& ctx, Shape* shapes, uint32_t count);
void body_update_mass(World& world, uint32_t slot);
void body_update_bounds(World& world, uint32_t slot, Real dt);   // dt > 0 expands MACD bodies
void body_sync_partition(World& world, uint32_t slot);           // insert, move or remove
ages_result bodies_create(World& world, const ages_phys_body_desc* descs, uint32_t count, ages_phys_body* out);
void body_destroy(World& world, uint32_t slot);
// Grows every body column to the pool's slot count.
bool world_reserve_slots(World& world, uint32_t slots);
void body_wake_neighbours(World& world, uint32_t slot);   // wakes everything in contact with it

// ---- world.cpp ------------------------------------------------------------------
World* world_new(Context& ctx);        // empty world with an initialised partition; no id
void world_delete(World* world);       // frees bodies, joints and constraints
ages_result world_config_from_desc(const Context& ctx, const ages_phys_world_desc& desc, WorldConfig& out);

// ---- events.cpp -----------------------------------------------------------------
void world_push_event(World& world, const ages_phys_event& e);

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_SRC_WORLD_HPP
