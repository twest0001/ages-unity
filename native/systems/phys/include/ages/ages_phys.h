/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_phys.h - rigid-body physics: shapes, bodies, contacts, joints, islands and
 * sleeping, scene queries and events. Public C API of the "phys" system library.
 * Design: docs/systems/phys/DESIGN.md. Our own contract; the library behind it is
 * ported from Unreal Engine 5.9 and is covered by the Unreal Engine EULA.
 *
 * Engine-neutral. Every position, direction and length is in the host's space and
 * units (ages_space); the library converts to its internal scale at this boundary
 * (DESIGN section 8). Mass is kilograms, time seconds, angles radians, density
 * kg per cubic metre. Quaternions are (x, y, z, w).
 *
 * Unit column used in comments: L = host length unit, M = kg, T = s.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system. world_step may
 *         fan out through host->parallel_for (AGES_CAP_HOST_PARALLEL, DESIGN 6).
 *   READ  concurrent with other READ and RANGE calls.
 *   RANGE job-safe over a disjoint index range; never allocates, never calls back.
 *   ANY   touches no world: callable from any thread at any time (cooking).
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_PHYS_H
#define AGES_PHYS_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_PHYS_API_MAJOR 1u
#define AGES_PHYS_API_MINOR 0u
#define AGES_PHYS_STATE_SCHEMA 1u

/* Limits (also answered by desc->query). */
#define AGES_PHYS_MAX_WORLDS 16u
#define AGES_PHYS_MAX_BODIES 1048576u        /* per world */
#define AGES_PHYS_MAX_JOINTS 262144u         /* per world */
#define AGES_PHYS_MAX_SHAPES_PER_BODY 256u
#define AGES_PHYS_MAX_CHANNELS 64u
#define AGES_PHYS_MAX_SUBSTEPS 16u
#define AGES_PHYS_MAX_ITERATIONS 255u
#define AGES_PHYS_MAX_CONVEX_POINTS 65536u   /* cook input */
#define AGES_PHYS_MAX_HULL_VERTICES 255u     /* cooked hull */
#define AGES_PHYS_MAX_MESH_TRIANGLES 16777216u
#define AGES_PHYS_MAX_HEIGHTFIELD_SIDE 8193u /* rows and columns */
#define AGES_PHYS_INDEX_NONE 0xFFFFFFFFu

AGES_DEFINE_HANDLE(ages_phys_world);
AGES_DEFINE_HANDLE(ages_phys_body);
AGES_DEFINE_HANDLE(ages_phys_joint);

/* ---- geometry ------------------------------------------------------------- */

/* Shape and query geometry kinds. */
#define AGES_PHYS_GEOM_SPHERE      1
#define AGES_PHYS_GEOM_BOX         2
#define AGES_PHYS_GEOM_CAPSULE     3
#define AGES_PHYS_GEOM_CONVEX      4 /* registered geometry asset (geometry_id) */
#define AGES_PHYS_GEOM_MESH        5 /* registered geometry asset; static or kinematic bodies only */
#define AGES_PHYS_GEOM_HEIGHTFIELD 6 /* registered geometry asset; static or kinematic bodies only */

/* Cook flags. */
#define AGES_PHYS_COOK_FLIP_WINDING 1u /* mesh: swap b and c of every triangle before cooking */
#define AGES_PHYS_COOK_NO_SIMPLIFY  2u /* convex: keep every hull vertex (no merge of near-coplanar faces) */
#define AGES_PHYS_COOK_CULL_BACKFACE_QUERIES 4u /* mesh/heightfield: rays ignore back faces */

/* Convex hull from a point cloud. The library builds the hull (5.9 hull builder),
 * merges near-coplanar faces and reduces it to at most AGES_PHYS_MAX_HULL_VERTICES. */
typedef struct ages_phys_convex_cook_desc {
    uint32_t size; uint32_t version; /* AGES_PHYS_CONVEX_COOK_DESC_VERSION */
    ages_cview points;               /* ages_vec3, L; 4..AGES_PHYS_MAX_CONVEX_POINTS */
    float margin;                    /* L; rounding radius kept inside the hull; < 0 = library default */
    uint32_t flags;                  /* AGES_PHYS_COOK_* */
} ages_phys_convex_cook_desc;
#define AGES_PHYS_CONVEX_COOK_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_convex_cook_desc, 40);

/* Triangle mesh. The outward (front) face normal of triangle (a, b, c) is
 * normalize(cross(b - a, c - a)) evaluated with the plain formula, in whatever
 * handedness the host uses. Back faces do not generate contacts. */
typedef struct ages_phys_mesh_cook_desc {
    uint32_t size; uint32_t version; /* AGES_PHYS_MESH_COOK_DESC_VERSION */
    ages_cview points;               /* ages_vec3, L */
    ages_cview indices;              /* uint32_t, 3 per triangle */
    ages_cview face_materials;       /* uint16_t per triangle (index into the shape's material list), or count 0 */
    uint32_t flags;                  /* AGES_PHYS_COOK_* */
    uint32_t _pad0;
} ages_phys_mesh_cook_desc;
#define AGES_PHYS_MESH_COOK_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_mesh_cook_desc, 88);

/* Height field. Sample (row r, column c) sits at
 *   r * row_spacing * space.forward + c * col_spacing * space.right + height * space.up
 * in shape-local space (the library maps this onto its internal grid; for
 * left-handed hosts, where dot(right, cross(forward, up)) < 0, it mirrors columns so
 * the grid stays a proper rotation). */
#define AGES_PHYS_HEIGHTFIELD_HOLE 255u /* cell material index that removes the cell */
typedef struct ages_phys_heightfield_cook_desc {
    uint32_t size; uint32_t version; /* AGES_PHYS_HEIGHTFIELD_COOK_DESC_VERSION */
    uint32_t rows;                   /* 2..AGES_PHYS_MAX_HEIGHTFIELD_SIDE */
    uint32_t cols;                   /* 2..AGES_PHYS_MAX_HEIGHTFIELD_SIDE */
    ages_cview heights;              /* float, L, rows * cols, row-major */
    ages_cview cell_materials;       /* uint8_t per cell ((rows-1) * (cols-1)), or count 0; HOLE removes a cell */
    float row_spacing;               /* L, > 0 */
    float col_spacing;               /* L, > 0 */
    uint32_t flags;                  /* AGES_PHYS_COOK_* */
    uint32_t _pad0;
} ages_phys_heightfield_cook_desc;
#define AGES_PHYS_HEIGHTFIELD_COOK_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_heightfield_cook_desc, 80);

/* geometry_register flags */
#define AGES_PHYS_REG_RETAIN 1u /* zero-copy: the host keeps the blob alive and unchanged until unregister */

/* The caller sets size and version before geometry_info. Mass properties are for
 * density 1 kg/m^3 at scale 1; inertia is diagonal in the inertia_rotation frame. */
typedef struct ages_phys_geometry_info {
    uint32_t size; uint32_t version; /* AGES_PHYS_GEOMETRY_INFO_VERSION */
    int32_t kind;                    /* AGES_PHYS_GEOM_* */
    uint32_t vertex_count;
    uint32_t face_count;             /* hull faces, mesh triangles or height-field cells */
    float margin;                    /* L */
    ages_vec3 bounds_min;            /* L, shape-local */
    float volume;                    /* L^3 */
    ages_vec3 bounds_max;
    float mass;                      /* kg at 1 kg/m^3 */
    ages_vec3 center_of_mass;        /* L */
    float _pad0;
    ages_vec3 inertia;               /* M L^2 at 1 kg/m^3 */
    float _pad1;
    ages_quat inertia_rotation;
    uint64_t content_hash;           /* FNV-1a 64 of the cooked payload */
} ages_phys_geometry_info;
#define AGES_PHYS_GEOMETRY_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_geometry_info, 112);

