/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_cloth.h - skinned-mesh cloth: a position-based soft-body solver with
 * springs and XPBD springs, bending, area, long-range tethers, max distance,
 * backstops, animation drive, aerodynamics, reference-space velocity scales,
 * collision against bone-attached and world primitives, optional self-collision,
 * sim-mesh LODs, render write-back, and (API minor 1) runtime pins with force
 * readback, tearing and particle write. Public C API of the "cloth" system library.
 * Design: docs/systems/cloth/DESIGN.md. Our own contract; the library behind it is
 * ported from Unreal Engine 5.9 and is covered by the Unreal Engine EULA.
 *
 * Engine-neutral. Every position, direction, length and velocity is in the host's
 * space and units (ages_space); the library converts to its internal scale at this
 * boundary (DESIGN section 8). Mass is kilograms, time seconds, angles radians,
 * area density kg per square metre. Quaternions are (x, y, z, w).
 *
 * Unit column used in comments: L = host length unit, M = kg, T = s.
 *
 * Spaces:
 *   component  the space of the skinned mesh's root (the host's renderer or
 *              skeleton root). Cooked meshes, bone transforms and bone-attached
 *              collider frames are in this space.
 *   world      the host's world space. component_to_world maps component to world.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system. step may fan out
 *         through host->parallel_for (AGES_CAP_HOST_PARALLEL, DESIGN section 6).
 *   READ  concurrent with other READ and RANGE calls.
 *   RANGE job-safe over a disjoint index range; never allocates, never calls back.
 *   ANY   touches no registered state: callable from any thread at any time (cooking).
 *
 * Settings structs that mirror the 5.9 originals field for field (the cloth config
 * and the weight-map targets) live in the derived header
 * ages/epic/ages_cloth_config.h; this header passes them as `const void*`.
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_CLOTH_H
#define AGES_CLOTH_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_CLOTH_API_MAJOR 1u
#define AGES_CLOTH_API_MINOR 1u
#define AGES_CLOTH_STATE_SCHEMA 1u

/* Limits (also answered by desc->query). */
#define AGES_CLOTH_MAX_INSTANCES 65536u
#define AGES_CLOTH_MAX_LODS 8u
#define AGES_CLOTH_MAX_PARTICLES 262144u      /* per sim LOD */
#define AGES_CLOTH_MAX_RENDER_VERTICES 1048576u /* per render binding */
#define AGES_CLOTH_MAX_BONES 1024u            /* per asset and per instance */
#define AGES_CLOTH_MAX_INFLUENCES 12u         /* bone influences per vertex (5.9 MaxTotalInfluences) */
#define AGES_CLOTH_MAX_TETHERS 4u             /* tethers per particle (5.9 MaxNumAttachments) */
#define AGES_CLOTH_MAX_COLLIDERS 1024u        /* bone-attached, per instance */
#define AGES_CLOTH_MAX_WORLD_COLLIDERS 256u   /* per instance per step */
#define AGES_CLOTH_MAX_CONVEX_PLANES 64u
#define AGES_CLOTH_MAX_CONVEX_POINTS 256u
#define AGES_CLOTH_MAX_SUBSTEPS 16u
#define AGES_CLOTH_MAX_ITERATIONS 255u
#define AGES_CLOTH_MAX_PINS 1024u            /* runtime pins per instance */
#define AGES_CLOTH_MAX_TEARS_PER_STEP 64u    /* default and upper bound of ages_cloth_tearing.max_per_step */
#define AGES_CLOTH_INDEX_NONE 0xFFFFFFFFu

/* System-specific failure codes (AGES_ERR_SYSTEM_FIRST .. LAST on host API v2). */
#define AGES_CLOTH_ERR_DEGENERATE_MESH -100   /* cook: no valid triangle, or a LOD with no dynamic particle and no kinematic one */
#define AGES_CLOTH_ERR_ASSET_MISMATCH  -101   /* binding cooked for another asset or LOD */

AGES_DEFINE_HANDLE(ages_cloth_instance);

/* Blob kinds (the first four bytes of every cooked blob). */
#define AGES_CLOTH_BLOB_ASSET   AGES_FOURCC('C', 'L', 'T', 'H') /* cloth asset */
#define AGES_CLOTH_BLOB_BINDING AGES_FOURCC('C', 'R', 'B', 'D') /* render binding */

/* ---- small shared types --------------------------------------------------- */

/* A per-vertex weighted value (5.9 FChaosClothWeightedValue): the value at a vertex is
 * low + (high - low) * map[vertex], or low everywhere when the matching weight map
 * is absent. */
typedef struct ages_cloth_weighted {
    float low;
    float high;
} ages_cloth_weighted;
AGES_ASSERT_SIZE(ages_cloth_weighted, 8);

/* Tangents: (x, y, z) and w = bitangent sign. Convex planes: outward unit normal
 * (x, y, z) and w = signed distance of the plane from the origin of its frame (L),
 * so a point p is inside when dot(n, p) - w <= 0 for every plane. */
