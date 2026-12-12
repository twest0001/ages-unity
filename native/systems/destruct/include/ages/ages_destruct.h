/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_destruct.h - destruction: geometry collections, fracture authoring,
 * strain-based cluster breaking, anchoring, removal, fields and caches. Public C
 * API of the "destruct" system library. Design: docs/systems/destruct/DESIGN.md.
 * Our own contract; the library behind it ports parts of Unreal Engine 5.9 and
 * is covered by the Unreal Engine EULA.
 *
 * This library does NOT simulate rigid bodies. It decides what breaks and emits
 * body operations; the host applies them to its physics engine and feeds back
 * contacts and body states (DESIGN 5.1).
 *
 * Model. A cooked collection is a tree of NODES (breadth-first, root first). A
 * BODY is one rigid body: a cluster node plus the MEMBERS still attached to it
 * (children of the cluster node, or the node itself for a leaf). Collision
 * shapes are the members' hulls in body_shapes order: one per member, except
 * that a member marked NODE_CONCAVE (its hull would over-fill it, as for a house
 * shell) is stood for by its children's hulls, level by level while the body
 * stays within max_shapes_per_body. A concave leaf has up to
 * AGES_DESTRUCT_MAX_HULL_PARTS convex parts (node.hull_part_count, asset_hull_part)
 * and is then stood for by one shape per part. A new object is one body:
 * cluster = root, members = the root's children.
 *
 * Damage. A node breaks when its strain in one step reaches its threshold. With
 * AGES_DESTRUCT_COOK_ACCUMULATE (or strain applied with STRAIN_ACCUMULATE) strain
 * also adds up over steps, as hit points: the node breaks when the sum reaches the
 * threshold (object_node_damage reads it). With crack_ratio > 0 a node whose strain
 * or sum reaches crack_ratio * threshold cracks: it stays in its body, its piece is
 * drawn slightly apart (pieces_write) and EVENT_CRACKED is queued once.
 *
 * Determinism. Fracture and cooking give the same bytes for the same mesh,
 * recipe and settings. The breaking step is deterministic for the same inputs
 * in the same order (body states, contacts, strain, fields) on the same build;
 * the physics engine feeding it usually is not, so a networked game should run
 * breaking on the server only and send the released nodes (object_node_bits or
 * the BREAK events) to clients, which apply them with object_release.
 *
 * Body frame. A body's transform places the whole collection's coordinate space,
 * scaled per axis by the object's scale S: an unmoved body has the object's
 * position and rotation, and node n of it is at body.transform * (S * node[n].rest).
 * Render vertices are stored in collection space, so a vertex is placed by its
 * node's output transform alone (that transform carries S in its scale).
 *
 * Units are the host's (ages_space). Mass kg, time s, angles rad. Strain and
 * contact impulses are in kg * host units / s.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN   never concurrent with any other call into this system.
 *   OBJECT builder calls on distinct builders may run concurrently.
 *   READ   concurrent with other READ and RANGE calls.
 *   RANGE  job-safe over a disjoint index range; never allocates, never calls back.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * Errors: a null or stale handle gives AGES_ERR_INVALID_HANDLE; NaN or infinite
 * input gives AGES_ERR_INVALID_ARG; blobs are untrusted (AGES_ERR_CORRUPT_DATA).
 * List getters copy up to `capacity` elements, always set *out_count to the total,
 * and return AGES_ERR_BUFFER_TOO_SMALL when capacity is smaller (out may be null
 * when capacity is 0).
 */
#ifndef AGES_DESTRUCT_H
#define AGES_DESTRUCT_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_DESTRUCT_API_MAJOR 1u
#define AGES_DESTRUCT_API_MINOR 3u
#define AGES_DESTRUCT_STATE_SCHEMA 3u /* 1 and 2 still load */

/* Limits (also answered by desc->query, keys "max_worlds" etc.). */
#define AGES_DESTRUCT_MAX_WORLDS       16u
#define AGES_DESTRUCT_MAX_OBJECTS      65536u /* per world */
#define AGES_DESTRUCT_MAX_BUILDERS     64u
#define AGES_DESTRUCT_MAX_NODES        65536u /* per collection */
#define AGES_DESTRUCT_MAX_LEVELS       32u
#define AGES_DESTRUCT_MAX_HULL_POINTS  255u   /* per node */
#define AGES_DESTRUCT_MAX_HULL_PARTS   8u     /* convex parts of one concave leaf */
#define AGES_DESTRUCT_MAX_FIELD_NODES  64u
#define AGES_DESTRUCT_THRESHOLD_LEVELS 8u
#define AGES_DESTRUCT_INDEX_NONE       0xFFFFFFFFu

/* System-specific results (ages_abi.h reserves -100..-199). */
#define AGES_DESTRUCT_ERR_NOT_CLOSED    -100 /* the source mesh has open boundaries */
#define AGES_DESTRUCT_ERR_CUT_FAILED    -101 /* no usable piece came out of a cut */
#define AGES_DESTRUCT_ERR_TOO_MANY      -102 /* a node, level or object limit */

AGES_DEFINE_HANDLE(ages_destruct_builder);
AGES_DEFINE_HANDLE(ages_destruct_world);
AGES_DEFINE_HANDLE(ages_destruct_object);
AGES_DEFINE_HANDLE(ages_destruct_body);
AGES_DEFINE_HANDLE(ages_destruct_recording);

/* ---- fracture authoring ---------------------------------------------------- */

typedef struct ages_destruct_mesh_desc {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_MESH_DESC_VERSION */
    ages_cview positions;            /* ages_vec3 */
    ages_cview indices;              /* uint32_t, 3 per triangle */
    ages_cview normals;              /* ages_vec3 per vertex, or count 0 */
    ages_cview uvs;                  /* float[2] per vertex, or count 0 */
    ages_cview materials;            /* uint16_t per triangle, or count 0 (all 0) */
} ages_destruct_mesh_desc;
#define AGES_DESTRUCT_MESH_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_mesh_desc, 128);