/* ---- materials ------------------------------------------------------------ */

#define AGES_PHYS_COMBINE_AVERAGE  0 /* When two shapes disagree the larger mode wins */
#define AGES_PHYS_COMBINE_MIN      1 /* (5.9 rule): AVERAGE < MIN < MULTIPLY < MAX. */
#define AGES_PHYS_COMBINE_MULTIPLY 2
#define AGES_PHYS_COMBINE_MAX      3

typedef struct ages_phys_material {
    uint32_t size; uint32_t version; /* AGES_PHYS_MATERIAL_VERSION */
    float friction;                  /* dynamic; default 0.5 */
    float static_friction;           /* default 0 (= use friction) */
    float restitution;               /* 0..1; default 0.1 */
    float density;                   /* kg/m^3; default 1000 */
    float linear_drag;               /* 1/T; default 0 */
    float angular_drag;              /* 1/T; default 0 */
    float sleep_linear_threshold;    /* L/T; < 0 = library default (1 cm/s in host units) */
    float sleep_angular_threshold;   /* rad/T; < 0 = library default */
    int32_t sleep_counter_threshold; /* steps below the thresholds before sleeping; < 0 = default 20 */
    float base_friction_impulse;     /* M L/T; "sticky" friction; default 0 */
    int32_t friction_combine;        /* AGES_PHYS_COMBINE_* */
    int32_t restitution_combine;     /* AGES_PHYS_COMBINE_* */
    uint32_t surface_type;           /* host surface id (footsteps, character queries); 0 = none */
    uint32_t _pad0;
} ages_phys_material;
#define AGES_PHYS_MATERIAL_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_material, 64);

/* ---- collision filtering ---------------------------------------------------- *
 * 5.9 channel model. Each shape is in one channel (0..63) and has a block mask and
 * an overlap mask over channels.
 *   Simulation: shapes A and B collide iff A.block has B's channel AND B.block has
 *   A's channel, both have AGES_PHYS_SHAPE_SIM, and the body rule passes: at least
 *   one body dynamic; collision groups compatible (0 = with all, -1 = with none,
 *   g = only with g and 0); the pair is not ignored (collision_ignore) and not two
 *   bodies of a joint with collision disabled.
 *   Probe shapes (AGES_PHYS_SHAPE_PROBE) use the same rule with block OR overlap
 *   masks, never push, and report PROBE_BEGIN/END events.
 *   Queries: see ages_phys_query. */
typedef struct ages_phys_filter {
    uint64_t block_mask;   /* channels this shape blocks */
    uint64_t overlap_mask; /* channels this shape overlaps (queries, probes) */
    uint32_t channel;      /* 0..63 */
    uint32_t mask_filter;  /* low 6 bits; a query whose ignore_mask_filter shares a bit skips the shape */
} ages_phys_filter;
AGES_ASSERT_SIZE(ages_phys_filter, 24);

/* ---- bodies and shapes -------------------------------------------------------- */

#define AGES_PHYS_BODY_STATIC    0
#define AGES_PHYS_BODY_KINEMATIC 1
#define AGES_PHYS_BODY_DYNAMIC   2

/* Shape flags */
#define AGES_PHYS_SHAPE_SIM       1u  /* takes part in simulation contacts */
#define AGES_PHYS_SHAPE_QUERY     2u  /* visible to scene queries */
#define AGES_PHYS_SHAPE_PROBE     4u  /* detects overlaps, never pushes; PROBE events */
#define AGES_PHYS_SHAPE_NOTIFY    8u  /* contact begin/end events for pairs involving this shape */
#define AGES_PHYS_SHAPE_COMPLEX  16u  /* only queries with AGES_PHYS_QUERY_COMPLEX see it; others only see non-complex shapes */
#define AGES_PHYS_SHAPE_NO_MASS  32u  /* excluded from the body's computed mass properties */
#define AGES_PHYS_SHAPE_SLOPE_OVERRIDE 64u  /* character queries: walkable_slope_cos overrides the walker's setting */
#define AGES_PHYS_SHAPE_NO_STEP_UP    128u  /* character queries: characters may not step up onto this shape */

/* One shape of a body. Arrays of these are versioned by the API minor version.
 * Geometry parameters are in shape-local space:
 *   SPHERE  centre at local.pos, `radius`.
 *   BOX     half extents `p0`, rounded by `margin` (kept inside the box).
 *   CAPSULE segment p0..p1 (shape-local points) and `radius`.
 *   CONVEX, MESH, HEIGHTFIELD: `geometry_id`; `margin` < 0 keeps the cooked margin.
 * local.scale scales the geometry: any non-zero per-axis scale for CONVEX, MESH and
 * HEIGHTFIELD (negative mirrors), uniform only for SPHERE and CAPSULE (the largest
 * absolute component is used), per-axis for BOX. */
typedef struct ages_phys_shape_desc {
    ages_transform local;            /* relative to the body */
    int32_t geom;                    /* AGES_PHYS_GEOM_* */
    uint32_t flags;                  /* AGES_PHYS_SHAPE_* */
    uint64_t geometry_id;            /* registered geometry, or 0 */
    ages_vec3 p0;                    /* L */
    float radius;                    /* L */
    ages_vec3 p1;                    /* L */
    float margin;                    /* L */
    uint64_t material_id;            /* registered material; 0 = library default material */
    const uint64_t* face_materials;  /* MESH/HEIGHTFIELD: material ids indexed by cooked face material index; copied */
    uint32_t face_material_count;
    float walkable_slope_cos;        /* with AGES_PHYS_SHAPE_SLOPE_OVERRIDE: cos of the steepest walkable slope */
    ages_phys_filter filter;
    uint64_t user;                   /* returned in hits and events */
} ages_phys_shape_desc;
AGES_ASSERT_SIZE(ages_phys_shape_desc, 152);

/* Body flags */
#define AGES_PHYS_BODY_CCD                  1u   /* swept (sub-step) continuous collision detection */
#define AGES_PHYS_BODY_MACD                 2u   /* motion-aware collision detection (5.9 speculative contacts) */
#define AGES_PHYS_BODY_NO_GRAVITY           4u
#define AGES_PHYS_BODY_START_ASLEEP         8u
#define AGES_PHYS_BODY_NEVER_SLEEP         16u
#define AGES_PHYS_BODY_GYROSCOPIC          32u   /* gyroscopic torque */
#define AGES_PHYS_BODY_INERTIA_CONDITIONING 64u  /* 5.9 inertia conditioning for thin bodies (default on in UE) */
#define AGES_PHYS_BODY_EXPLICIT_MASS      128u   /* use `mass` (inertia scaled from shapes unless EXPLICIT_INERTIA) */
#define AGES_PHYS_BODY_EXPLICIT_INERTIA   256u   /* use `inertia` and `inertia_rotation` */
#define AGES_PHYS_BODY_EXPLICIT_COM       512u   /* use `center_of_mass` */
#define AGES_PHYS_BODY_SMOOTH_EDGES      1024u   /* 5.9 smooth edge collisions against meshes */
#define AGES_PHYS_BODY_DISABLED          2048u   /* created disabled: no simulation, no queries */