typedef struct ages_cloth_vec4 {
    float x, y, z, w;
} ages_cloth_vec4;
AGES_ASSERT_SIZE(ages_cloth_vec4, 16);

/* Bone influences of one vertex (5.9 FClothVertBoneData). bones[] index the cloth
 * asset's bone list. Weights are normalized at cook time. */
typedef struct ages_cloth_influence {
    uint16_t bones[12];       /* AGES_CLOTH_MAX_INFLUENCES */
    float    weights[12];
    uint32_t count;
    uint32_t _pad0;
} ages_cloth_influence;
AGES_ASSERT_SIZE(ages_cloth_influence, 80);

/* ---- cooking: cloth asset ----------------------------------------------- */

/* One painted weight map of a sim LOD. */
typedef struct ages_cloth_weight_map_desc {
    int32_t    target;        /* AGES_CLOTH_MAP_* (ages/epic/ages_cloth_config.h); one map per target */
    uint32_t   _pad0;
    /* float per sim vertex. MAX_DISTANCE, BACKSTOP_DISTANCE and BACKSTOP_RADIUS hold
     * lengths (L), exactly as 5.9 stores them; every other target holds [0, 1]. */
    ages_cview values;
} ages_cloth_weight_map_desc;
AGES_ASSERT_SIZE(ages_cloth_weight_map_desc, 32);

/* One simulation mesh LOD, in component space at the reference pose. */
typedef struct ages_cloth_lod_desc {
    uint32_t size; uint32_t version;    /* sizeof, AGES_CLOTH_DESC_VERSION */
    ages_cview positions;               /* ages_vec3 per vertex (L) */
    ages_cview normals;                 /* ages_vec3 per vertex; count 0 = computed from the triangles */
    ages_cview indices;                 /* uint32_t, 3 per triangle, front face = cross(b - a, c - a) side */
    ages_cview influences;              /* ages_cloth_influence per vertex */
    ages_cview weight_maps;             /* ages_cloth_weight_map_desc */
    /* uint32_t vertex indices taking part in self-collision (5.9 SelfCollisionVertexSet);
     * count 0 = every vertex. */
    ages_cview self_collision_vertices;
} ages_cloth_lod_desc;
AGES_ASSERT_SIZE(ages_cloth_lod_desc, 152);

#define AGES_CLOTH_DESC_VERSION 1u      /* version field of every desc struct in this header */

/* ages_cloth_asset_cook_desc.flags */
#define AGES_CLOTH_COOK_NO_LOD_TRANSITIONS   1u /* skip the LOD-to-LOD embeddings (LOD switches then reset to the animation pose) */
#define AGES_CLOTH_COOK_SMOOTH_TRANSITIONS   2u /* 5.9 bUseSmoothTransitions for the LOD embeddings */
#define AGES_CLOTH_COOK_MULTIPLE_INFLUENCES  4u /* 5.9 bUseMultipleInfluences for the LOD embeddings */

typedef struct ages_cloth_asset_cook_desc {
    uint32_t size; uint32_t version;    /* sizeof, AGES_CLOTH_DESC_VERSION */
    const ages_cloth_lod_desc* lods;    /* LOD 0 first */
    uint32_t lod_count;                 /* 1 .. AGES_CLOTH_MAX_LODS */
    uint32_t flags;                     /* AGES_CLOTH_COOK_* */
    /* Name ids (ages_name_id) of the bones the influences index, in that order. The
     * host maps them onto its own skeleton per instance (instance desc bone_map). */
    const uint32_t* bone_name_ids;
    uint32_t bone_count;                /* 1 .. AGES_CLOTH_MAX_BONES */
    uint32_t reference_bone;            /* index into bone_name_ids: the reference space (5.9 ReferenceBoneIndex) */
    /* Per bone (bone_count): the bone's component-space transform at the reference pose
     * the meshes are authored in. The cook stores the inverses (5.9 RefBasesInvMatrix), so
     * skinning matrix = step bone transform * inverse bind pose (5.9 RefToLocals). */
    const ages_transform* bind_poses;
    const void* config;                 /* const ages_cloth_config*: the asset's default config; null = 5.9 defaults */
    const char* name;                   /* optional, UTF-8, for logs */
} ages_cloth_asset_cook_desc;
AGES_ASSERT_SIZE(ages_cloth_asset_cook_desc, 64);

/* ---- cooking: render binding ------------------------------------------- */

/* A render binding embeds the vertices of one render mesh into the triangles of one
 * sim LOD (5.9 FMeshToMeshVertData), so deform_range can move the render mesh with
 * the simulation. Vertices whose embedding falls on kinematic particles blend to
 * their skinned position (5.9 ComputeVertexContributions). */