#define AGES_DESTRUCT_FRACTURE_VORONOI   1 /* site_count sites uniform in the target's bounds */
#define AGES_DESTRUCT_FRACTURE_CLUSTERED 2 /* cluster_count centres, site_count sites within cluster_radius of each */
#define AGES_DESTRUCT_FRACTURE_RADIAL    3 /* rings and spokes around center, axis */
#define AGES_DESTRUCT_FRACTURE_BRICK     4 /* brick_size, brick_bond, brick_rotation */
#define AGES_DESTRUCT_FRACTURE_PLANES    5 /* the given planes, or site_count random planes */
#define AGES_DESTRUCT_FRACTURE_SLICES    6 /* slices[k] cuts across bounds axis k, jittered */

#define AGES_DESTRUCT_BOND_STRETCHER 0u
#define AGES_DESTRUCT_BOND_STACK     1u

typedef struct ages_destruct_plane {
    ages_vec3 point;  float _pad0;
    ages_vec3 normal; float _pad1;   /* unit */
} ages_destruct_plane;
AGES_ASSERT_SIZE(ages_destruct_plane, 32);

typedef struct ages_destruct_fracture_desc {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_FRACTURE_DESC_VERSION */
    int32_t method;                  /* AGES_DESTRUCT_FRACTURE_* */
    uint32_t flags;                  /* reserved, 0 */
    uint64_t seed;
    ages_cview targets;              /* uint32_t node indices; count 0 = every leaf */
    ages_cview sites;                /* ages_vec3 explicit Voronoi sites (VORONOI), or count 0 */
    ages_cview planes;               /* ages_destruct_plane (PLANES), or count 0 */
    uint32_t site_count;             /* per target; 2..1024 */
    uint32_t cluster_count;
    float cluster_radius;            /* L */
    int32_t interior_material;       /* material id of cut faces; -1 = the neighbouring face's */
    ages_vec3 center;                /* RADIAL */
    float radius;                    /* RADIAL */
    ages_vec3 axis;                  /* RADIAL, unit */
    uint32_t radial_steps;
    uint32_t angular_steps;
    uint32_t brick_bond;             /* AGES_DESTRUCT_BOND_* */
    ages_vec3 brick_size;            /* L, in the brick_rotation frame */
    float jitter;                    /* 0..1: SLICES offsets and RADIAL angle variation */
    ages_quat brick_rotation;
    uint32_t slices[3];
    float interior_uv_scale;         /* UV units per L on cut faces; 0 = 1 */
    float min_piece_volume;          /* L^3; smaller fragments merge into their neighbour; 0 = default */
    uint32_t _pad0;
} ages_destruct_fracture_desc;
#define AGES_DESTRUCT_FRACTURE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_fracture_desc, 208);

#define AGES_DESTRUCT_WARN_PIECES_MERGED 1u /* fragments under min_piece_volume were merged or dropped */
#define AGES_DESTRUCT_WARN_CUT_SKIPPED   2u /* a cell could not be cut; its volume stays with a neighbour */

typedef struct ages_destruct_fracture_report {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_FRACTURE_REPORT_VERSION */
    uint32_t pieces_created;
    uint32_t pieces_merged;
    uint32_t warnings;               /* AGES_DESTRUCT_WARN_* */
    uint32_t _pad0;
} ages_destruct_fracture_report;
#define AGES_DESTRUCT_FRACTURE_REPORT_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_fracture_report, 24);

/* Groups the children of each target node into cluster_count new nodes (a level
 * deeper), by spatial partition. */
typedef struct ages_destruct_cluster_desc {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_CLUSTER_DESC_VERSION */
    uint32_t flags;                  /* reserved, 0 */
    uint32_t cluster_count;
    uint64_t seed;
    ages_cview targets;              /* uint32_t; count 0 = the root */
} ages_destruct_cluster_desc;
#define AGES_DESTRUCT_CLUSTER_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_cluster_desc, 48);

#define AGES_DESTRUCT_EDIT_DELETE    1 /* delete the nodes and their subtrees */
#define AGES_DESTRUCT_EDIT_MERGE     2 /* merge sibling leaves into one leaf */
#define AGES_DESTRUCT_EDIT_SET_FLAGS 3 /* flags = AGES_DESTRUCT_NODE_ANCHORED | NO_BREAK */
#define AGES_DESTRUCT_EDIT_COLLAPSE  4 /* remove a cluster, moving its children up */

typedef struct ages_destruct_edit_desc {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_EDIT_DESC_VERSION */
    int32_t kind;                    /* AGES_DESTRUCT_EDIT_* */
    uint32_t flags;
    ages_cview nodes;                /* uint32_t */
} ages_destruct_edit_desc;
#define AGES_DESTRUCT_EDIT_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_edit_desc, 40);

/* ---- nodes and cooked settings ---------------------------------------------- */

#define AGES_DESTRUCT_NODE_LEAF     1u
#define AGES_DESTRUCT_NODE_ANCHORED 2u /* a body holding it (or a descendant) is kinematic */
#define AGES_DESTRUCT_NODE_NO_BREAK 4u /* never released from its parent */
#define AGES_DESTRUCT_NODE_CONCAVE  8u /* its hull over-fills it: a body holding it collides with its children's hulls */

/* Breadth-first: parent < index, and a node's children are contiguous. */
typedef struct ages_destruct_node {
    uint32_t parent;                 /* AGES_DESTRUCT_INDEX_NONE for the root */
    uint32_t first_child;
    uint32_t child_count;
    uint32_t level;                  /* root 0 */
    uint32_t flags;                  /* AGES_DESTRUCT_NODE_* */
    uint32_t hull_first_point;
    uint32_t hull_point_count;       /* points are relative to rest; all parts, one after another */
    uint32_t hull_part_count;        /* 0 or 1: one hull; 2..AGES_DESTRUCT_MAX_HULL_PARTS: convex parts (asset_hull_part) */
    ages_transform rest;             /* node frame in collection space: pos = centre of mass, rot identity, scale 1 */
    ages_vec3 bounds_min; float volume; /* collection space */
    ages_vec3 bounds_max; float mass;
    ages_vec3 inertia;    float diameter; /* diagonal about rest; diameter = bounds diagonal */
} ages_destruct_node;
AGES_ASSERT_SIZE(ages_destruct_node, 128);