typedef struct ages_phys_body_desc {
    uint32_t size; uint32_t version; /* AGES_PHYS_BODY_DESC_VERSION */
    int32_t type;                    /* AGES_PHYS_BODY_* */
    uint32_t flags;                  /* AGES_PHYS_BODY_* flags */
    ages_transform transform;        /* scale must be 1 (scale belongs to shapes) */
    ages_vec3 linear_velocity;       /* L/T */
    float mass;                      /* kg; EXPLICIT_MASS */
    ages_vec3 angular_velocity;      /* rad/T, world axes */
    float linear_damping;            /* 1/T (5.9 linear ether drag), added to the material's */
    ages_vec3 inertia;               /* M L^2, principal; EXPLICIT_INERTIA */
    float angular_damping;           /* 1/T */
    ages_quat inertia_rotation;      /* body-local principal frame; EXPLICIT_INERTIA */
    ages_vec3 center_of_mass;        /* L, body-local; EXPLICIT_COM */
    float max_linear_speed;          /* L/T; 0 = unlimited */
    float max_angular_speed;         /* rad/T; 0 = unlimited */
    float sleep_threshold_scale;     /* multiplies the material sleep thresholds; 0 = 1 */
    int32_t collision_group;         /* 0 = with all, -1 = with none, g = only with g and 0 */
    uint32_t shape_count;            /* 0..AGES_PHYS_MAX_SHAPES_PER_BODY */
    const ages_phys_shape_desc* shapes; /* copied */
    uint64_t user;                   /* returned in hits and events */
} ages_phys_body_desc;
#define AGES_PHYS_BODY_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_body_desc, 176);

/* Batched body changes, applied in array order before the next step.
 *   ADD_FORCE, ADD_TORQUE        v; persistent for the next step only. CMD_ACCELERATION: mass-independent.
 *   ADD_FORCE_AT                 v at world point p.
 *   ADD_IMPULSE, ADD_ANGULAR_IMPULSE   v; CMD_ACCELERATION: a velocity change.
 *   ADD_IMPULSE_AT               v at world point p.
 *   SET_LINEAR_VELOCITY, SET_ANGULAR_VELOCITY   v.
 *   SET_TRANSFORM                p, q: teleport (no velocity change, contacts reset).
 *   SET_KINEMATIC_TARGET         p, q: kinematic body reaches it at the end of the next step.
 *   WAKE, SLEEP, ENABLE, DISABLE
 *   SET_TYPE                     i = AGES_PHYS_BODY_*.
 *   SET_FLAGS                    i = new flag word for the AGES_PHYS_BODY_* bits in `mask`.
 *   SET_MASS                     f = kg (inertia rescaled), unless 0: back to computed mass.
 *   SET_DAMPING                  v.x linear, v.y angular (1/T).
 *   SET_MAX_SPEED                v.x linear (L/T), v.y angular (rad/T).
 *   SET_COLLISION_GROUP          i.
 *   SET_USER                     u.
 * Stale handles are skipped; the call returns the first error but applies the rest. */
#define AGES_PHYS_CMD_ADD_FORCE            1
#define AGES_PHYS_CMD_ADD_TORQUE           2
#define AGES_PHYS_CMD_ADD_FORCE_AT         3
#define AGES_PHYS_CMD_ADD_IMPULSE          4
#define AGES_PHYS_CMD_ADD_ANGULAR_IMPULSE  5
#define AGES_PHYS_CMD_ADD_IMPULSE_AT       6
#define AGES_PHYS_CMD_SET_LINEAR_VELOCITY  7
#define AGES_PHYS_CMD_SET_ANGULAR_VELOCITY 8
#define AGES_PHYS_CMD_SET_TRANSFORM        9
#define AGES_PHYS_CMD_SET_KINEMATIC_TARGET 10
#define AGES_PHYS_CMD_WAKE                 11
#define AGES_PHYS_CMD_SLEEP                12
#define AGES_PHYS_CMD_ENABLE               13
#define AGES_PHYS_CMD_DISABLE              14
#define AGES_PHYS_CMD_SET_TYPE             15
#define AGES_PHYS_CMD_SET_FLAGS            16
#define AGES_PHYS_CMD_SET_MASS             17
#define AGES_PHYS_CMD_SET_DAMPING          18
#define AGES_PHYS_CMD_SET_MAX_SPEED        19
#define AGES_PHYS_CMD_SET_COLLISION_GROUP  20
#define AGES_PHYS_CMD_SET_USER             21

#define AGES_PHYS_CMD_ACCELERATION 1u /* cmd flag: ignore mass (forces as accelerations, impulses as velocity changes) */
#define AGES_PHYS_CMD_NO_WAKE      2u /* cmd flag: do not wake a sleeping body */

typedef struct ages_phys_body_cmd {
    ages_phys_body body;
    int32_t kind;                    /* AGES_PHYS_CMD_* */
    uint32_t flags;                  /* AGES_PHYS_CMD_ACCELERATION | NO_WAKE */
    ages_vec3 v;
    float f;
    ages_vec3 p;
    int32_t i;
    ages_quat q;
    uint64_t u;
    uint32_t mask;
    uint32_t _pad0;
} ages_phys_body_cmd;
AGES_ASSERT_SIZE(ages_phys_body_cmd, 80);

/* Body state flags (readback) */
#define AGES_PHYS_STATE_SLEEPING  1u
#define AGES_PHYS_STATE_DISABLED  2u
#define AGES_PHYS_STATE_MOVED     4u /* transform changed in the last step */

/* Readback element; arrays of these are versioned by the API minor version. */
typedef struct ages_phys_body_state {
    ages_transform transform;        /* scale 1 */
    ages_vec3 linear_velocity;       /* L/T, centre of mass */
    uint32_t flags;                  /* AGES_PHYS_STATE_* */
    ages_vec3 angular_velocity;      /* rad/T */
    uint32_t island;                 /* island id this step, AGES_PHYS_INDEX_NONE when isolated or static */
} ages_phys_body_state;
AGES_ASSERT_SIZE(ages_phys_body_state, 80);

/* The caller sets size and version before body_info. */
typedef struct ages_phys_body_info {
    uint32_t size; uint32_t version; /* AGES_PHYS_BODY_INFO_VERSION */
    int32_t type;
    uint32_t flags;                  /* AGES_PHYS_BODY_* as last set */
    float mass;                      /* kg; 0 for static and kinematic */
    uint32_t shape_count;
    ages_vec3 inertia;               /* M L^2 */
    int32_t collision_group;
    ages_quat inertia_rotation;
    ages_vec3 center_of_mass;        /* body-local */
    uint32_t state;                  /* AGES_PHYS_STATE_* */
    ages_vec3 bounds_min;            /* world, L */
    float _pad0;
    ages_vec3 bounds_max;
    float _pad1;
    uint64_t user;
} ages_phys_body_info;
#define AGES_PHYS_BODY_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_body_info, 112);

/* ---- joints ------------------------------------------------------------------ *
 * 6-DOF joint, the 5.9 joint settings field for field. Frame axes are the joint
 * frame's own axes (data from the host, never world axes): linear X, Y, Z; angular
 * twist about X, swing1 about Z, swing2 about Y (5.9 order: twist, swing1, swing2).
 * body0 is the child, body1 the parent (null = the world; frame1 is then a world
 * transform). Units per field; "rad" fields are radians. */
#define AGES_PHYS_MOTION_FREE    0
#define AGES_PHYS_MOTION_LIMITED 1
#define AGES_PHYS_MOTION_LOCKED  2