#define AGES_CLOTH_BIND_MULTIPLE_INFLUENCES 1u /* weighted average of several sim triangles (5.9 bUseMultipleInfluences) */
#define AGES_CLOTH_BIND_SMOOTH_TRANSITIONS  2u /* smooth blend between fixed and simulated vertices (5.9 bUseSmoothTransitions) */

typedef struct ages_cloth_binding_cook_desc {
    uint32_t size; uint32_t version;    /* sizeof, AGES_CLOTH_DESC_VERSION */
    const void* asset_blob;             /* the cooked cloth asset (AGES_CLOTH_BLOB_ASSET) */
    uint64_t asset_blob_size;
    uint32_t lod;                       /* sim LOD to embed into */
    uint32_t flags;                     /* AGES_CLOTH_BIND_* */
    ages_cview positions;               /* ages_vec3 per render vertex, component space, same reference pose as the sim LOD */
    ages_cview normals;                 /* ages_vec3 per render vertex */
    ages_cview tangents;                /* ages_cloth_vec4 per render vertex; count 0 = no tangent output */
    ages_cview indices;                 /* uint32_t render triangles (averaged normals, 5.9 ComputeAveragedNormals) */
    /* ages_cloth_influence per render vertex, bones in the cloth asset's order: used to
     * skin vertices whose cloth weight is below 1. count 0 = every vertex fully simulated. */
    ages_cview influences;
    float kernel_max_distance;          /* L; kernel radius with MULTIPLE_INFLUENCES (5.9 KernelMaxDistance) */
    uint32_t _pad0;
} ages_cloth_binding_cook_desc;
AGES_ASSERT_SIZE(ages_cloth_binding_cook_desc, 160);

/* ---- assets ---------------------------------------------------------------- */

/* asset_register flags */
#define AGES_CLOTH_REG_RETAIN 1u        /* keep a pointer to the host's bytes instead of copying; they must outlive the registration */

typedef struct ages_cloth_asset_info {
    uint32_t size; uint32_t version;    /* sizeof, AGES_CLOTH_DESC_VERSION */
    uint32_t kind;                      /* AGES_CLOTH_BLOB_* */
    uint32_t lod_count;                 /* ASSET; 1 for BINDING */
    uint32_t bone_count;
    uint32_t reference_bone;            /* ASSET */
    uint32_t vertex_counts[8];          /* ASSET: particles per LOD; BINDING: [0] = render vertices, [1] = LOD */
    uint64_t content_hash;              /* FNV-1a-64 of the payload */
    uint64_t asset_hash;                /* BINDING: content hash of the cloth asset it was cooked against */
} ages_cloth_asset_info;
AGES_ASSERT_SIZE(ages_cloth_asset_info, 72);

/* ---- colliders --------------------------------------------------------------- */

#define AGES_CLOTH_COLLIDER_SPHERE          1 /* p0, radius0 */
#define AGES_CLOTH_COLLIDER_CAPSULE         2 /* p0, p1, radius0 */
#define AGES_CLOTH_COLLIDER_TAPERED_CAPSULE 3 /* p0, p1, radius0 at p0, radius1 at p1 (5.9 sphere connection) */
#define AGES_CLOTH_COLLIDER_BOX             4 /* p0 = centre, rotation, half_extents */
#define AGES_CLOTH_COLLIDER_CONVEX          5 /* p0 = origin, rotation, planes (+ points) */

/* ages_cloth_collider.flags */
#define AGES_CLOTH_COLLIDER_ONE_SIDED 1u /* TAPERED_CAPSULE: collide on the one_sided_normal side only (5.9 OneSidedPlaneNormal) */
#define AGES_CLOTH_COLLIDER_DISABLED  2u

/* One collision primitive (5.9 FClothCollisionPrim_*). Instance colliders are in the
 * frame of instance bone `bone` (component space when bone = AGES_CLOTH_INDEX_NONE);
 * world colliders (step frame) are in world space and ignore `bone`. */
typedef struct ages_cloth_collider {
    int32_t  type;                      /* AGES_CLOTH_COLLIDER_* */
    uint32_t bone;
    uint32_t flags;                     /* AGES_CLOTH_COLLIDER_* flags */
    uint32_t plane_count;               /* CONVEX: 4 .. AGES_CLOTH_MAX_CONVEX_PLANES */
    ages_vec3 p0; float radius0;        /* L */
    ages_vec3 p1; float radius1;        /* L */
    ages_quat rotation;                 /* BOX, CONVEX */
    ages_vec3 half_extents; uint32_t _pad0; /* BOX (L) */
    ages_vec3 one_sided_normal; uint32_t _pad1; /* TAPERED_CAPSULE with ONE_SIDED, collider frame, unit */
    const ages_cloth_vec4* planes;      /* CONVEX, collider frame; copied by instance calls, read during the call by step */
    const ages_vec3* points;            /* CONVEX surface points (optional; exact distance outside the hull) */
    uint32_t point_count;
    uint32_t _pad2;
} ages_cloth_collider;
AGES_ASSERT_SIZE(ages_cloth_collider, 120);