typedef struct ages_destruct_edge {
    uint32_t node_a;                 /* siblings, node_a < node_b */
    uint32_t node_b;
    float area;                      /* L^2, contact area */
    uint32_t _pad0;
} ages_destruct_edge;
AGES_ASSERT_SIZE(ages_destruct_edge, 16);

#define AGES_DESTRUCT_DAMAGE_THRESHOLD 1 /* per-level thresholds */
#define AGES_DESTRUCT_DAMAGE_STRENGTH  2 /* tensile_strength * connected area */

#define AGES_DESTRUCT_COOK_PROPAGATION 1u
#define AGES_DESTRUCT_COOK_ACCUMULATE  2u /* strain adds up over steps (hit points), see Damage above */

#define AGES_DESTRUCT_CONNECT_DELAUNAY_MST 0 /* the 5.9 default; it connects all neighbours, here the touching pieces */
#define AGES_DESTRUCT_CONNECT_PROXIMITY    1 /* every pair of touching pieces */

#define AGES_DESTRUCT_REMOVE_ON_SLEEP 1u
#define AGES_DESTRUCT_REMOVE_ON_BREAK 2u

typedef struct ages_destruct_cook_desc {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_COOK_DESC_VERSION */
    int32_t damage_model;            /* AGES_DESTRUCT_DAMAGE_* */
    uint32_t flags;                  /* AGES_DESTRUCT_COOK_* */
    float density;                   /* kg/m^3; 0 = 2500 */
    uint32_t threshold_count;        /* 1..AGES_DESTRUCT_THRESHOLD_LEVELS; deeper levels use the last */
    float thresholds[8];             /* thresholds[L - 1] releases a node of level L */
    float break_factor;              /* share of a released node's excess passed to connected siblings */
    float shock_factor;              /* share passed on by a node that held */
    int32_t connection_type;         /* AGES_DESTRUCT_CONNECT_* */
    float connection_margin;         /* L */
    uint32_t max_hull_points;        /* 4..255; 0 = 64 */
    float hull_shrink;               /* 0..0.5: shrink hulls about their centre so pieces don't start overlapping */
    uint32_t removal_flags;          /* AGES_DESTRUCT_REMOVE_* */
    float slow_speed;                /* L/s; below this a body counts as asleep; 0 = off */
    float sleep_time[2];             /* s, min and max */
    float break_time[2];
    float removal_duration[2];       /* s the piece takes to shrink away */
    float tensile_strength;          /* DAMAGE_STRENGTH: force per host-unit^2 of connected area; strain is then
                                      * a force (contact impulses are divided by dt, as in 5.9) */
    float crack_ratio;               /* 0..1: strain of crack_ratio * threshold cracks a node; 0 = off */
} ages_destruct_cook_desc;
#define AGES_DESTRUCT_COOK_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_cook_desc, 120);

typedef struct ages_destruct_submesh {
    uint32_t first_index;
    uint32_t index_count;
    int32_t material;
    uint32_t _pad0;
} ages_destruct_submesh;
AGES_ASSERT_SIZE(ages_destruct_submesh, 16);

/* Render mesh of every leaf, in collection space, grouped by material. Fill the
 * views (any may have count 0) and read the totals; BUFFER_TOO_SMALL if a
 * non-empty view is short. vertex_nodes holds the leaf node index per vertex. */
typedef struct ages_destruct_render_mesh {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_RENDER_MESH_VERSION */
    ages_view positions;             /* ages_vec3 */
    ages_view normals;               /* ages_vec3 */
    ages_view uvs;                   /* float[2] */
    ages_view vertex_nodes;          /* uint32_t */
    ages_view indices;               /* uint32_t */
    ages_view submeshes;             /* ages_destruct_submesh */
    uint32_t vertex_count;           /* out */
    uint32_t index_count;            /* out */
    uint32_t submesh_count;          /* out */
    uint32_t _pad0;
} ages_destruct_render_mesh;
#define AGES_DESTRUCT_RENDER_MESH_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_render_mesh, 168);

typedef struct ages_destruct_asset_info {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_ASSET_INFO_VERSION */
    uint32_t node_count;
    uint32_t leaf_count;
    uint32_t level_count;
    uint32_t edge_count;
    uint32_t hull_point_count;
    uint32_t _pad0;
    ages_vec3 bounds_min; float total_mass;
    ages_vec3 bounds_max; float meters_per_unit;
    uint64_t content_hash;
} ages_destruct_asset_info;
#define AGES_DESTRUCT_ASSET_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_asset_info, 72);

/* ---- worlds, objects, bodies ------------------------------------------------ */

typedef struct ages_destruct_world_desc {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_WORLD_DESC_VERSION */
    uint32_t flags;                  /* reserved, 0 */
    uint32_t max_releases_per_step;  /* 0 = unlimited; the rest breaks next step */
    float min_impulse;               /* contacts weaker than this add no strain */
    float breaking_momentum_keep;    /* 0..1: restore this share of the other body's pre-impact velocity on a break */
    uint32_t max_shapes_per_body;    /* above it a body uses its cluster node's hull; 0 = 256 */
    uint32_t _pad0;
} ages_destruct_world_desc;
#define AGES_DESTRUCT_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_world_desc, 32);

#define AGES_DESTRUCT_OBJECT_ANCHORED      1u /* starts kinematic; after a break only anchored pieces stay so */
#define AGES_DESTRUCT_OBJECT_SLEEPING      2u /* bodies are created asleep */
#define AGES_DESTRUCT_OBJECT_NO_IMPACT     4u /* contacts add no strain */
#define AGES_DESTRUCT_OBJECT_NO_REMOVAL    8u
#define AGES_DESTRUCT_OBJECT_REPLICA      16u /* breaks only through object_release (a network client's copy) */