#define AGES_PHYS_PLASTICITY_FREE   0
#define AGES_PHYS_PLASTICITY_SHRINK 1
#define AGES_PHYS_PLASTICITY_GROW   2

/* Joint flags */
#define AGES_PHYS_JOINT_COLLISION          (1u << 0)  /* the two bodies collide with each other */
#define AGES_PHYS_JOINT_PROJECTION         (1u << 1)
#define AGES_PHYS_JOINT_SHOCK_PROPAGATION  (1u << 2)
#define AGES_PHYS_JOINT_MASS_CONDITIONING  (1u << 3)
#define AGES_PHYS_JOINT_LINEAR_SOLVER      (1u << 4)
#define AGES_PHYS_JOINT_SOFT_LINEAR        (1u << 5)
#define AGES_PHYS_JOINT_SOFT_TWIST         (1u << 6)
#define AGES_PHYS_JOINT_SOFT_SWING         (1u << 7)
#define AGES_PHYS_JOINT_SOFT_LINEAR_ACCEL  (1u << 8)  /* soft linear limit force mode: acceleration (else force) */
#define AGES_PHYS_JOINT_SOFT_ANGULAR_ACCEL (1u << 9)
#define AGES_PHYS_JOINT_LIN_POS_DRIVE_X    (1u << 10)
#define AGES_PHYS_JOINT_LIN_POS_DRIVE_Y    (1u << 11)
#define AGES_PHYS_JOINT_LIN_POS_DRIVE_Z    (1u << 12)
#define AGES_PHYS_JOINT_LIN_VEL_DRIVE_X    (1u << 13)
#define AGES_PHYS_JOINT_LIN_VEL_DRIVE_Y    (1u << 14)
#define AGES_PHYS_JOINT_LIN_VEL_DRIVE_Z    (1u << 15)
#define AGES_PHYS_JOINT_LIN_DRIVE_ACCEL    (1u << 16) /* linear drive force mode: acceleration */
#define AGES_PHYS_JOINT_ANG_SLERP_POS      (1u << 17)
#define AGES_PHYS_JOINT_ANG_SLERP_VEL      (1u << 18)
#define AGES_PHYS_JOINT_ANG_TWIST_POS      (1u << 19)
#define AGES_PHYS_JOINT_ANG_TWIST_VEL      (1u << 20)
#define AGES_PHYS_JOINT_ANG_SWING_POS      (1u << 21)
#define AGES_PHYS_JOINT_ANG_SWING_VEL      (1u << 22)
#define AGES_PHYS_JOINT_ANG_DRIVE_ACCEL    (1u << 23) /* angular drive force mode: acceleration */
#define AGES_PHYS_JOINT_DISABLED           (1u << 24)

typedef struct ages_phys_joint_desc {
    uint32_t size; uint32_t version;     /* AGES_PHYS_JOINT_DESC_VERSION */
    ages_phys_body body0;                /* child; required, dynamic or kinematic */
    ages_phys_body body1;                /* parent; null = world */
    ages_transform frame0;               /* joint frame in body0 space (scale ignored) */
    ages_transform frame1;               /* joint frame in body1 space, or world */
    uint32_t flags;                      /* AGES_PHYS_JOINT_* */
    int32_t linear_motion[3];            /* AGES_PHYS_MOTION_*, frame X, Y, Z */
    int32_t angular_motion[3];           /* AGES_PHYS_MOTION_*, twist, swing1, swing2 */
    float linear_limit;                  /* L */
    ages_vec3 angular_limits;            /* rad: twist, swing1, swing2 */
    float stiffness;                     /* 0..1, solver stiffness; default 1 */
    float linear_projection;             /* 0..1 */
    float angular_projection;            /* 0..1 */
    float shock_propagation;             /* 0..1 */
    float teleport_distance;             /* L; <= 0 = off */
    float teleport_angle;                /* rad; <= 0 = off */
    float parent_inv_mass_scale;         /* 0..1; default 1 */
    float soft_linear_stiffness;         /* M/T^2 (force mode) or 1/T^2 (accel) */
    float soft_linear_damping;           /* M/T or 1/T */
    float soft_twist_stiffness;          /* M L^2/(T^2 rad) or 1/T^2 */
    float soft_twist_damping;
    float soft_swing_stiffness;
    float soft_swing_damping;
    float linear_restitution;            /* 0..1 */
    float twist_restitution;
    float swing_restitution;
    float linear_contact_distance;       /* L */
    float twist_contact_distance;        /* rad */
    float swing_contact_distance;        /* rad */
    ages_vec3 linear_drive_position;     /* L, in frame1 */
    ages_vec3 linear_drive_velocity;     /* L/T */
    ages_vec3 linear_drive_stiffness;    /* M/T^2 or 1/T^2 */
    ages_vec3 linear_drive_damping;      /* M/T or 1/T */
    ages_vec3 linear_drive_max_force;    /* M L/T^2; 0 = unlimited */
    float _pad0;
    ages_quat angular_drive_position;    /* target frame0 rotation relative to frame1 */
    ages_vec3 angular_drive_velocity;    /* rad/T */
    ages_vec3 angular_drive_stiffness;   /* twist, swing, slerp: M L^2/T^2 or 1/T^2 */
    ages_vec3 angular_drive_damping;
    ages_vec3 angular_drive_max_torque;  /* M L^2/T^2; 0 = unlimited */
    float linear_break_force;            /* M L/T^2; 0 = unbreakable */
    float angular_break_torque;          /* M L^2/T^2; 0 = unbreakable */
    float linear_violation_threshold;    /* L; 0 = off; JOINT_VIOLATION event */
    float angular_violation_threshold;   /* rad; 0 = off */
    float linear_plasticity_limit;       /* 5.9 meaning (fraction of the initial distance); 0 = off */
    int32_t linear_plasticity_type;      /* AGES_PHYS_PLASTICITY_* */
    float angular_plasticity_limit;      /* rad; 0 = off */
    float contact_transfer_scale;        /* 0..1: share of child contacts transferred to the parent */
    uint64_t user;
} ages_phys_joint_desc;
#define AGES_PHYS_JOINT_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_joint_desc, 408);

/* Batched drive targets (ragdoll and motor hot path); versioned by API minor. */
#define AGES_PHYS_TARGET_LINEAR_POSITION  1u
#define AGES_PHYS_TARGET_LINEAR_VELOCITY  2u
#define AGES_PHYS_TARGET_ANGULAR_POSITION 4u
#define AGES_PHYS_TARGET_ANGULAR_VELOCITY 8u
typedef struct ages_phys_joint_target {
    ages_phys_joint joint;
    uint32_t mask;                   /* AGES_PHYS_TARGET_*: which fields apply */
    uint32_t _pad0;
    ages_vec3 linear_position;
    float _pad1;
    ages_vec3 linear_velocity;
    float _pad2;
    ages_quat angular_position;
    ages_vec3 angular_velocity;
    float _pad3;
} ages_phys_joint_target;
AGES_ASSERT_SIZE(ages_phys_joint_target, 80);

#define AGES_PHYS_JOINT_STATE_BROKEN   1u
#define AGES_PHYS_JOINT_STATE_DISABLED 2u
#define AGES_PHYS_JOINT_STATE_SLEEPING 4u
typedef struct ages_phys_joint_state {
    ages_vec3 linear_impulse;        /* M L/T, last step, on body0, world axes */
    uint32_t flags;                  /* AGES_PHYS_JOINT_STATE_* */
    ages_vec3 angular_impulse;       /* M L^2/T */
    float _pad0;
} ages_phys_joint_state;
AGES_ASSERT_SIZE(ages_phys_joint_state, 32);