/* ---- instances ------------------------------------------------------------- */

/* ages_cloth_instance_desc.flags */
#define AGES_CLOTH_INSTANCE_DISABLED              1u /* created disabled (enable with a command) */
#define AGES_CLOTH_INSTANCE_SERIAL                2u /* step never fans out for this instance */
#define AGES_CLOTH_INSTANCE_RESET_AFTER_TELEPORT  4u /* an auto-detected teleport also resets (5.9 bResetAfterTeleport) */
#define AGES_CLOTH_INSTANCE_WORLD_COLLISION       8u /* use the step frame's world colliders */

typedef struct ages_cloth_instance_desc {
    uint32_t size; uint32_t version;    /* sizeof, AGES_CLOTH_DESC_VERSION */
    uint64_t asset_id;                  /* a registered AGES_CLOTH_BLOB_ASSET */
    const void* config;                 /* const ages_cloth_config*; null = the asset's default (copied) */
    /* Asset bone i -> instance bone bone_map[i] (length = the asset's bone_count), so the
     * host passes bone transforms in its own skeleton order. */
    const uint32_t* bone_map;
    const ages_cloth_collider* colliders; /* bone-attached colliders (copied, planes and points too) */
    uint32_t collider_count;            /* 0 .. AGES_CLOTH_MAX_COLLIDERS */
    uint32_t bone_count;                /* instance bones: every step and deform item passes this many */
    uint32_t lod;
    uint32_t flags;                     /* AGES_CLOTH_INSTANCE_* */
    uint64_t user;
    /* Auto-detected teleport (5.9 ClothingSimulationTeleportHelpers) from the reference
     * bone's world motion in one step: distance (L) and rotation (radians); 0 = off. */
    float teleport_distance;
    float teleport_rotation;
} ages_cloth_instance_desc;
AGES_ASSERT_SIZE(ages_cloth_instance_desc, 72);

/* instances_command types */
#define AGES_CLOTH_CMD_ENABLE   1 /* resume simulating (teleports to the animation pose if it was disabled for > 1 step) */
#define AGES_CLOTH_CMD_DISABLE  2 /* stop simulating; particles keep their last state; deform_range still works */
#define AGES_CLOTH_CMD_RESET    3 /* next step starts from the animation pose (5.9 HardResetSimulation) */
#define AGES_CLOTH_CMD_SET_LOD  4 /* arg = LOD; applied at the next step through the LOD embedding */

typedef struct ages_cloth_command {
    ages_cloth_instance instance;
    int32_t  type;                      /* AGES_CLOTH_CMD_* */
    uint32_t arg;
} ages_cloth_command;
AGES_ASSERT_SIZE(ages_cloth_command, 16);

/* instance_info flags (also ages_cloth_step_result.flags) */
#define AGES_CLOTH_STATE_ENABLED      1u
#define AGES_CLOTH_STATE_TELEPORTED   2u  /* last step teleported */
#define AGES_CLOTH_STATE_RESET        4u  /* last step reset to the animation pose (command, teleport-reset or extreme deformation) */
#define AGES_CLOTH_STATE_LOD_CHANGED  8u
#define AGES_CLOTH_STATE_WORLD_COLLIDERS_CLAMPED 16u /* more world colliders than AGES_CLOTH_MAX_WORLD_COLLIDERS: the rest were ignored */

typedef struct ages_cloth_instance_info {
    uint32_t size; uint32_t version;    /* sizeof, AGES_CLOTH_DESC_VERSION */
    uint64_t asset_id;
    uint64_t user;
    uint32_t lod;
    uint32_t particle_count;
    uint32_t kinematic_count;
    uint32_t collider_count;
    uint32_t flags;                     /* AGES_CLOTH_STATE_* */
    uint32_t iterations_used;           /* last step, per substep (time-dependent, 5.9) */
    uint32_t substeps_used;
    uint32_t bone_count;
    ages_vec3 bounds_min;               /* world, after the last step */
    ages_vec3 bounds_max;
    double   time;                      /* simulated seconds */
} ages_cloth_instance_info;
AGES_ASSERT_SIZE(ages_cloth_instance_info, 88);

/* ---- per-frame step -------------------------------------------------------- */

/* ages_cloth_step_item.flags (5.9 EClothingTeleportMode plus resets) */
#define AGES_CLOTH_STEP_TELEPORT        1u /* move with the reference space without inertia this step */
#define AGES_CLOTH_STEP_TELEPORT_RESET  2u /* teleport and reset to the animation pose */
#define AGES_CLOTH_STEP_NO_SIMULATE     4u /* only skin and update kinematic particles (e.g. off-screen); state stays valid */