typedef struct ages_destruct_object_desc {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_OBJECT_DESC_VERSION */
    uint64_t asset_id;
    uint64_t user;                   /* returned in BODY_CREATE ops */
    ages_transform transform;        /* scale: per axis, > 0; scales pieces, hulls, mass (strain thresholds stay) */
    uint32_t flags;                  /* AGES_DESTRUCT_OBJECT_* */
    float damage_scale;              /* multiplies thresholds; 0 = 1 */
} ages_destruct_object_desc;
#define AGES_DESTRUCT_OBJECT_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_object_desc, 80);

#define AGES_DESTRUCT_OBJECT_STATE_BROKEN  1u
#define AGES_DESTRUCT_OBJECT_STATE_PLAYING 2u /* driven by a cache */
#define AGES_DESTRUCT_OBJECT_STATE_GONE    4u /* every piece removed */

typedef struct ages_destruct_object_info {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_OBJECT_INFO_VERSION */
    uint32_t flags;                  /* AGES_DESTRUCT_OBJECT_STATE_* */
    uint32_t node_count;
    uint32_t body_count;
    uint32_t released_count;
    uint64_t asset_id;
} ages_destruct_object_info;
#define AGES_DESTRUCT_OBJECT_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_object_info, 32);

#define AGES_DESTRUCT_BODY_STATIC    0 /* same values as common physics APIs */
#define AGES_DESTRUCT_BODY_KINEMATIC 1
#define AGES_DESTRUCT_BODY_DYNAMIC   2

typedef struct ages_destruct_body_info {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_BODY_INFO_VERSION */
    ages_destruct_object object;
    int32_t type;                    /* AGES_DESTRUCT_BODY_* */
    uint32_t cluster_node;
    uint32_t shape_count;
    uint32_t flags;                  /* reserved */
    ages_transform transform;        /* as last fed */
} ages_destruct_body_info;
#define AGES_DESTRUCT_BODY_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_body_info, 80);

#define AGES_DESTRUCT_SHAPE_CLUSTER_HULL 1u /* one hull standing for all members */
#define AGES_DESTRUCT_SHAPE_PART_HULL    2u /* the shape is one convex part of its node: AGES_DESTRUCT_SHAPE_PART(flags), asset_hull_part */
#define AGES_DESTRUCT_SHAPE_PART_SHIFT   8u /* bits 8..15 of flags: the part, with SHAPE_PART_HULL */
#define AGES_DESTRUCT_SHAPE_PART(flags)  (((flags) >> AGES_DESTRUCT_SHAPE_PART_SHIFT) & 0xFFu)

/* Shape i of a body = hull of `node` (asset_hull points), placed at `local` in the
 * body frame and scaled by local.scale (the object's scale). Contacts on shape i
 * strain the body member whose subtree holds `node`. */
typedef struct ages_destruct_body_shape {
    uint32_t node;
    uint32_t flags;                  /* AGES_DESTRUCT_SHAPE_* */
    ages_transform local;            /* pos = S * node.rest.pos, rot = identity, scale = S */
} ages_destruct_body_shape;
AGES_ASSERT_SIZE(ages_destruct_body_shape, 56);

/* ---- per-step input --------------------------------------------------------- */

#define AGES_DESTRUCT_STATE_SLEEPING 1u

typedef struct ages_destruct_body_state {
    ages_destruct_body body;
    ages_transform transform;
    ages_vec3 linear_velocity;       /* of the centre of mass */
    uint32_t flags;                  /* AGES_DESTRUCT_STATE_* */
    ages_vec3 angular_velocity;
    float _pad0;
} ages_destruct_body_state;
AGES_ASSERT_SIZE(ages_destruct_body_state, 88);

typedef struct ages_destruct_contact {
    ages_destruct_body body;         /* the destruct body that was touched */
    uint64_t other_user;             /* host's id of the other body; 0 = static world */
    uint32_t shape;                  /* shape index on `body` */
    uint32_t flags;                  /* reserved, 0 */
    ages_vec3 position;              /* world */
    float impulse;                   /* normal impulse of the step */
    ages_vec3 other_velocity;        /* the other body's velocity before the step */
    float _pad0;
} ages_destruct_contact;
AGES_ASSERT_SIZE(ages_destruct_contact, 56);

/* Direct damage. node != INDEX_NONE strains that node; otherwise every member of
 * the matching bodies within `radius` of `position` is strained. With
 * STRAIN_ACCUMULATE the strain adds to the node's accumulated damage instead
 * (a load over time: pass rate * dt each step). */
#define AGES_DESTRUCT_STRAIN_ACCUMULATE 1u
typedef struct ages_destruct_strain {
    ages_destruct_object object;     /* null = every object */
    ages_destruct_body body;         /* null = every body of the object */
    uint32_t node;
    uint32_t flags;                  /* AGES_DESTRUCT_STRAIN_* */
    ages_vec3 position;
    float radius;                    /* L */
    float strain;
    float _pad0;
} ages_destruct_strain;
AGES_ASSERT_SIZE(ages_destruct_strain, 48);

/* ---- fields ----------------------------------------------------------------- *
 * A field is a small expression tree in a flat array: children come before their
 * parents. Scalar nodes give one float per sample position, vector nodes a vec3. */
#define AGES_DESTRUCT_FIELD_UNIFORM_SCALAR  1 /* magnitude */
#define AGES_DESTRUCT_FIELD_RADIAL_FALLOFF  2 /* centre = position, radius */
#define AGES_DESTRUCT_FIELD_PLANE_FALLOFF   3 /* position, vector = plane normal, radius = distance */
#define AGES_DESTRUCT_FIELD_BOX_FALLOFF     4 /* position, rotation, vector = half extents */
#define AGES_DESTRUCT_FIELD_NOISE           5 /* min_range..max_range, radius = feature size */
#define AGES_DESTRUCT_FIELD_UNIFORM_VECTOR  6 /* vector * magnitude */
#define AGES_DESTRUCT_FIELD_RADIAL_VECTOR   7 /* away from position, times magnitude */
#define AGES_DESTRUCT_FIELD_RANDOM_VECTOR   8 /* unit random per sample, times magnitude */
#define AGES_DESTRUCT_FIELD_SUM_SCALAR      9 /* child_a (op) child_b */
#define AGES_DESTRUCT_FIELD_SUM_VECTOR     10 /* (child_a (op) child_b) * magnitude, per component */
#define AGES_DESTRUCT_FIELD_CULL           11 /* child_a where child_b != 0 (op = OUTSIDE inverts) */