/* ---- world and step ------------------------------------------------------------- */

/* World flags */
#define AGES_PHYS_WORLD_EXPLICIT_GRAVITY 1u /* use desc.gravity; else -space.up * 9.81 m/s^2 in host units */
#define AGES_PHYS_WORLD_SERIAL           2u /* never fan out through host->parallel_for */
#define AGES_PHYS_WORLD_NO_SLEEP         4u
#define AGES_PHYS_WORLD_NO_CCD           8u /* ignore AGES_PHYS_BODY_CCD */

typedef struct ages_phys_world_desc {
    uint32_t size; uint32_t version; /* AGES_PHYS_WORLD_DESC_VERSION */
    ages_vec3 gravity;               /* L/T^2; with AGES_PHYS_WORLD_EXPLICIT_GRAVITY */
    uint32_t flags;                  /* AGES_PHYS_WORLD_* */
    uint32_t position_iterations;    /* 0 = default 8 */
    uint32_t velocity_iterations;    /* 0 = default 1 */
    uint32_t projection_iterations;  /* 0 = default 1 */
    float max_depenetration_speed;   /* L/T; 0 = unlimited (5.9 max push-out velocity) */
    float collision_cull_distance;   /* L; < 0 = library default (3 cm in host units) */
    float contact_event_threshold;   /* M L/T: CONTACT_BEGIN needs at least this normal impulse; 0 = any touch */
    uint32_t body_capacity;          /* hints, 0 = default */
    uint32_t joint_capacity;
    uint32_t event_capacity;         /* queued events kept between drains; oldest dropped beyond it, 0 = 65536 */
    uint32_t _pad0;
} ages_phys_world_desc;
#define AGES_PHYS_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_world_desc, 64);

typedef struct ages_phys_step_desc {
    uint32_t size; uint32_t version; /* AGES_PHYS_STEP_DESC_VERSION */
    float dt;                        /* T, > 0 */
    uint32_t substeps;               /* 1..AGES_PHYS_MAX_SUBSTEPS; dt is split evenly */
    uint32_t flags;                  /* reserved, 0 */
    uint32_t _pad0;
} ages_phys_step_desc;
#define AGES_PHYS_STEP_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_step_desc, 24);

/* Per-step statistics; the caller sets size and version. Times are ns of the last step. */
typedef struct ages_phys_stats {
    uint32_t size; uint32_t version; /* AGES_PHYS_STATS_VERSION */
    uint32_t bodies_static;
    uint32_t bodies_kinematic;
    uint32_t bodies_dynamic;
    uint32_t bodies_awake;
    uint32_t joints;
    uint32_t islands;
    uint32_t contact_pairs;          /* pairs with at least one manifold point */
    uint32_t contact_points;
    uint64_t time_total_ns;
    uint64_t time_broadphase_ns;
    uint64_t time_narrowphase_ns;
    uint64_t time_islands_ns;
    uint64_t time_solve_ns;
    uint64_t time_integrate_ns;
    uint32_t parallel_calls;         /* host->parallel_for calls made by the last step */
    uint32_t _pad0;
} ages_phys_stats;
#define AGES_PHYS_STATS_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_stats, 96);

/* ---- scene queries ------------------------------------------------------------- *
 * Shape filter for a query:
 *   MODE_CHANNEL: a shape blocks if its block_mask has `channel`, touches (overlap
 *     hit) if its overlap_mask has it; otherwise it is ignored.
 *   MODE_OBJECTS: a shape whose channel bit is in object_mask blocks; others ignored.
 * Shapes need AGES_PHYS_SHAPE_QUERY; probes only with QUERY_PROBES; COMPLEX shapes
 * only with QUERY_COMPLEX (and then non-complex shapes of the same body are skipped
 * if the body has complex ones). Hits are sorted by distance, then body id, then shape.
 * Result modes: default = the closest blocking hit; MULTI = every touching hit before
 * the closest blocking hit, then that hit (5.9 multi-trace); ANY = any blocking hit,
 * stops early. Overlap queries report every blocking and touching shape (no order
 * beyond body id, shape). */
#define AGES_PHYS_QUERY_RAY     1
#define AGES_PHYS_QUERY_SWEEP   2
#define AGES_PHYS_QUERY_OVERLAP 3

#define AGES_PHYS_QUERY_MODE_CHANNEL 0
#define AGES_PHYS_QUERY_MODE_OBJECTS 1

#define AGES_PHYS_QUERY_MULTI     1u
#define AGES_PHYS_QUERY_ANY       2u
#define AGES_PHYS_QUERY_PROBES    4u  /* include probe shapes */
#define AGES_PHYS_QUERY_COMPLEX   8u  /* use complex (mesh) shapes */
#define AGES_PHYS_QUERY_BACKFACES 16u /* rays hit back faces of meshes */
#define AGES_PHYS_QUERY_MTD       32u /* sweeps starting in overlap: report the depenetration normal and depth (negative distance) */
#define AGES_PHYS_QUERY_FACE_INDEX 64u /* fill hit.face for meshes and hulls */

/* One query; arrays of these are versioned by the API minor version. Sweep and
 * overlap use the geometry fields like ages_phys_shape_desc (SPHERE, BOX, CAPSULE,
 * CONVEX) posed at (origin, rotation). */
typedef struct ages_phys_query {
    int32_t kind;                    /* AGES_PHYS_QUERY_RAY/SWEEP/OVERLAP */
    uint32_t flags;                  /* AGES_PHYS_QUERY_* bits */
    ages_vec3 origin;                /* L, world */
    float length;                    /* L; ray and sweep */
    ages_vec3 dir;                   /* unit; ray and sweep */
    uint32_t max_hits;               /* per query, also bounded by the batch capacity */
    ages_quat rotation;              /* sweep and overlap geometry */
    int32_t geom;                    /* AGES_PHYS_GEOM_*; sweep and overlap */
    uint32_t filter_mode;            /* AGES_PHYS_QUERY_MODE_* */
    uint64_t geometry_id;            /* CONVEX */
    ages_vec3 p0;
    float radius;
    ages_vec3 p1;
    float margin;
    uint64_t object_mask;            /* MODE_OBJECTS */
    uint32_t channel;                /* MODE_CHANNEL */
    uint32_t ignore_mask_filter;     /* shapes whose mask_filter shares a bit are skipped */
    ages_phys_body ignore_body;      /* skipped; null = none */
} ages_phys_query;
AGES_ASSERT_SIZE(ages_phys_query, 128);

#define AGES_PHYS_HIT_BLOCKING        1u
#define AGES_PHYS_HIT_INITIAL_OVERLAP 2u
#define AGES_PHYS_HIT_PROBE           4u

typedef struct ages_phys_hit {
    ages_phys_body body;
    uint32_t shape;                  /* shape index in the body */
    uint32_t face;                   /* AGES_PHYS_INDEX_NONE unless QUERY_FACE_INDEX */
    ages_vec3 position;              /* L, world */
    float distance;                  /* L along dir; 0 (or -depth with MTD) for initial overlaps */
    ages_vec3 normal;                /* world, unit */
    uint32_t flags;                  /* AGES_PHYS_HIT_* */
    uint64_t shape_user;
} ages_phys_hit;
AGES_ASSERT_SIZE(ages_phys_hit, 56);