typedef struct ages_cloth_step_item {
    ages_cloth_instance instance;
    ages_transform component_to_world;  /* host world; scale = uniform solver geometry scale (5.9 SolverGeometryScale) */
    ages_vec3 gravity;                  /* world gravity (L/T^2), used unless the config overrides it */
    float     dt;                       /* this frame's delta time, unclamped (seconds); 0 = no advance (5.9) */
    ages_vec3 wind_velocity;            /* world wind (L/T) */
    uint32_t  flags;                    /* AGES_CLOTH_STEP_* */
    uint32_t  bone_offset;              /* first of the instance's bone_count transforms in frame->bones */
    uint32_t  world_collider_offset;    /* into frame->world_colliders */
    uint32_t  world_collider_count;
    /* 5.9 ClothVelocityScale [0, 1]: how much of the component's motion induces cloth
     * velocity (1 = all). The library applies the 5.9 rule (FClothingSimulationContextCommon):
     * simulated dt = min(dt, frame->max_dt); induced scale = velocity_scale * min(dt, max_dt) / dt;
     * dt > 1.5 * max_dt teleports. */
    float     velocity_scale;
} ages_cloth_step_item;
AGES_ASSERT_SIZE(ages_cloth_step_item, 104);

typedef struct ages_cloth_step_result {
    ages_vec3 bounds_min;               /* world */
    ages_vec3 bounds_max;
    uint32_t  flags;                    /* AGES_CLOTH_STATE_* */
    uint32_t  iterations_used;
    uint32_t  substeps_used;
    ages_result result;                 /* this item's own result (a stale handle is skipped with AGES_ERR_INVALID_HANDLE) */
} ages_cloth_step_result;
AGES_ASSERT_SIZE(ages_cloth_step_result, 40);

/* ages_cloth_step_frame.flags */
#define AGES_CLOTH_FRAME_RECORD_DEBUG 1u /* record the last substep's contacts and self-collision pairs for debug_lines (costs time) */

typedef struct ages_cloth_step_frame {
    uint32_t size; uint32_t version;    /* sizeof, AGES_CLOTH_DESC_VERSION */
    const ages_cloth_step_item* items;  /* one per instance; an instance appears at most once */
    uint32_t item_count;
    uint32_t flags;                     /* AGES_CLOTH_FRAME_* */
    const ages_transform* bones;        /* component-space bone transforms of every item, concatenated */
    uint64_t bone_total;
    const ages_cloth_collider* world_colliders; /* world-space colliders of every item, concatenated */
    uint64_t world_collider_total;
    ages_cloth_step_result* results;    /* optional (null): results[i] for items[i] */
    float    max_dt;                    /* seconds; 5.9 MaxPhysicsDeltaTime (default 1/30); 0 = no clamp, no auto-teleport */
    uint32_t _pad0;
} ages_cloth_step_frame;
AGES_ASSERT_SIZE(ages_cloth_step_frame, 72);

/* ---- render write-back --------------------------------------------------- */

#define AGES_CLOTH_SPACE_COMPONENT 0
#define AGES_CLOTH_SPACE_WORLD     1

typedef struct ages_cloth_deform_item {
    ages_cloth_instance instance;
    uint64_t binding_id;                /* a registered AGES_CLOTH_BLOB_BINDING cooked for the instance's asset */
    uint32_t vertex_offset;             /* first output vertex in the frame's views */
    uint32_t bone_offset;               /* into frame->bones (vertices with cloth weight < 1 are skinned) */
    int32_t  space;                     /* AGES_CLOTH_SPACE_* of the outputs */
    uint32_t flags;                     /* reserved, 0 */
} ages_cloth_deform_item;
AGES_ASSERT_SIZE(ages_cloth_deform_item, 32);

typedef struct ages_cloth_deform_frame {
    uint32_t size; uint32_t version;    /* sizeof, AGES_CLOTH_DESC_VERSION */
    const ages_cloth_deform_item* items;
    uint32_t item_count;
    uint32_t _pad0;
    const ages_transform* bones;        /* same layout as the step frame's bones */
    uint64_t bone_total;
    ages_view positions;                /* ages_vec3 out (L); stride lets the host write straight into a vertex stream */
    ages_view normals;                  /* ages_vec3 out; data null = skip */
    ages_view tangents;                 /* ages_cloth_vec4 out (w from the binding); data null = skip */
} ages_cloth_deform_frame;
AGES_ASSERT_SIZE(ages_cloth_deform_frame, 112);

/* ---- debug and statistics -------------------------------------------- */