#define AGES_DESTRUCT_OP_MULTIPLY 0
#define AGES_DESTRUCT_OP_DIVIDE   1
#define AGES_DESTRUCT_OP_ADD      2
#define AGES_DESTRUCT_OP_SUBTRACT 3
#define AGES_DESTRUCT_CULL_INSIDE  0
#define AGES_DESTRUCT_CULL_OUTSIDE 1

#define AGES_DESTRUCT_FALLOFF_NONE        0
#define AGES_DESTRUCT_FALLOFF_LINEAR      1
#define AGES_DESTRUCT_FALLOFF_INVERSE     2
#define AGES_DESTRUCT_FALLOFF_SQUARED     3
#define AGES_DESTRUCT_FALLOFF_LOGARITHMIC 4

typedef struct ages_destruct_field_node {
    int32_t type;                    /* AGES_DESTRUCT_FIELD_* */
    int32_t op;
    int32_t child_a;                 /* index below this one, or -1 */
    int32_t child_b;
    ages_vec3 position; float radius;
    ages_vec3 vector;   float magnitude;
    float min_range;
    float max_range;
    float default_value;             /* outside the shape */
    int32_t falloff;                 /* AGES_DESTRUCT_FALLOFF_* */
    ages_quat rotation;
} ages_destruct_field_node;
AGES_ASSERT_SIZE(ages_destruct_field_node, 80);

#define AGES_DESTRUCT_TARGET_STRAIN           1 /* scalar: external strain */
#define AGES_DESTRUCT_TARGET_LINEAR_VELOCITY  2 /* vector, added */
#define AGES_DESTRUCT_TARGET_ANGULAR_VELOCITY 3 /* vector, added */
#define AGES_DESTRUCT_TARGET_LINEAR_IMPULSE   4 /* vector */
#define AGES_DESTRUCT_TARGET_KILL             5 /* scalar > 0 removes */
#define AGES_DESTRUCT_TARGET_ANCHOR           6 /* scalar > 0 anchors the node */
#define AGES_DESTRUCT_TARGET_RELEASE_ANCHOR   7 /* scalar > 0 un-anchors */

typedef struct ages_destruct_field_cmd {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_FIELD_CMD_VERSION */
    int32_t target;                  /* AGES_DESTRUCT_TARGET_* */
    uint32_t flags;                  /* reserved, 0 */
    ages_cview nodes;                /* ages_destruct_field_node; the last one is the result */
    ages_destruct_object object;     /* null = every object in the world */
    uint64_t seed;                   /* noise and random */
} ages_destruct_field_cmd;
#define AGES_DESTRUCT_FIELD_CMD_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_field_cmd, 56);

/* RANGE: evaluate cmd's field at positions[i] into out[i] (float, or ages_vec3
 * for vector fields). */
typedef struct ages_destruct_field_batch {
    const ages_destruct_field_cmd* cmd;
    ages_cview positions;            /* ages_vec3 */
    ages_view out;
} ages_destruct_field_batch;
AGES_ASSERT_SIZE(ages_destruct_field_batch, 56);

typedef struct ages_destruct_step_desc {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_STEP_DESC_VERSION */
    float dt;                        /* s, > 0 */
    uint32_t flags;                  /* reserved, 0 */
} ages_destruct_step_desc;
#define AGES_DESTRUCT_STEP_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_step_desc, 16);

/* ---- output ----------------------------------------------------------------- *
 * Apply ops to the physics engine in queue order.
 *   BODY_CREATE      body, object, parent_body (null for a new object), type,
 *                    transform, velocities, mass, center_of_mass (body frame),
 *                    shape_count (read body_shapes), user = object user.
 *   BODY_SET_SHAPES  body: shapes changed; read body_shapes again; mass, com.
 *   BODY_DESTROY     body. Its handle is stale after this op is drained.
 *   BODY_SET_TYPE    body, type.
 *   BODY_SET_VELOCITY / BODY_IMPULSE   body, linear (and angular) values.
 *   OTHER_SET_VELOCITY   user = the contact's other_user; linear_velocity = its
 *                        velocity before the impact. The host sets that body's
 *                        velocity to lerp(current, linear_velocity,
 *                        breaking_momentum_keep). Not sent when keep is 0.
 *   BODY_SET_TRANSFORM   body, transform, linear and angular velocity: object_set_poses
 *                        moved it; the host teleports its body there. */
#define AGES_DESTRUCT_OP_BODY_CREATE        1
#define AGES_DESTRUCT_OP_BODY_SET_SHAPES    2
#define AGES_DESTRUCT_OP_BODY_DESTROY       3
#define AGES_DESTRUCT_OP_BODY_SET_TYPE      4
#define AGES_DESTRUCT_OP_BODY_SET_VELOCITY  5
#define AGES_DESTRUCT_OP_BODY_IMPULSE       6
#define AGES_DESTRUCT_OP_OTHER_SET_VELOCITY 7
#define AGES_DESTRUCT_OP_BODY_SET_TRANSFORM 8

typedef struct ages_destruct_op {
    int32_t kind;                    /* AGES_DESTRUCT_OP_* */
    int32_t type;                    /* AGES_DESTRUCT_BODY_* */
    ages_destruct_body body;
    ages_destruct_body parent_body;
    ages_destruct_object object;
    ages_transform transform;
    ages_vec3 linear_velocity; float mass;
    ages_vec3 angular_velocity; uint32_t shape_count;
    ages_vec3 center_of_mass; uint32_t flags; /* AGES_DESTRUCT_OBJECT_SLEEPING */
    uint64_t user;
} ages_destruct_op;
AGES_ASSERT_SIZE(ages_destruct_op, 136);