/* A batch of queries. Query i writes its hits at element i * per_query_capacity of
 * `hits` (ages_phys_hit) and its count at element i of `counts` (uint32_t). A query
 * with more hits than fit writes the capacity's worth (closest first) and sets bit
 * 31 of its count. queries.count bounds end; hits.count >= end * per_query_capacity;
 * counts.count >= end. The views are only read during the call. */
#define AGES_PHYS_COUNT_TRUNCATED 0x80000000u
typedef struct ages_phys_query_batch {
    ages_phys_world world;
    ages_cview queries;              /* ages_phys_query */
    ages_view hits;                  /* ages_phys_hit */
    ages_view counts;                /* uint32_t */
    uint32_t per_query_capacity;
    uint32_t _pad0;
} ages_phys_query_batch;
AGES_ASSERT_SIZE(ages_phys_query_batch, 88);

/* ---- events and contacts ------------------------------------------------------- */

#define AGES_PHYS_EVENT_CONTACT_BEGIN   1 /* a NOTIFY pair started touching (impulse >= world threshold) */
#define AGES_PHYS_EVENT_CONTACT_END     2
#define AGES_PHYS_EVENT_PROBE_BEGIN     3 /* a probe shape started overlapping a shape */
#define AGES_PHYS_EVENT_PROBE_END       4
#define AGES_PHYS_EVENT_JOINT_BROKEN    5
#define AGES_PHYS_EVENT_JOINT_VIOLATION 6 /* violation threshold exceeded (5.9 callback threshold) */
#define AGES_PHYS_EVENT_BODY_SLEEP      7
#define AGES_PHYS_EVENT_BODY_WAKE       8

/* Pair events order the bodies by id (body0 < body1). */
typedef struct ages_phys_event {
    int32_t kind;                    /* AGES_PHYS_EVENT_* */
    uint32_t shape0;
    ages_phys_body body0;
    ages_phys_body body1;            /* null for body and joint events */
    uint32_t shape1;
    uint32_t step;                   /* world step counter when it happened */
    ages_vec3 position;              /* L, world: deepest contact point at begin */
    float impulse;                   /* M L/T: total normal impulse of the step */
    ages_vec3 normal;                /* world, from body0 towards body1 */
    float _pad0;
    ages_phys_joint joint;           /* JOINT_* events */
} ages_phys_event;
AGES_ASSERT_SIZE(ages_phys_event, 72);

/* Current touching pairs (READ), one per shape pair. */
typedef struct ages_phys_contact {
    ages_phys_body body0;
    ages_phys_body body1;
    uint32_t shape0;
    uint32_t shape1;
    ages_vec3 position;              /* deepest point, world */
    float separation;                /* L; negative = penetration */
    ages_vec3 normal;                /* body0 -> body1 */
    float impulse;                   /* M L/T, normal, last step */
    uint32_t point_count;
    uint32_t _pad0;
} ages_phys_contact;
AGES_ASSERT_SIZE(ages_phys_contact, 64);

/* ---- debug snapshot ---------------------------------------------------------------- */

typedef struct ages_phys_debug_point {
    ages_vec3 position;              /* world */
    float separation;
    ages_vec3 normal;
    float impulse;
    ages_phys_body body0;
    ages_phys_body body1;
} ages_phys_debug_point;
AGES_ASSERT_SIZE(ages_phys_debug_point, 48);

typedef struct ages_phys_debug_body {
    ages_phys_body body;
    uint32_t island;
    uint32_t state;                  /* AGES_PHYS_STATE_* */
    ages_vec3 bounds_min;            /* world */
    uint32_t _pad0;
    ages_vec3 bounds_max;
    uint32_t _pad1;
} ages_phys_debug_body;
AGES_ASSERT_SIZE(ages_phys_debug_body, 48);

typedef struct ages_phys_debug_joint {
    ages_phys_joint joint;
    uint32_t state;                  /* AGES_PHYS_JOINT_STATE_* */
    uint32_t _pad0;
    ages_transform frame0;           /* world */
    ages_transform frame1;           /* world */
} ages_phys_debug_joint;
AGES_ASSERT_SIZE(ages_phys_debug_joint, 112);

/* Fills as many of each array as fit; the *_count fields receive the totals. */
typedef struct ages_phys_debug_request {
    uint32_t size; uint32_t version; /* AGES_PHYS_DEBUG_REQUEST_VERSION */
    ages_view points;                /* ages_phys_debug_point, or count 0 */
    ages_view bodies;                /* ages_phys_debug_body, or count 0 */
    ages_view joints;                /* ages_phys_debug_joint, or count 0 */
    uint64_t point_count;            /* out */
    uint64_t body_count;             /* out */
    uint64_t joint_count;            /* out */
} ages_phys_debug_request;
#define AGES_PHYS_DEBUG_REQUEST_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_debug_request, 104);

/* ---- function table ------------------------------------------------------------- */

/* ---- character query provider ------------------------------------------- *
 * A batch sweep/overlap entry for in-library character movement (the AGES `move`
 * system's query provider). The types below are layout-identical to ages_move.h's
 * ages_move_query, ages_move_hit, ages_move_query_result, ages_move_query_fn and
 * ages_move_query_provider (move API 1.0), so the host passes the provider from
 * char_query_provider straight to move's world_set_query_provider. The systems do
 * not include each other's headers; native/tests/headers/phys_move_compat_check.c
 * asserts every offset.
 *
 * Semantics (move DESIGN 5.3; positions and lengths in host units, the same
 * ages_space as phys):
 *   SWEEP_CAPSULE, SWEEP_BOX: every shape the swept shape overlaps at `start`
 *     (START_PENETRATING, time 0, normal and penetration_depth from the minimum
 *     translation), then the first blocking hit that did not start penetrating, at
 *     most AGES_PHYS_CHAR_MAX_HITS, sorted by time, then depth (deepest first), then
 *     body id and shape index. More than that sets RESULT_TRUNCATED.
 *   LINE: the closest blocking hit of the ray start -> end (at most one).
 *   OVERLAP: RESULT_OVERLAP_BLOCKED if a blocking shape overlaps the shape at
 *     `start`; no hits. The shape is tested as given (QF_INFLATE needs nothing).
 *   NAV_PROJECT: with AGES_PHYS_CQ_NAV_FROM_GEOMETRY, the closest blocking hit of a
 *     ray along -space.up through `start` within box_half's up extent: its point in
 *     hits[0].location and RESULT_NAV_FOUND. Otherwise not found.
 * The capsule axis is the rotated space.up and half_height includes the caps; box
 * half extents are along the rotated space.right, space.up and space.forward.
 * Blocking: the shape has AGES_PHYS_SHAPE_QUERY and its block mask has bit
 * `channel` (trace-channel rule, as AGES_PHYS_QUERY_MODE_CHANNEL); probes never
 * block. Hits fill `surface` from the material's surface_type (the face material
 * for meshes and height fields), NO_STEP_UP and SLOPE_OVERRIDE from the shape
 * flags, and `body` from the hit body's user value for kinematic and dynamic
 * bodies (0 for static bodies), with HIT_DYNAMIC_BODY when
 * AGES_PHYS_CQ_MOVING_BASES is set and that value is nonzero.
 *
 * Threading: the query function is RANGE-safe. Any number of threads may call it at
 * once; it allocates nothing, never calls the host and reads the world as of the
 * last phys step plus MAIN changes since. The host never runs it during a phys MAIN
 * call on the same context. The pointer lives in the phys image: detach it from
 * every consumer before swapping or unloading phys, and fetch it again after. */