/* debug_lines `what` bits */
#define AGES_CLOTH_DEBUG_MESH          1u   /* sim triangles' edges */
#define AGES_CLOTH_DEBUG_NORMALS       2u
#define AGES_CLOTH_DEBUG_MAX_DISTANCE  4u   /* animation position to the max-distance sphere surface */
#define AGES_CLOTH_DEBUG_BACKSTOP      8u
#define AGES_CLOTH_DEBUG_TETHERS       16u
#define AGES_CLOTH_DEBUG_COLLIDERS     32u  /* wire shapes of instance and last-step world colliders */
#define AGES_CLOTH_DEBUG_CONTACTS      64u  /* last substep's collision contacts and normals (AGES_CLOTH_FRAME_RECORD_DEBUG) */
#define AGES_CLOTH_DEBUG_ANIM_DRIVE    128u
#define AGES_CLOTH_DEBUG_SELF_COLLISION 256u /* (AGES_CLOTH_FRAME_RECORD_DEBUG) */
#define AGES_CLOTH_DEBUG_REFERENCE     512u /* reference space and its applied velocities */
#define AGES_CLOTH_DEBUG_PINS          1024u /* runtime pins: particle to target (API minor 1) */

typedef struct ages_cloth_debug_line {
    ages_vec3 a;                        /* world */
    uint32_t  color;                    /* 0xAARRGGBB */
    ages_vec3 b;
    uint32_t  what;                     /* the AGES_CLOTH_DEBUG_* bit that produced it */
} ages_cloth_debug_line;
AGES_ASSERT_SIZE(ages_cloth_debug_line, 32);

typedef struct ages_cloth_stats {
    uint32_t size; uint32_t version;    /* sizeof, AGES_CLOTH_DESC_VERSION */
    uint32_t instances;
    uint32_t enabled_instances;
    uint64_t particles;                 /* active LODs of enabled instances */
    uint64_t asset_bytes;               /* registered blobs (copied ones) */
    uint64_t state_bytes;               /* instance state and scratch */
} ages_cloth_stats;
AGES_ASSERT_SIZE(ages_cloth_stats, 40);

/* ---- runtime pins, tearing and particle write (API minor 1) ---------------- */

/* A runtime pin holds one sim particle of the active LOD at a world target that the
 * host moves every frame (a hand, a rope end, a post). It is a position constraint
 * solved after the cloth's own constraints and collisions in every iteration, so the
 * cloth pulls on it and the pin reports that pull as a force. Pins act only on
 * dynamic particles: a particle the cooked max-distance map holds (kinematic) follows
 * its animation and the pin reports AGES_CLOTH_PIN_STATE_KINEMATIC. To pin and unpin
 * at runtime, cook the cloth with every particle free (max distance > 0) and pin it
 * here. Pins are per LOD: a LOD change keeps the pins whose particle exists in the
 * new LOD (same index) and releases the others. */

/* ages_cloth_pin.flags */
#define AGES_CLOTH_PIN_ENABLED  1u /* the pin holds; a slot without it is kept and does nothing */
#define AGES_CLOTH_PIN_TELEPORT 2u /* the target jumps this step: no glide from the previous target */
#define AGES_CLOTH_PIN_REARM    4u /* hold again after the pin broke (otherwise a broken slot stays released while its particle is unchanged) */

typedef struct ages_cloth_pin {
    uint32_t  particle;                 /* sim particle of the active LOD */
    uint32_t  flags;                    /* AGES_CLOTH_PIN_* */
    ages_vec3 target;                   /* world (L): reached at the end of the next step; it glides there from the previous target over the substeps */
    float     strength;                 /* (0, 1]: share of the distance past max_distance removed per solver iteration; 1 = rigid */
    float     max_distance;             /* L: the particle moves freely within this distance of the target; 0 = held on it */
    float     break_force;              /* M L/T^2: the pin lets go when its mean force over a step exceeds this; 0 = never */
    uint32_t  _pad0, _pad1;
} ages_cloth_pin;
AGES_ASSERT_SIZE(ages_cloth_pin, 40);

/* ages_cloth_pin_state.flags */
#define AGES_CLOTH_PIN_STATE_HOLDING   1u /* enabled, on a dynamic particle, not broken */
#define AGES_CLOTH_PIN_STATE_BROKE     2u /* let go during the last step (break_force) */
#define AGES_CLOTH_PIN_STATE_RELEASED  4u /* broken in an earlier step and not re-armed, or its particle is gone after a LOD change */
#define AGES_CLOTH_PIN_STATE_KINEMATIC 8u /* the particle is kinematic in the cooked asset: the pin has no effect */

typedef struct ages_cloth_pin_state {
    ages_vec3 force;                    /* world (M L/T^2): mean force the pin put on the cloth over the last step; whatever holds the pin feels -force */
    float     peak;                     /* largest force magnitude of one substep of the last step */
    ages_vec3 position;                 /* world (L): the particle after the last step */
    uint32_t  flags;                    /* AGES_CLOTH_PIN_STATE_* */
} ages_cloth_pin_state;
AGES_ASSERT_SIZE(ages_cloth_pin_state, 32);