#define AGES_DESTRUCT_EVENT_BREAK           1 /* node released */
#define AGES_DESTRUCT_EVENT_CRUMBLE         2 /* a cluster lost all connections at once */
#define AGES_DESTRUCT_EVENT_REMOVAL_BEGIN   3
#define AGES_DESTRUCT_EVENT_REMOVED         4
#define AGES_DESTRUCT_EVENT_OBJECT_GONE     5
#define AGES_DESTRUCT_EVENT_RECORDING_ENDED 6
#define AGES_DESTRUCT_EVENT_FROZEN          7 /* a released body turned static (budget freeze_after_sleep or the cap) */
#define AGES_DESTRUCT_EVENT_CRACKED         8 /* a node cracked but holds (crack_ratio); once per node */

#define AGES_DESTRUCT_EVENT_FORCED 1u /* BREAK: released by object_release, not by strain */

typedef struct ages_destruct_event {
    int32_t kind;                    /* AGES_DESTRUCT_EVENT_* */
    uint32_t node;
    ages_destruct_object object;
    ages_destruct_body body;         /* the node's new body for BREAK */
    uint32_t level;
    uint32_t flags;                  /* AGES_DESTRUCT_EVENT_FORCED */
    ages_vec3 position; float strain;
    ages_vec3 velocity; float mass;
} ages_destruct_event;
AGES_ASSERT_SIZE(ages_destruct_event, 64);

/* Where one body of an object is, keyed by a node so it travels between
 * worlds whose body handles differ (a host and its clients). object_poses
 * writes one per body; node is the body's cluster node, or its first member for
 * a body split off by connectivity (it shares its parent's cluster node).
 * object_set_poses moves the receiving world's body named by the same node. */
typedef struct ages_destruct_pose {
    uint32_t node;
    int32_t type;                    /* AGES_DESTRUCT_BODY_* */
    ages_vec3 position;              /* world point of the node's rest centre */
    uint32_t flags;                  /* AGES_DESTRUCT_STATE_* */
    ages_quat rotation;              /* the body's rotation */
    ages_vec3 linear_velocity;       /* of the body's centre of mass */
    float _pad0;
    ages_vec3 angular_velocity;
    float _pad1;
} ages_destruct_pose;
AGES_ASSERT_SIZE(ages_destruct_pose, 72);

/* RANGE over objects [begin, end): object i writes node_count transforms to
 * out[first_slot[i] + node], from the last fed body states (or the cache time).
 * A removed node has scale 0; a shrinking one scales about its centre. */
typedef struct ages_destruct_pieces_batch {
    ages_destruct_world world;
    ages_cview objects;              /* ages_destruct_object */
    ages_cview first_slot;           /* uint32_t */
    ages_view out;                   /* ages_transform */
} ages_destruct_pieces_batch;
AGES_ASSERT_SIZE(ages_destruct_pieces_batch, 80);

/* ---- caches ----------------------------------------------------------------- */

typedef struct ages_destruct_record_desc {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_RECORD_DESC_VERSION */
    float position_tolerance;        /* L; keys within it are dropped; 0 = 1 mm */
    float angle_tolerance;           /* rad; 0 = 0.5 degrees */
    ages_cview objects;              /* ages_destruct_object; count 0 = all */
    float max_seconds;               /* 0 = 60 */
    uint32_t flags;                  /* reserved, 0 */
} ages_destruct_record_desc;
#define AGES_DESTRUCT_RECORD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_record_desc, 48);

#define AGES_DESTRUCT_PLAY_DRIVE_BODIES 1u /* also emit kinematic body ops so debris collides */

typedef struct ages_destruct_play_desc {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_PLAY_DESC_VERSION */
    ages_destruct_object object;     /* must use the recorded asset */
    uint64_t cache_id;
    uint32_t track;                  /* which recorded object */
    uint32_t flags;                  /* AGES_DESTRUCT_PLAY_* */
    float time;                      /* s; calling again scrubs */
    uint32_t _pad0;
} ages_destruct_play_desc;
#define AGES_DESTRUCT_PLAY_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_play_desc, 40);

/* ---- debug ------------------------------------------------------------------ */

#define AGES_DESTRUCT_DEBUG_EDGE_BROKEN 1u

typedef struct ages_destruct_debug_edge {
    ages_destruct_object object;
    uint32_t node_a;
    uint32_t node_b;
    float strain;                    /* larger accumulated strain of the two nodes, as a share of its threshold */
    uint32_t flags;                  /* AGES_DESTRUCT_DEBUG_EDGE_* */
} ages_destruct_debug_edge;
AGES_ASSERT_SIZE(ages_destruct_debug_edge, 24);

/* ---- networking ------------------------------------------------------------- */

/* Release exactly these nodes, as if their strain had broken them: no threshold,
 * no propagation, no strain left on neighbours. Ancestors not yet released are
 * released first; already released or removed nodes are skipped. What is left of
 * each body splits into connected islands as in a normal break. Nodes are
 * applied in ascending order (breadth-first: parents first), so a whole
 * released bitmask can be given at once. Queues ops and BREAK events (FORCED). */
typedef struct ages_destruct_release_desc {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_RELEASE_DESC_VERSION */
    ages_destruct_object object;
    ages_cview nodes;                /* uint32_t node indices */
    ages_vec3 impulse;               /* world; each released body gains impulse / its mass of velocity */
    uint32_t flags;                  /* AGES_DESTRUCT_RELEASE_* */
} ages_destruct_release_desc;
#define AGES_DESTRUCT_RELEASE_CRACK 1u /* crack the nodes (EVENT_CRACKED, FORCED) instead of releasing them */
#define AGES_DESTRUCT_RELEASE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_release_desc, 56);