#define AGES_PHYS_CHAR_MAX_HITS 4u

#define AGES_PHYS_CHAR_QUERY_SWEEP_CAPSULE 1
#define AGES_PHYS_CHAR_QUERY_SWEEP_BOX     2
#define AGES_PHYS_CHAR_QUERY_LINE          3
#define AGES_PHYS_CHAR_QUERY_OVERLAP       4
#define AGES_PHYS_CHAR_QUERY_NAV_PROJECT   5
#define AGES_PHYS_CHAR_QF_INFLATE 1u

typedef struct ages_phys_char_query {
    uint64_t character;              /* the consumer's character handle id (echo) */
    uint64_t user;                   /* the character's user value; see AGES_PHYS_CQ_IGNORE_SELF */
    uint32_t character_index;        /* echo */
    uint32_t slot;                   /* echo */
    int32_t kind;                    /* AGES_PHYS_CHAR_QUERY_* */
    uint32_t channel;                /* query channel 0..63 */
    ages_vec3 start;                 /* L, world */
    uint32_t flags;                  /* AGES_PHYS_CHAR_QF_* */
    ages_vec3 end;                   /* L, world */
    float radius;                    /* L, capsule */
    ages_quat rotation;
    float half_height;               /* L, capsule including the hemispheres */
    ages_vec3 box_half;              /* L, box; NAV_PROJECT search extent */
} ages_phys_char_query;
AGES_ASSERT_SIZE(ages_phys_char_query, 96);

#define AGES_PHYS_CHAR_HIT_BLOCKING          1u
#define AGES_PHYS_CHAR_HIT_START_PENETRATING 2u
#define AGES_PHYS_CHAR_HIT_NO_STEP_UP        4u
#define AGES_PHYS_CHAR_HIT_SLOPE_OVERRIDE    8u
#define AGES_PHYS_CHAR_HIT_DYNAMIC_BODY     16u

typedef struct ages_phys_char_hit {
    uint32_t flags;                  /* AGES_PHYS_CHAR_HIT_* */
    float time;                      /* [0, 1] along start -> end */
    float distance;                  /* L, time * |end - start| */
    ages_vec3 location;              /* L, shape centre at the hit */
    ages_vec3 normal;                /* separation normal of the swept shape */
    ages_vec3 impact_point;          /* L */
    ages_vec3 impact_normal;         /* surface normal at impact_point (face normal on meshes) */
    float penetration_depth;         /* L, START_PENETRATING only */
    float walkable_slope_cos;        /* SLOPE_OVERRIDE only */
    uint32_t surface;                /* material surface_type, 0 = none */
    uint64_t body;                   /* hit body's user value, 0 = static world */
} ages_phys_char_hit;
AGES_ASSERT_SIZE(ages_phys_char_hit, 80);

#define AGES_PHYS_CHAR_RESULT_OVERLAP_BLOCKED 1u
#define AGES_PHYS_CHAR_RESULT_NAV_FOUND       2u
#define AGES_PHYS_CHAR_RESULT_TRUNCATED       4u

typedef struct ages_phys_char_query_result {
    uint32_t hit_count;              /* 0..AGES_PHYS_CHAR_MAX_HITS */
    uint32_t flags;                  /* AGES_PHYS_CHAR_RESULT_* */
    ages_phys_char_hit hits[4];
} ages_phys_char_query_result;
AGES_ASSERT_SIZE(ages_phys_char_query_result, 328);

/* RANGE-safe: answers queries[i] into out_results[i]. Returns AGES_ERR_INVALID_HANDLE
 * once the provider was released or its world destroyed (results zeroed). */
typedef ages_result (AGES_CALL *ages_phys_char_query_fn)(void* user, const ages_phys_char_query* queries, uint32_t count,
                                                         ages_phys_char_query_result* out_results);
typedef struct ages_phys_char_provider {
    void* user;
    ages_phys_char_query_fn query;   /* null when released */
} ages_phys_char_provider;
AGES_ASSERT_SIZE(ages_phys_char_provider, 16);

/* Provider config flags. */
#define AGES_PHYS_CQ_IGNORE_SELF       1u  /* skip bodies whose user value equals query.user (the character's own body) */
#define AGES_PHYS_CQ_MOVING_BASES      2u  /* report kinematic/dynamic bodies with nonzero user as HIT_DYNAMIC_BODY */
#define AGES_PHYS_CQ_COMPLEX           4u  /* see AGES_PHYS_SHAPE_COMPLEX shapes instead of simple ones */
#define AGES_PHYS_CQ_NAV_FROM_GEOMETRY 8u  /* answer NAV_PROJECT by projecting onto blocking geometry */

typedef struct ages_phys_char_query_config {
    uint32_t size; uint32_t version; /* AGES_PHYS_CHAR_QUERY_CONFIG_VERSION */
    ages_phys_world world;
    uint32_t flags;                  /* AGES_PHYS_CQ_* */
    uint32_t _pad0;
} ages_phys_char_query_config;
#define AGES_PHYS_CHAR_QUERY_CONFIG_VERSION 1u
AGES_ASSERT_SIZE(ages_phys_char_query_config, 24);