/* Tearing: after each substep, an edge stretched past stretch_limit times its rest
 * length tears. A torn edge removes the one or two sim triangles that share it, and
 * with them every constraint inside those triangles (edge springs whose triangles are
 * all torn, bending across them, area); the triangles' vertices stay simulated through
 * their other triangles. Edges that touch the particle of a holding runtime pin never
 * tear (the pin is the grommet: it breaks through break_force instead). Once anything has torn, the long-range tethers of the instance
 * stop (they would hold torn pieces by invisible threads). Tears are per LOD: a LOD
 * change mends everything. RESET keeps the tears. */
#define AGES_CLOTH_TEARING_REPAIR 1u   /* mend every torn triangle and clear the tear list */

typedef struct ages_cloth_tearing {
    uint32_t size; uint32_t version;    /* sizeof, AGES_CLOTH_DESC_VERSION */
    float    stretch_limit;             /* ratio > 1 (e.g. 1.5); 0 = no tearing from stretch (instance_tear_edges still works) */
    uint32_t max_per_step;              /* most edges torn in one step; 0 = AGES_CLOTH_MAX_TEARS_PER_STEP; at most that */
    uint32_t flags;                     /* AGES_CLOTH_TEARING_* */
    uint32_t _pad0;
} ages_cloth_tearing;
AGES_ASSERT_SIZE(ages_cloth_tearing, 24);

/* One torn edge, in the order they tore. */
typedef struct ages_cloth_tear {
    uint32_t a, b;                      /* the edge's particles (active LOD) */
    uint32_t triangles[2];              /* sim triangles removed with it (index into the LOD's triangles); AGES_CLOTH_INDEX_NONE when absent or already torn */
    float    stretch;                   /* length / rest length when it tore; 0 when instance_tear_edges tore it */
    uint32_t _pad0;
} ages_cloth_tear;
AGES_ASSERT_SIZE(ages_cloth_tear, 24);

/* ---- function table ----------------------------------------------------------- */