#define AGES_DESTRUCT_BITS_RELEASED 1 /* bit n: node n is no longer part of its parent's body */
#define AGES_DESTRUCT_BITS_REMOVED  2 /* bit n: node n was removed (killed, culled or shrunk away) */
#define AGES_DESTRUCT_BITS_CRACKED  3 /* bit n: node n cracked (crack_ratio or RELEASE_CRACK) */

/* ---- budget ----------------------------------------------------------------- *
 * Keeps debris affordable. Only released (broken-off) bodies are touched; an
 * intact object never is. Applied at the end of each step, oldest bodies first. */
#define AGES_DESTRUCT_BUDGET_FREEZE_OVER_CAP 1u /* over the cap, freeze (static) instead of removing */

typedef struct ages_destruct_budget_desc {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_BUDGET_DESC_VERSION */
    uint32_t max_dynamic_bodies;     /* 0 = no cap; over it the oldest released dynamic bodies are removed (or frozen) */
    uint32_t flags;                  /* AGES_DESTRUCT_BUDGET_* */
    float freeze_after_sleep;        /* s asleep before a released body turns static for good; 0 = never */
    float min_volume;                /* L^3: released bodies smaller than this are removed once asleep; 0 = off */
    float removal_duration;          /* s culled bodies take to shrink away; 0 = at once */
    uint32_t _pad0;
} ages_destruct_budget_desc;
#define AGES_DESTRUCT_BUDGET_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_budget_desc, 32);

typedef struct ages_destruct_world_stats {
    uint32_t size; uint32_t version; /* AGES_DESTRUCT_WORLD_STATS_VERSION */
    uint32_t objects;
    uint32_t bodies;
    uint32_t dynamic_bodies;         /* awake or asleep */
    uint32_t sleeping_bodies;
    uint32_t frozen_bodies;          /* released bodies made static by the budget */
    uint32_t culled_total;           /* bodies removed or frozen by the budget since the world was made */
} ages_destruct_world_stats;
#define AGES_DESTRUCT_WORLD_STATS_VERSION 1u
AGES_ASSERT_SIZE(ages_destruct_world_stats, 32);

/* ---- function table --------------------------------------------------------- */