typedef struct ages_phys_api {
    uint32_t size; uint32_t version; /* sizeof(ages_phys_api), AGES_PHYS_API_MINOR */

    /* ANY: cook geometry into a blob (written through `out`). Deterministic: the same
     * input gives the same bytes. Uses host->parallel_for when present. */
    ages_result (AGES_CALL *convex_cook)(ages_plugin_ctx* ctx, const ages_phys_convex_cook_desc* desc, const ages_writer* out);
    ages_result (AGES_CALL *mesh_cook)(ages_plugin_ctx* ctx, const ages_phys_mesh_cook_desc* desc, const ages_writer* out);
    ages_result (AGES_CALL *heightfield_cook)(ages_plugin_ctx* ctx, const ages_phys_heightfield_cook_desc* desc, const ages_writer* out);

    /* MAIN: geometry and materials belong to the context, not to a world, and are
     * not in the state blob: the host re-registers them with the same ids into a new
     * image before state_load (hot-swap step 4). The blob is untrusted and fully
     * validated (AGES_ERR_CORRUPT_DATA, AGES_ERR_VERSION for an old cook version).
     * Registering an existing id fails with AGES_ERR_STATE. */
    ages_result (AGES_CALL *geometry_register)(ages_plugin_ctx* ctx, uint64_t geometry_id, const void* blob, uint64_t blob_size, uint32_t flags);
    /* MAIN: AGES_ERR_STATE while any shape uses it. */
    ages_result (AGES_CALL *geometry_unregister)(ages_plugin_ctx* ctx, uint64_t geometry_id);
    /* READ */
    ages_result (AGES_CALL *geometry_info)(ages_plugin_ctx* ctx, uint64_t geometry_id, ages_phys_geometry_info* out_info);
    /* READ: triangles of a hull, mesh or height field (debug drawing, previews), in
     * shape-local space at scale 1. points: ages_vec3; indices: uint32_t (3 per
     * triangle). AGES_ERR_BUFFER_TOO_SMALL sets both counts to the required sizes. */
    ages_result (AGES_CALL *geometry_triangles)(ages_plugin_ctx* ctx, uint64_t geometry_id, const ages_view* points, const ages_view* indices,
                                                uint32_t* out_point_count, uint32_t* out_index_count);
    /* MAIN: create or replace. Replacing updates every shape that uses it at the next step. */
    ages_result (AGES_CALL *material_set)(ages_plugin_ctx* ctx, uint64_t material_id, const ages_phys_material* material);
    /* MAIN: shapes still using it fall back to the default material. */
    ages_result (AGES_CALL *material_remove)(ages_plugin_ctx* ctx, uint64_t material_id);

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_phys_world_desc* desc, ages_phys_world* out_world);
    /* MAIN: destroys every body and joint in it. */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_phys_world world);
    /* MAIN: gravity, iterations, thresholds; capacity hints are ignored. */
    ages_result (AGES_CALL *world_set_desc)(ages_plugin_ctx* ctx, ages_phys_world world, const ages_phys_world_desc* desc);
    /* MAIN: floating origin. Subtracts `offset` (L) from every position in the world. */
    ages_result (AGES_CALL *world_shift_origin)(ages_plugin_ctx* ctx, ages_phys_world world, const ages_vec3* offset);
    /* MAIN: advance by desc->dt in desc->substeps equal substeps: commands and
     * kinematic targets, integrate, broadphase, narrowphase, CCD, islands, solve,
     * sleep, events. Fans out through host->parallel_for unless the world is SERIAL
     * or the host lacks AGES_HOST_FLAG_FRAME_PARALLEL. Results do not depend on the
     * fan-out or the worker count. */
    ages_result (AGES_CALL *world_step)(ages_plugin_ctx* ctx, ages_phys_world world, const ages_phys_step_desc* desc);
    /* READ */
    ages_result (AGES_CALL *world_stats)(ages_plugin_ctx* ctx, ages_phys_world world, ages_phys_stats* out_stats);

    /* MAIN: all or nothing; out_bodies[i] for descs[i]. */
    ages_result (AGES_CALL *bodies_create)(ages_plugin_ctx* ctx, ages_phys_world world, const ages_phys_body_desc* descs, uint32_t count,
                                           ages_phys_body* out_bodies);
    /* MAIN: destroys joints attached to them (JOINT_BROKEN is not sent). Stale handles are skipped. */
    ages_result (AGES_CALL *bodies_destroy)(ages_plugin_ctx* ctx, ages_phys_world world, const ages_phys_body* bodies, uint32_t count);
    /* MAIN: replace the body's shapes (mass properties recomputed unless explicit). */
    ages_result (AGES_CALL *body_set_shapes)(ages_plugin_ctx* ctx, ages_phys_world world, ages_phys_body body,
                                             const ages_phys_shape_desc* shapes, uint32_t count);
    /* MAIN: change one shape's flags and filter without rebuilding the body. */
    ages_result (AGES_CALL *body_set_shape_filter)(ages_plugin_ctx* ctx, ages_phys_world world, ages_phys_body body, uint32_t shape,
                                                   uint32_t flags, const ages_phys_filter* filter);
    /* MAIN: see ages_phys_body_cmd. */
    ages_result (AGES_CALL *bodies_apply)(ages_plugin_ctx* ctx, ages_phys_world world, const ages_phys_body_cmd* cmds, uint32_t count);
    /* MAIN: pairs[2*i], pairs[2*i+1]; ignore != 0 stops them colliding, 0 restores. */
    ages_result (AGES_CALL *collision_ignore)(ages_plugin_ctx* ctx, ages_phys_world world, const ages_phys_body* pairs, uint32_t pair_count,
                                              uint32_t ignore);
    /* READ: states[i] for bodies[i]; a stale handle gets flags = AGES_PHYS_STATE_DISABLED and
     * an identity transform, and the call returns AGES_ERR_INVALID_HANDLE after filling the rest. */
    ages_result (AGES_CALL *bodies_get_state)(ages_plugin_ctx* ctx, ages_phys_world world, const ages_phys_body* bodies, uint32_t count,
                                              ages_phys_body_state* out_states);
    /* READ: every body whose transform changed in the last step, in id order.
     * AGES_ERR_BUFFER_TOO_SMALL: *out_count = required. */
    ages_result (AGES_CALL *world_get_moved)(ages_plugin_ctx* ctx, ages_phys_world world, ages_phys_body* out_bodies,
                                             ages_transform* out_transforms, uint32_t capacity, uint32_t* out_count);
    /* READ */
    ages_result (AGES_CALL *body_info)(ages_plugin_ctx* ctx, ages_phys_world world, ages_phys_body body, ages_phys_body_info* out_info);

    /* MAIN */
    ages_result (AGES_CALL *joint_create)(ages_plugin_ctx* ctx, ages_phys_world world, const ages_phys_joint_desc* desc, ages_phys_joint* out_joint);
    /* MAIN */
    ages_result (AGES_CALL *joint_destroy)(ages_plugin_ctx* ctx, ages_phys_world world, ages_phys_joint joint);
    /* MAIN: replace all settings (bodies must not change; recreate for that). */
    ages_result (AGES_CALL *joint_set)(ages_plugin_ctx* ctx, ages_phys_world world, ages_phys_joint joint, const ages_phys_joint_desc* desc);
    /* MAIN: batched drive targets. Stale handles are skipped; returns the first error. */
    ages_result (AGES_CALL *joints_set_targets)(ages_plugin_ctx* ctx, ages_phys_world world, const ages_phys_joint_target* targets, uint32_t count);
    /* READ */
    ages_result (AGES_CALL *joints_get_state)(ages_plugin_ctx* ctx, ages_phys_world world, const ages_phys_joint* joints, uint32_t count,
                                              ages_phys_joint_state* out_states);

    /* RANGE: runs queries [begin, end) of the batch (see ages_phys_query_batch).
     * Also fine on the main thread with begin 0, end count. Sees the world as of the
     * end of the last step plus any MAIN changes since. */
    ages_result (AGES_CALL *query_range)(ages_plugin_ctx* ctx, const ages_phys_query_batch* batch, uint32_t begin, uint32_t end);

    /* MAIN: moves up to `capacity` queued events, oldest first; *out_remaining gets
     * what is left in the queue. */
    ages_result (AGES_CALL *events_drain)(ages_plugin_ctx* ctx, ages_phys_world world, ages_phys_event* out_events, uint32_t capacity,
                                          uint32_t* out_count, uint32_t* out_remaining);
    /* READ: current touching pairs, ordered by (body0, body1, shape0, shape1).
     * AGES_ERR_BUFFER_TOO_SMALL: *out_count = required. */
    ages_result (AGES_CALL *contacts_get)(ages_plugin_ctx* ctx, ages_phys_world world, ages_phys_contact* out_contacts, uint32_t capacity,
                                          uint32_t* out_count);
    /* READ: debug data of the last step (AGES_CAP_DEBUG_SNAPSHOT). */
    ages_result (AGES_CALL *debug_snapshot)(ages_plugin_ctx* ctx, ages_phys_world world, ages_phys_debug_request* request);

    /* MAIN: the world's character query provider (one per world; calling again changes
     * its config and keeps `user`). config null releases it (*out zeroed). world_destroy
     * and unloading release it too: detach it from consumers first. Not hot-swap state:
     * after a phys swap the host fetches it again and re-attaches. */
    ages_result (AGES_CALL *char_query_provider)(ages_plugin_ctx* ctx, ages_phys_world world, const ages_phys_char_query_config* config,
                                                 ages_phys_char_provider* out);
} ages_phys_api;

AGES_END_C

#endif /* AGES_PHYS_H */