typedef struct ages_cloth_api {
    uint32_t size; uint32_t version; /* sizeof(ages_cloth_api), AGES_CLOTH_API_MINOR */

    /* ANY: fill *(ages_cloth_config*)out_config with the 5.9 defaults converted to the
     * host's units. out_config->size and ->version must be set by the caller. */
    ages_result (AGES_CALL *config_default)(ages_plugin_ctx* ctx, void* out_config);
    /* ANY: cook a cloth asset: validate the meshes, weld nothing (the host welds),
     * build adjacency, tethers (Euclidean and geodesic, 5.9 FClothTetherData), the
     * LOD embeddings, and store the default config. Deterministic: the same input gives
     * the same bytes. Uses host->parallel_for when present. */
    ages_result (AGES_CALL *asset_cook)(ages_plugin_ctx* ctx, const ages_cloth_asset_cook_desc* desc, const ages_writer* out);
    /* ANY: cook a render binding against a cooked asset (5.9 GenerateMeshToMeshVertData). */
    ages_result (AGES_CALL *binding_cook)(ages_plugin_ctx* ctx, const ages_cloth_binding_cook_desc* desc, const ages_writer* out);

    /* MAIN: assets belong to the context and are not in the state blob: after a swap the
     * host re-registers them under the same ids before state_load. The blob is untrusted
     * and fully validated (AGES_ERR_CORRUPT_DATA; AGES_ERR_VERSION for an old cook).
     * A binding's cloth asset must be registered first. An existing id fails with
     * AGES_ERR_STATE. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id, const void* blob, uint64_t blob_size, uint32_t flags);
    /* MAIN: AGES_ERR_STATE while an instance or a binding uses it. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);
    /* READ */
    ages_result (AGES_CALL *asset_info)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cloth_asset_info* out_info);

    /* MAIN: the instance starts at the animation pose of its first step. */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, const ages_cloth_instance_desc* desc, ages_cloth_instance* out_instance);
    /* MAIN */
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_cloth_instance instance);
    /* MAIN: replace the config (5.9 interactor / property updates). Stiffness, damping,
     * aerodynamics, velocity scales and collision thickness change without a reset;
     * toggles that add or remove constraints (XPBD, bending elements, self-collision,
     * geodesic tethers, mass mode) rebuild them and keep the particles. */
    ages_result (AGES_CALL *instance_set_config)(ages_plugin_ctx* ctx, ages_cloth_instance instance, const void* config);
    /* MAIN: replace the bone-attached colliders. */
    ages_result (AGES_CALL *instance_set_colliders)(ages_plugin_ctx* ctx, ages_cloth_instance instance, const ages_cloth_collider* colliders,
                                                    uint32_t count);
    /* MAIN: stale handles are skipped; returns the first error. */
    ages_result (AGES_CALL *instances_command)(ages_plugin_ctx* ctx, const ages_cloth_command* commands, uint32_t count);

    /* RANGE: step items [begin, end) of `frame`. Each item reads only its own inputs and
     * writes only its own instance and results[i]. Never fans out. Per-worker scratch
     * is sized on MAIN (instance_create, set_config, SET_LOD), so this never allocates. */
    ages_result (AGES_CALL *step_range)(ages_plugin_ctx* ctx, const ages_cloth_step_frame* frame, uint32_t begin, uint32_t end,
                                        uint32_t worker_index);
    /* MAIN: step every item. May fan out through host->parallel_for across items and
     * inside large cloths (AGES_CAP_HOST_PARALLEL with AGES_HOST_FLAG_FRAME_PARALLEL).
     * Results are bit-identical to step_range over the same items, and never depend on
     * the fan-out or the worker count. */
    ages_result (AGES_CALL *step)(ages_plugin_ctx* ctx, const ages_cloth_step_frame* frame);
    /* RANGE: deform items [begin, end): each writes only its own vertex slice. Reads the
     * instance's last step; never concurrent with a step of the same instance. */
    ages_result (AGES_CALL *deform_range)(ages_plugin_ctx* ctx, const ages_cloth_deform_frame* frame, uint32_t begin, uint32_t end,
                                          uint32_t worker_index);

    /* READ */
    ages_result (AGES_CALL *instance_info)(ages_plugin_ctx* ctx, ages_cloth_instance instance, ages_cloth_instance_info* out_info);
    /* READ: sim particles of the active LOD after the last step, in `space`
     * (AGES_CLOTH_SPACE_*). normals may be null. AGES_ERR_BUFFER_TOO_SMALL sets *out_count. */
    ages_result (AGES_CALL *instance_read_particles)(ages_plugin_ctx* ctx, ages_cloth_instance instance, int32_t space,
                                                     const ages_view* positions, const ages_view* normals, uint32_t* out_count);
    /* READ: world-space debug lines for `what` (AGES_CLOTH_DEBUG_*). Writes up to
     * `capacity`; *out_count = the number available (may exceed capacity). */
    ages_result (AGES_CALL *debug_lines)(ages_plugin_ctx* ctx, ages_cloth_instance instance, uint32_t what, ages_cloth_debug_line* out_lines,
                                         uint32_t capacity, uint32_t* out_count);
    /* READ */
    ages_result (AGES_CALL *stats)(ages_plugin_ctx* ctx, ages_cloth_stats* out_stats);

    /* ---- API minor 1 (check size / version before calling) ---- */

    /* MAIN: replace the instance's runtime pins (count 0 .. AGES_CLOTH_MAX_PINS; copied).
     * Slot i of one call and of the next is the same pin when its particle is unchanged:
     * it keeps its previous target (the glide start) and its broken state. Call it every
     * frame that a target moves; costs nothing per particle. */
    ages_result (AGES_CALL *instance_set_pins)(ages_plugin_ctx* ctx, ages_cloth_instance instance, const ages_cloth_pin* pins,
                                               uint32_t count);
    /* READ: the state of every pin slot after the last step. Writes up to `capacity`;
     * *out_count = the number of slots (AGES_ERR_BUFFER_TOO_SMALL when it exceeds capacity). */
    ages_result (AGES_CALL *instance_read_pins)(ages_plugin_ctx* ctx, ages_cloth_instance instance, ages_cloth_pin_state* out_states,
                                                uint32_t capacity, uint32_t* out_count);
    /* MAIN: tearing settings (and REPAIR). Sizes what tearing needs, so a step never allocates. */
    ages_result (AGES_CALL *instance_set_tearing)(ages_plugin_ctx* ctx, ages_cloth_instance instance, const ages_cloth_tearing* tearing);
    /* READ: tears [first, first + capacity) of the instance's tear list (oldest first);
     * *out_total = the list's length. A host polls with first = how many it has seen. */
    ages_result (AGES_CALL *instance_read_tears)(ages_plugin_ctx* ctx, ages_cloth_instance instance, uint32_t first,
                                                 ages_cloth_tear* out_tears, uint32_t capacity, uint32_t* out_total);
    /* MAIN: tear edges given as particle pairs (2 per edge), e.g. replayed from another
     * machine's tear list; already torn edges are skipped. AGES_ERR_INVALID_ARG names a
     * pair that is not an edge of the active LOD (the pairs before it are applied). */
    ages_result (AGES_CALL *instance_tear_edges)(ages_plugin_ctx* ctx, ages_cloth_instance instance, const uint32_t* pairs,
                                                 uint32_t pair_count);
    /* MAIN: overwrite the particles of the active LOD (network correction, scripted
     * poses): positions (ages_vec3, L) in `space`, velocities (ages_vec3, L/T, world
     * axes) optional (count 0 = zero velocity). Kinematic particles are skipped.
     * AGES_ERR_STATE before the instance's first step. */
    ages_result (AGES_CALL *instance_write_particles)(ages_plugin_ctx* ctx, ages_cloth_instance instance, int32_t space,
                                                      const ages_cview* positions, const ages_cview* velocities);
} ages_cloth_api;

AGES_END_C

#endif /* AGES_CLOTH_H */