typedef struct ages_destruct_api {
    uint32_t size; uint32_t version; /* sizeof(ages_destruct_api), AGES_DESTRUCT_API_MINOR */

    /* MAIN: copies the mesh. AGES_DESTRUCT_ERR_NOT_CLOSED for open meshes. Any
     * closed shape fractures, concave or with cavities; a mesh of several solids
     * becomes a compound (root = cluster, one child part per solid). */
    ages_result (AGES_CALL *builder_create)(ages_plugin_ctx* ctx, const ages_destruct_mesh_desc* mesh, ages_destruct_builder* out_builder);
    /* MAIN */
    ages_result (AGES_CALL *builder_destroy)(ages_plugin_ctx* ctx, ages_destruct_builder builder);
    /* OBJECT: adds children under each target leaf. All or nothing per target. */
    ages_result (AGES_CALL *builder_fracture)(ages_plugin_ctx* ctx, ages_destruct_builder builder, const ages_destruct_fracture_desc* desc,
                                              ages_destruct_fracture_report* out_report);
    /* READ: the sites desc would use on its first target (editor preview). */
    ages_result (AGES_CALL *builder_sites)(ages_plugin_ctx* ctx, ages_destruct_builder builder, const ages_destruct_fracture_desc* desc,
                                           ages_vec3* out_sites, uint32_t capacity, uint32_t* out_count);
    /* OBJECT */
    ages_result (AGES_CALL *builder_cluster)(ages_plugin_ctx* ctx, ages_destruct_builder builder, const ages_destruct_cluster_desc* desc);
    /* OBJECT: node indices change afterwards (breadth-first order is restored). */
    ages_result (AGES_CALL *builder_edit)(ages_plugin_ctx* ctx, ages_destruct_builder builder, const ages_destruct_edit_desc* desc);
    /* READ */
    ages_result (AGES_CALL *builder_nodes)(ages_plugin_ctx* ctx, ages_destruct_builder builder, ages_destruct_node* out_nodes,
                                           uint32_t capacity, uint32_t* out_count);
    /* READ */
    ages_result (AGES_CALL *builder_render_mesh)(ages_plugin_ctx* ctx, ages_destruct_builder builder, ages_destruct_render_mesh* mesh);
    /* OBJECT: hulls, mass properties, connection graph, settings -> asset blob.
     * Same builder operations and desc give the same bytes. */
    ages_result (AGES_CALL *builder_cook)(ages_plugin_ctx* ctx, ages_destruct_builder builder, const ages_destruct_cook_desc* desc,
                                          const ages_writer* out);
    /* READ: the 5.9 defaults in the host's units. */
    ages_result (AGES_CALL *default_cook)(ages_plugin_ctx* ctx, ages_destruct_cook_desc* out_desc);

    /* MAIN: copies the blob. AGES_ERR_STATE if the id exists, UNSUPPORTED if cooked for other units. */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id, const void* blob, uint64_t blob_size);
    /* MAIN: AGES_ERR_STATE while objects use it. */
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);
    /* READ */
    ages_result (AGES_CALL *asset_info)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_destruct_asset_info* out_info);
    /* READ */
    ages_result (AGES_CALL *asset_nodes)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_destruct_node* out_nodes, uint32_t capacity,
                                         uint32_t* out_count);
    /* READ */
    ages_result (AGES_CALL *asset_edges)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_destruct_edge* out_edges, uint32_t capacity,
                                         uint32_t* out_count);
    /* READ: hull points of a node, relative to node.rest (cook them in the physics engine). */
    ages_result (AGES_CALL *asset_hull)(ages_plugin_ctx* ctx, uint64_t asset_id, uint32_t node, ages_vec3* out_points, uint32_t capacity,
                                        uint32_t* out_count);

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_destruct_world_desc* desc, ages_destruct_world* out_world);
    /* MAIN: emits no ops; the host drops its bodies itself. */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_destruct_world world);
    /* MAIN: queues BODY_CREATE. */
    ages_result (AGES_CALL *object_create)(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_object_desc* desc,
                                           ages_destruct_object* out_object);
    /* MAIN: queues BODY_DESTROY for its bodies. */
    ages_result (AGES_CALL *object_destroy)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object);
    /* READ */
    ages_result (AGES_CALL *object_info)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object,
                                         ages_destruct_object_info* out_info);
    /* READ */
    ages_result (AGES_CALL *body_info)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_body body,
                                       ages_destruct_body_info* out_info);
    /* READ */
    ages_result (AGES_CALL *body_shapes)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_body body,
                                         ages_destruct_body_shape* out_shapes, uint32_t capacity, uint32_t* out_count);

    /* MAIN: stale bodies are skipped. */
    ages_result (AGES_CALL *bodies_set_state)(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_body_state* states,
                                              uint32_t count);
    /* MAIN: contacts of the last physics step; stale bodies are skipped. */
    ages_result (AGES_CALL *contacts_add)(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_contact* contacts,
                                          uint32_t count);
    /* MAIN */
    ages_result (AGES_CALL *strain_apply)(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_strain* strains,
                                          uint32_t count);
    /* MAIN */
    ages_result (AGES_CALL *fields_apply)(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_field_cmd* cmds,
                                          uint32_t count);
    /* MAIN: evaluate strain, release, split islands, run removal timers, queue ops and events. */
    ages_result (AGES_CALL *step)(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_step_desc* desc);
    /* MAIN: moves up to `capacity` oldest ops out; *out_remaining gets what is left. */
    ages_result (AGES_CALL *ops_drain)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_op* out_ops, uint32_t capacity,
                                       uint32_t* out_count, uint32_t* out_remaining);
    /* MAIN */
    ages_result (AGES_CALL *events_drain)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_event* out_events,
                                          uint32_t capacity, uint32_t* out_count, uint32_t* out_remaining);

    /* RANGE */
    ages_result (AGES_CALL *pieces_write_range)(ages_plugin_ctx* ctx, const ages_destruct_pieces_batch* batch, uint32_t begin, uint32_t end);
    /* RANGE */
    ages_result (AGES_CALL *field_sample_range)(ages_plugin_ctx* ctx, const ages_destruct_field_batch* batch, uint32_t begin, uint32_t end);

    /* MAIN */
    ages_result (AGES_CALL *cache_record_begin)(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_record_desc* desc,
                                                ages_destruct_recording* out_recording);
    /* MAIN: writes the cache blob (out may be null to discard) and ends the recording. */
    ages_result (AGES_CALL *cache_record_end)(ages_plugin_ctx* ctx, ages_destruct_recording recording, const ages_writer* out);
    /* MAIN: copies the blob. */
    ages_result (AGES_CALL *cache_register)(ages_plugin_ctx* ctx, uint64_t cache_id, const void* blob, uint64_t blob_size);
    /* MAIN: AGES_ERR_STATE while playing. */
    ages_result (AGES_CALL *cache_unregister)(ages_plugin_ctx* ctx, uint64_t cache_id);
    /* MAIN */
    ages_result (AGES_CALL *cache_play)(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_play_desc* desc);
    /* MAIN: the object keeps the pose; its bodies become dynamic again. */
    ages_result (AGES_CALL *cache_stop)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object);

    /* READ: connection edges of one object (or all, with a null object). */
    ages_result (AGES_CALL *debug_snapshot)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object,
                                            ages_destruct_debug_edge* out_edges, uint32_t capacity, uint32_t* out_count);

    /* ---- minor 1 ---- */
    /* MAIN: see ages_destruct_release_desc. */
    ages_result (AGES_CALL *object_release)(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_release_desc* desc);
    /* READ: a bitmask over the object's nodes (AGES_DESTRUCT_BITS_*), 32 nodes per word,
     * node n in word n / 32, bit n % 32. *out_count = (node_count + 31) / 32. */
    ages_result (AGES_CALL *object_node_bits)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object,
                                              int32_t kind, uint32_t* out_words, uint32_t capacity, uint32_t* out_count);
    /* MAIN: null desc = no budget. */
    ages_result (AGES_CALL *world_set_budget)(ages_plugin_ctx* ctx, ages_destruct_world world, const ages_destruct_budget_desc* desc);
    /* READ */
    ages_result (AGES_CALL *world_stats)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_world_stats* out_stats);

    /* ---- minor 2 ---- */
    /* READ: points of convex part `part` of a node (0 <= part < max(1, hull_part_count)), relative to node.rest. */
    ages_result (AGES_CALL *asset_hull_part)(ages_plugin_ctx* ctx, uint64_t asset_id, uint32_t node, uint32_t part,
                                             ages_vec3* out_points, uint32_t capacity, uint32_t* out_count);
    /* READ: each node's accumulated damage as a share of its threshold (0 = none, 1 = breaks); released and
     * removed nodes read 1. */
    ages_result (AGES_CALL *object_node_damage)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object,
                                                float* out_damage, uint32_t capacity, uint32_t* out_count);

    /* ---- minor 3 ---- */
    /* READ: one pose per live body of the object, in body slot order (the host side
     * of debris sync). *out_count = the number of bodies. */
    ages_result (AGES_CALL *object_poses)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object,
                                          ages_destruct_pose* out_poses, uint32_t capacity, uint32_t* out_count);
    /* MAIN: the client side. Each pose moves the body it names (skipped when no
     * body goes by pose.node yet: replicate node bits first) and sets its velocity,
     * sleep flag and type. A body that moves queues BODY_SET_TRANSFORM; one whose
     * type changes queues BODY_SET_TYPE (static from a dynamic body = frozen).
     * *out_applied (may be null) = poses that found a body. */
    ages_result (AGES_CALL *object_set_poses)(ages_plugin_ctx* ctx, ages_destruct_world world, ages_destruct_object object,
                                              const ages_destruct_pose* poses, uint32_t count, uint32_t* out_applied);
} ages_destruct_api;

AGES_END_C

#endif /* AGES_DESTRUCT_H */
