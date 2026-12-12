/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_geom.h - geometry processing: an editable triangle mesh with attribute
 * layers, spatial queries, and mesh operations (booleans, plane cuts, hole
 * filling, convex hulls, simplification, remeshing, normals, tangents, UV
 * unwrapping and packing, voxel operations). Public C API of the "geom" system
 * library. Design: docs/systems/geom/DESIGN.md.
 *
 * This header is our own code. The library behind it contains code derived from
 * Unreal Engine 5.9 under the Unreal Engine EULA (native/systems/geom/epic/).
 *
 * Engine-neutral. Geometry has no up direction; only primitives read ages_space
 * (their "up" axis). Distances are host units. Angles in options are DEGREES
 * (named *_deg), as in the tools that set them.
 *
 * ---- Conventions ----------------------------------------------------------
 * Triangle facing: the host declares it with config_set (default
 *   AGES_GEOM_FACING_AB_AC: triangle (a, b, c) faces along cross(b - a, c - a),
 *   which is what most hosts use). Closed meshes must face
 *   outward; winding numbers are +1 inside. The library converts at the API
 *   boundary, so every index, barycentric and normal the host sees is in its own
 *   convention.
 * UV origin: declared with config_set. It only matters for UVs the library
 *   creates (primitives, projections). Host UVs are never flipped.
 * Handedness is not declared. Charts the library generates (unwrap) read
 *   unmirrored on a left-handed host and mirrored on a right-handed one; a
 *   right-handed host that cares negates u afterwards.
 * Tangents cross the API as float[4]: xyz = tangent, w = +1 or -1 with
 *   bitangent = cross(normal, tangent.xyz) * w.
 * Element ids (vertex, triangle, edge) are int32 and may have gaps after edits;
 *   -1 is "none". mesh_compact removes the gaps.
 * Precision: positions are double inside the library and float at the API.
 *
 * ---- Threading (docs/ARCHITECTURE.md section 4, plus OBJECT) ---------------
 *   MAIN   never concurrent with any other call into this system.
 *   READ   reads the meshes/spatials it names; concurrent with READ, RANGE and
 *          OBJECT calls that do not write those objects.
 *   OBJECT reads its input objects and writes its output objects (named in the
 *          options struct). Concurrent with READ, RANGE and other OBJECT calls as
 *          long as no object written by one call is read or written by another.
 *          Long operations are OBJECT calls so a host can run them on a worker
 *          thread. They fan out through host->parallel_for only while a call
 *          with AGES_GEOM_EXEC_PARALLEL is in flight; the host's parallel_for
 *          must run serially when called inside a host job or a parallel_for
 *          body, so the host decides where fan-out is safe (DESIGN 6.2).
 *   RANGE  job-safe over a disjoint index range of a query batch.
 * Results never depend on worker count, PARALLEL or timing (bit-identical).
 *
 * ---- Failure ----------------------------------------------------------------
 * Operations are transactional: on any failure or cancel the output objects are
 * unchanged (an operation whose output is its input works on a copy). Inputs are
 * never modified unless they are also the output. A mesh is never left invalid.
 * Codes -100..-199 are this system's own (proposed to ARCHITECTURE as the
 * system-specific range); positive codes are informational successes.
 *
 * ---- Options structs ---------------------------------------------------------
 * Every options struct starts with size and version. A zero-filled struct (with
 * size, version and the handles set) gives the defaults listed in the comments,
 * which are Unreal Engine 5.9's defaults unless a comment says otherwise. Flags
 * that turn a default-on behaviour off are named NO_*.
 */
#ifndef AGES_GEOM_H
#define AGES_GEOM_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_GEOM_API_MAJOR 1u
#define AGES_GEOM_API_MINOR 0u
#define AGES_GEOM_STATE_SCHEMA 1u

/* Limits (also answered by desc->query under the lower-case names). */
#define AGES_GEOM_MAX_UV_LAYERS 8u
#define AGES_GEOM_MAX_VERTICES 268435456u      /* per mesh (2^28) */
#define AGES_GEOM_MAX_TRIANGLES 268435456u     /* per mesh */
#define AGES_GEOM_MAX_MESHES 1048576u
#define AGES_GEOM_MAX_GRID_CELLS 1073741824u   /* nx * ny * nz for grids and voxel operations */

#define AGES_GEOM_INVALID_ID -1

/* System-specific results. */
#define AGES_GEOM_ERR_CANCELLED -100 /* exec->cancel was set; outputs unchanged */
#define AGES_GEOM_ERR_FAILED    -101 /* the algorithm found no valid result for this input; outputs unchanged */
#define AGES_GEOM_ERR_TOO_LARGE -102 /* a limit above would be exceeded */
#define AGES_GEOM_PARTIAL        1   /* succeeded with warnings: see the report */

AGES_DEFINE_HANDLE(ages_geom_mesh);
AGES_DEFINE_HANDLE(ages_geom_spatial);

/* ---- configuration ---------------------------------------------------------- */
#define AGES_GEOM_FACING_AB_AC 0         /* faces along cross(b - a, c - a) (default) */
#define AGES_GEOM_FACING_AC_AB 1         /* faces along cross(c - a, b - a) */
#define AGES_GEOM_UV_ORIGIN_BOTTOM_LEFT 0 /* v grows upward in the image (default; the OpenGL layout) */
#define AGES_GEOM_UV_ORIGIN_TOP_LEFT 1    /* v grows downward (Direct3D-style, Godot) */

typedef struct ages_geom_config {
    uint32_t size; uint32_t version; /* AGES_GEOM_CONFIG_VERSION */
    int32_t facing;                  /* AGES_GEOM_FACING_* */
    int32_t uv_origin;               /* AGES_GEOM_UV_ORIGIN_* */
    uint32_t flags;                  /* 0 */
    uint32_t _pad0;
} ages_geom_config;
#define AGES_GEOM_CONFIG_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_config, 24);

/* ---- execution control ------------------------------------------------------ */
#define AGES_GEOM_EXEC_PARALLEL 1u /* enable fan-out through host->parallel_for while this call runs (for
                                      editor tools on the main thread; inside a job the host runs serially) */

/* Warning bits (ages_geom_report.warnings). */
#define AGES_GEOM_WARN_OPEN_RESULT       1u   /* result has boundary edges the operation created (failed weld) */
#define AGES_GEOM_WARN_INPUT_NOT_CLOSED  2u   /* an input that should be closed is open; inside tests are approximate */
#define AGES_GEOM_WARN_NONMANIFOLD_SPLIT 4u   /* import duplicated vertices to keep the mesh edge-manifold */
#define AGES_GEOM_WARN_DEGENERATE_SKIPPED 8u  /* import dropped degenerate triangles */
#define AGES_GEOM_WARN_TARGET_NOT_REACHED 16u /* simplify/remesh stopped before the target */
#define AGES_GEOM_WARN_HOLES_NOT_FILLED  32u  /* some holes or cut loops could not be filled */
#define AGES_GEOM_WARN_CLAMPED           64u  /* a resolution was clamped to a limit */

/* Written by an operation before it returns, also on failure. counts[] and
 * values[] are operation-specific (listed at each operation); unused ones are 0. */
typedef struct ages_geom_report {
    uint32_t size; uint32_t version; /* set by the caller: AGES_GEOM_REPORT_VERSION */
    uint32_t warnings;               /* AGES_GEOM_WARN_* */
    uint32_t _pad0;
    int64_t counts[4];
    double values[2];
} ages_geom_report;
#define AGES_GEOM_REPORT_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_report, 64);

/* Optional for every OBJECT call (null = no cancel, no progress, no report, serial). */
typedef struct ages_geom_exec {
    uint32_t size; uint32_t version; /* AGES_GEOM_EXEC_VERSION */
    uint32_t flags;                  /* AGES_GEOM_EXEC_* */
    uint32_t _pad0;
    const int32_t* cancel;           /* optional: the host stores nonzero (any thread) to stop; read with relaxed atomics */
    float* progress;                 /* optional: the library stores a monotonic value in [0, 1] with relaxed atomics */
    ages_geom_report* report;        /* optional */
} ages_geom_exec;
#define AGES_GEOM_EXEC_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_exec, 40);

/* ---- mesh import -------------------------------------------------------------- */
#define AGES_GEOM_INDEX_U32 0
#define AGES_GEOM_INDEX_U16 1

#define AGES_GEOM_IMPORT_NO_WELD 1u          /* keep every input vertex separate (default: input vertices with
                                                bit-identical positions become one mesh vertex, and their differing
                                                attributes become seams) */
#define AGES_GEOM_IMPORT_WELD_TOLERANCE 2u   /* weld positions within weld_tolerance instead of bit-identical */
#define AGES_GEOM_IMPORT_SKIP_DEGENERATE 4u  /* drop triangles that repeat a vertex after welding (default: fail
                                                with AGES_ERR_INVALID_ARG) */

/* Input arrays, one entry per input vertex unless noted. A view with null data is
 * absent. Every array is float32 (the binding converts other formats). Import
 * never fails on a non-manifold edge: it duplicates the vertices of the
 * offending triangle and reports AGES_GEOM_WARN_NONMANIFOLD_SPLIT. */
typedef struct ages_geom_mesh_desc {
    uint32_t size; uint32_t version; /* AGES_GEOM_MESH_DESC_VERSION */
    uint32_t flags;                  /* AGES_GEOM_IMPORT_* */
    int32_t index_format;            /* AGES_GEOM_INDEX_* */
    ages_cview positions;            /* ages_vec3 (required) */
    ages_cview indices;              /* 3 per triangle, uint32 or uint16 (count = 3 * triangles) */
    ages_cview normals;              /* ages_vec3 */
    ages_cview tangents;             /* float[4] (see Conventions) */
    ages_cview colors;               /* float[4] linear RGBA */
    ages_cview uvs[AGES_GEOM_MAX_UV_LAYERS]; /* float[2]; layers [0, uv_layer_count) */
    ages_cview material_ids;         /* int32 per triangle */
    ages_cview groups;               /* int32 per triangle (polygroups) */
    uint32_t uv_layer_count;
    float weld_tolerance;            /* host units, with AGES_GEOM_IMPORT_WELD_TOLERANCE */
} ages_geom_mesh_desc;
#define AGES_GEOM_MESH_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_mesh_desc, 384);

/* ---- primitives ------------------------------------------------------------------
 * Built around the origin on the host's axes: "right", "up" and "forward" are
 * ages_space's. Generated UVs follow config uv_origin. */
#define AGES_GEOM_PRIM_BOX      1 /* extents = full size (right, up, forward); steps = subdivisions per axis */
#define AGES_GEOM_PRIM_SPHERE   2 /* extents.x = radius; steps = (latitude, longitude) */
#define AGES_GEOM_PRIM_CAPSULE  3 /* extents.x = radius, extents.y = cylinder length along up; steps = (cap, circle, length) */
#define AGES_GEOM_PRIM_CYLINDER 4 /* extents.x = radius, extents.y = height along up; steps = (circle, height) */
#define AGES_GEOM_PRIM_PLANE    5 /* extents.x = size along right, extents.z = along forward; faces up; steps = (right, forward) */
#define AGES_GEOM_PRIM_DISC     6 /* extents.x = radius; faces up; steps = (angular, radial) */
#define AGES_GEOM_PRIM_BOX_SPHERE 7 /* subdivided box projected to a sphere; extents.x = radius; steps.x = per-edge */

#define AGES_GEOM_PRIM_NO_UVS 1u      /* no UV layer (default: layer 0) */
#define AGES_GEOM_PRIM_NO_NORMALS 2u  /* no normal layer (default: smooth or per-face as the shape needs) */
#define AGES_GEOM_PRIM_FACE_GROUPS 4u /* one polygroup per face/part (default: one group) */

typedef struct ages_geom_primitive_desc {
    uint32_t size; uint32_t version; /* AGES_GEOM_PRIMITIVE_DESC_VERSION */
    int32_t kind;                    /* AGES_GEOM_PRIM_* */
    uint32_t flags;                  /* AGES_GEOM_PRIM_* flags */
    ages_vec3 extents;               /* see kind */
    uint32_t steps[3];               /* 0 = the shape's default */
    int32_t material_id;             /* for every triangle */
    uint32_t _pad0;
} ages_geom_primitive_desc;
#define AGES_GEOM_PRIMITIVE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_primitive_desc, 48);

/* ---- mesh export ---------------------------------------------------------------
 * Export splits mesh vertices at attribute seams: one exported vertex per unique
 * combination of mesh vertex and the elements of every exported layer. Exported
 * vertices come in ascending (mesh vertex, element) order; triangles in ascending
 * id order, or grouped by ascending material id with BY_MATERIAL. Exporting a
 * layer the mesh lacks fails with AGES_ERR_STATE (see mesh_info.attributes). */
#define AGES_GEOM_EXPORT_NORMALS 1u
#define AGES_GEOM_EXPORT_TANGENTS 2u
#define AGES_GEOM_EXPORT_COLORS 4u
#define AGES_GEOM_EXPORT_BY_MATERIAL 8u /* one submesh per material id */
#define AGES_GEOM_EXPORT_SOURCE_IDS 16u /* fill source_vertex and source_triangle */

typedef struct ages_geom_export_desc {
    uint32_t size; uint32_t version; /* AGES_GEOM_EXPORT_DESC_VERSION */
    uint32_t flags;                  /* AGES_GEOM_EXPORT_* */
    uint32_t uv_layer_count;         /* layers [0, n) are exported; n <= the mesh's layer count */
} ages_geom_export_desc;
#define AGES_GEOM_EXPORT_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_export_desc, 16);

typedef struct ages_geom_export_counts {
    uint32_t size; uint32_t version; /* set by the caller: AGES_GEOM_EXPORT_COUNTS_VERSION */
    uint64_t vertex_count;
    uint64_t index_count;            /* 3 * triangles */
    uint32_t submesh_count;
    uint32_t _pad0;
} ages_geom_export_counts;
#define AGES_GEOM_EXPORT_COUNTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_export_counts, 32);

typedef struct ages_geom_submesh {
    int32_t material_id;             /* 0 without BY_MATERIAL or without material ids */
    uint32_t first_index;
    uint32_t index_count;
    uint32_t _pad0;
} ages_geom_submesh;
AGES_ASSERT_SIZE(ages_geom_submesh, 16);

/* Output views, caller-owned, sized from mesh_export_counts. Views for layers that
 * are not exported are ignored. */
typedef struct ages_geom_mesh_out {
    uint32_t size; uint32_t version; /* AGES_GEOM_MESH_OUT_VERSION */
    ages_view positions;             /* ages_vec3 [vertex_count] */
    ages_view normals;               /* ages_vec3 */
    ages_view tangents;              /* float[4] */
    ages_view colors;                /* float[4] */
    ages_view uvs[AGES_GEOM_MAX_UV_LAYERS]; /* float[2] */
    ages_view indices;               /* uint32 [index_count] */
    ages_view submeshes;             /* ages_geom_submesh [submesh_count] */
    ages_view source_vertex;         /* int32 mesh vertex id per exported vertex (SOURCE_IDS) */
    ages_view source_triangle;       /* int32 mesh triangle id per exported triangle (SOURCE_IDS) */
} ages_geom_mesh_out;
#define AGES_GEOM_MESH_OUT_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_mesh_out, 392);

/* ---- mesh information -------------------------------------------------------------- */
#define AGES_GEOM_ATTR_NORMALS 1u
#define AGES_GEOM_ATTR_TANGENTS 2u
#define AGES_GEOM_ATTR_COLORS 4u
#define AGES_GEOM_ATTR_MATERIAL_IDS 8u
#define AGES_GEOM_ATTR_GROUPS 16u

typedef struct ages_geom_mesh_info {
    uint32_t size; uint32_t version; /* set by the caller: AGES_GEOM_MESH_INFO_VERSION */
    uint64_t user;                   /* as given to mesh_create */
    uint64_t change_stamp;           /* changes whenever the mesh changes; part of the saved state */
    int32_t vertex_count;
    int32_t triangle_count;
    int32_t edge_count;
    int32_t max_vertex_id;           /* ids are < these */
    int32_t max_triangle_id;
    int32_t max_edge_id;
    uint32_t uv_layer_count;
    uint32_t attributes;             /* AGES_GEOM_ATTR_* */
    int32_t boundary_edge_count;
    uint32_t _pad0;
    ages_vec3 bounds_min;            /* both 0 for an empty mesh */
    ages_vec3 bounds_max;
} ages_geom_mesh_info;
#define AGES_GEOM_MESH_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_mesh_info, 88);

#define AGES_GEOM_CHECK_SELF_INTERSECTIONS 1u /* also test triangle pairs (builds a temporary tree) */

#define AGES_GEOM_PROBLEM_OPEN 1u              /* has boundary edges */
#define AGES_GEOM_PROBLEM_BOWTIES 2u           /* vertices shared by unconnected triangle fans */
#define AGES_GEOM_PROBLEM_DEGENERATE 4u        /* zero-area triangles */
#define AGES_GEOM_PROBLEM_SELF_INTERSECTING 8u /* only with AGES_GEOM_CHECK_SELF_INTERSECTIONS */
#define AGES_GEOM_PROBLEM_INVALID 16u          /* internal consistency check failed (a library bug; logged) */

typedef struct ages_geom_mesh_check {
    uint32_t size; uint32_t version; /* set by the caller: AGES_GEOM_MESH_CHECK_VERSION */
    uint32_t problems;               /* AGES_GEOM_PROBLEM_* */
    int32_t boundary_loops;
    int32_t components;              /* edge-connected */
    int32_t bowtie_vertices;
    int32_t degenerate_triangles;
    uint32_t _pad0;
    double area;
    double volume;                   /* signed; positive for an outward-facing closed mesh */
} ages_geom_mesh_check;
#define AGES_GEOM_MESH_CHECK_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_mesh_check, 48);

/* For mesh_list (handle id and user value of each live mesh, in id order). */
typedef struct ages_geom_mesh_entry {
    ages_geom_mesh mesh;
    uint64_t user;
} ages_geom_mesh_entry;
AGES_ASSERT_SIZE(ages_geom_mesh_entry, 16);

/* mesh_fill_triangles keys */
#define AGES_GEOM_KEY_MATERIAL 0
#define AGES_GEOM_KEY_GROUP 1

/* ---- spatial queries ------------------------------------------------------------- */
#define AGES_GEOM_SPATIAL_WINDING 1u /* also build the fast winding-number tree (WINDING queries) */

#define AGES_GEOM_QUERY_RAY_NEAREST 1   /* input ages_geom_ray, output ages_geom_ray_hit */
#define AGES_GEOM_QUERY_RAY_ANY 2       /* same, any hit within max_distance (cheaper; for occlusion) */
#define AGES_GEOM_QUERY_CLOSEST_POINT 3 /* input ages_geom_point_query, output ages_geom_closest */
#define AGES_GEOM_QUERY_WINDING 4       /* input ages_vec3, output float winding number (> 0.5 = inside) */

typedef struct ages_geom_ray {
    ages_vec3 origin;
    float max_distance;              /* <= 0 = unlimited */
    ages_vec3 direction;             /* unit length */
    float _pad0;
} ages_geom_ray;
AGES_ASSERT_SIZE(ages_geom_ray, 32);

/* triangle = -1 for no hit. Barycentrics are for the host's vertex order (a, b, c):
 * weight of a = 1 - bary_b - bary_c. normal = the triangle's facing direction. */
typedef struct ages_geom_ray_hit {
    int32_t triangle;
    float distance;
    float bary_b;
    float bary_c;
    ages_vec3 normal;
    float _pad0;
} ages_geom_ray_hit;
AGES_ASSERT_SIZE(ages_geom_ray_hit, 32);

typedef struct ages_geom_point_query {
    ages_vec3 point;
    float max_distance;              /* <= 0 = unlimited */
} ages_geom_point_query;
AGES_ASSERT_SIZE(ages_geom_point_query, 16);

typedef struct ages_geom_closest {
    int32_t triangle;                /* -1 if nothing within max_distance */
    float distance;
    float bary_b;
    float bary_c;
    ages_vec3 point;
    float _pad0;
} ages_geom_closest;
AGES_ASSERT_SIZE(ages_geom_closest, 32);

/* One batch for query_range. Item i reads input[i] and writes only output[i].
 * world_from_mesh (optional, uniform scale only) places the mesh: inputs and
 * outputs are then in that outer space. The spatial must be built and its mesh
 * unchanged since (else AGES_ERR_STATE). */
typedef struct ages_geom_query_batch {
    uint32_t size; uint32_t version; /* AGES_GEOM_QUERY_BATCH_VERSION */
    int32_t kind;                    /* AGES_GEOM_QUERY_* */
    uint32_t flags;                  /* 0 */
    ages_geom_spatial spatial;
    const ages_transform* world_from_mesh;
    ages_cview input;
    ages_view output;
} ages_geom_query_batch;
#define AGES_GEOM_QUERY_BATCH_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_query_batch, 80);

/* ---- solid operations (booleans, cuts, repair, hulls) ------------------------------ */
#define AGES_GEOM_BOOL_UNION 0
#define AGES_GEOM_BOOL_DIFFERENCE 1        /* a minus b */
#define AGES_GEOM_BOOL_INTERSECT 2
#define AGES_GEOM_BOOL_TRIM_INSIDE 3       /* a without its parts inside b (b is not added) */
#define AGES_GEOM_BOOL_TRIM_OUTSIDE 4
#define AGES_GEOM_BOOL_NEW_GROUP_INSIDE 5  /* a, cut along b, parts inside b get a new polygroup */
#define AGES_GEOM_BOOL_NEW_GROUP_OUTSIDE 6

#define AGES_GEOM_BOOL_NO_WELD 1u               /* leave the two inputs disconnected along the cut */
#define AGES_GEOM_BOOL_NO_COLLAPSE_DEGENERATE 2u
#define AGES_GEOM_BOOL_SIMPLIFY_NEW_EDGES 4u    /* collapse the small coplanar triangles the cut makes */
#define AGES_GEOM_BOOL_NO_PRESERVE_GROUPS 8u    /* (simplification) */
#define AGES_GEOM_BOOL_NO_PRESERVE_UVS 16u      /* (simplification) */
#define AGES_GEOM_BOOL_NO_PRESERVE_NORMALS 32u  /* (simplification) */

/* OBJECT: reads a and b, writes out (out may be a or b). Attributes of both inputs
 * are kept; give b's triangles their own material id first to tag cut faces.
 * Report: counts[0] = boundary edges created (AGES_GEOM_WARN_OPEN_RESULT if > 0). */
typedef struct ages_geom_boolean_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_BOOLEAN_OPTS_VERSION */
    ages_geom_mesh a;
    ages_geom_mesh b;
    ages_geom_mesh out;
    const ages_transform* transform_a; /* optional placement of a; the result is in this outer space */
    const ages_transform* transform_b; /* optional placement of b */
    int32_t operation;               /* AGES_GEOM_BOOL_* */
    uint32_t flags;
    double snap_tolerance;           /* 0 = 1e-6 */
    double degenerate_edge_factor;   /* 0 = 1.5 (times snap_tolerance; at most 2) */
    double winding_threshold;        /* 0 = 0.5 */
    double simplify_angle_deg;       /* 0 = 0.1 */
    double simplify_quality;         /* 0 = 0.5; < 0 ignores triangle quality */
    float uv_distort_tolerance;      /* 0 = 1e-6 */
    float normal_distort_deg;        /* 0 = 0.01 */
    int32_t preserve_uvs_only_of;    /* 0 = both (default), 1 = a only, 2 = b only */
    uint32_t _pad0;
} ages_geom_boolean_opts;
#define AGES_GEOM_BOOLEAN_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_boolean_opts, 112);

#define AGES_GEOM_UNION_TRIM_FLAPS 64u /* remove open flaps left by the union */

/* OBJECT: resolves self-intersections of one mesh (union of its overlapping parts).
 * Flags: AGES_GEOM_BOOL_NO_WELD, NO_COLLAPSE_DEGENERATE, SIMPLIFY_NEW_EDGES,
 * NO_PRESERVE_*, AGES_GEOM_UNION_TRIM_FLAPS. Report: counts[0] as boolean. */
typedef struct ages_geom_self_union_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_SELF_UNION_OPTS_VERSION */
    ages_geom_mesh mesh;
    ages_geom_mesh out;              /* null id = in place */
    uint32_t flags;
    uint32_t _pad0;
    double snap_tolerance;           /* 0 = 1e-6 */
    double degenerate_edge_factor;   /* 0 = 1.5 */
    double normal_offset;            /* 0 = 1e-6 */
    double winding_threshold;        /* 0 = 0.5 */
    double simplify_angle_deg;       /* 0 = 0.1 */
    double simplify_quality;         /* 0 = 0.25 */
    float uv_distort_tolerance;      /* 0 = 1e-6 */
    float normal_distort_deg;        /* 0 = 0.01 */
} ages_geom_self_union_opts;
#define AGES_GEOM_SELF_UNION_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_self_union_opts, 88);

#define AGES_GEOM_CAP_CDT 0      /* constrained Delaunay on the cut plane; handles nested loops (default) */
#define AGES_GEOM_CAP_NONE 1
#define AGES_GEOM_CAP_SIMPLE 2   /* triangle fan per loop */
#define AGES_GEOM_CAP_MINIMAL 3  /* minimal-area fill per loop */

#define AGES_GEOM_CUT_SIMPLIFY_NEW_EDGES 1u
#define AGES_GEOM_CUT_NO_COLLAPSE_DEGENERATE 2u
#define AGES_GEOM_CUT_NO_CAP_UVS 4u  /* default: planar UVs on caps (layer 0), scaled by uv_scale */

/* OBJECT: keeps the part of mesh on the side plane_normal points to and caps the
 * cut. If other is set, it receives the opposite part, capped the same way.
 * Report: counts[0] = cut loops, counts[1] = loops left open
 * (AGES_GEOM_WARN_HOLES_NOT_FILLED if > 0). */
typedef struct ages_geom_plane_cut_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_PLANE_CUT_OPTS_VERSION */
    ages_geom_mesh mesh;             /* written in place */
    ages_geom_mesh other;            /* optional (null id): the other side */
    ages_vec3 plane_point;
    ages_vec3 plane_normal;          /* unit length */
    int32_t cap;                     /* AGES_GEOM_CAP_* */
    int32_t cap_material_id;         /* -1 = keep the neighbouring triangles' material */
    int32_t cap_group;               /* -1 = a new polygroup per cap */
    uint32_t flags;                  /* AGES_GEOM_CUT_* */
    float uv_scale;                  /* 0 = 1 */
    float plane_tolerance;           /* 0 = 1e-5 */
    double degenerate_edge_tol;      /* 0 = 1e-12 */
} ages_geom_plane_cut_opts;
#define AGES_GEOM_PLANE_CUT_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_plane_cut_opts, 80);

#define AGES_GEOM_FILL_MINIMAL 0    /* minimal-area fill, then optimisation (default) */
#define AGES_GEOM_FILL_FAN 1        /* triangle fan around a new centre vertex */
#define AGES_GEOM_FILL_EAR_CLIP 2   /* ear clipping of the boundary polygon */
#define AGES_GEOM_FILL_PLANAR 3     /* constrained Delaunay on the loop's best-fit plane */
#define AGES_GEOM_FILL_SMOOTH 4     /* remeshed and smoothed to follow the surrounding surface */

#define AGES_GEOM_FILL_NO_OPTIMIZE_DEVELOPABILITY 1u
#define AGES_GEOM_FILL_NO_OPTIMIZE_TRIANGLES 2u
#define AGES_GEOM_FILL_IGNORE_BOUNDARY_TRIANGLES 4u
#define AGES_GEOM_FILL_NO_COLORS 8u   /* do not fill colours on the new triangles */

/* OBJECT: fills every boundary loop. Report: counts[0] = holes filled, counts[1]
 * = holes left (failed or over max_hole_edges). */
typedef struct ages_geom_fill_holes_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_FILL_HOLES_OPTS_VERSION */
    ages_geom_mesh mesh;             /* written in place */
    int32_t method;                  /* AGES_GEOM_FILL_* */
    int32_t material_id;             /* -1 = from the neighbouring triangles */
    int32_t group;                   /* -1 = a new polygroup per hole */
    uint32_t flags;                  /* AGES_GEOM_FILL_* flags */
    int32_t max_hole_edges;          /* 0 = no limit */
    uint32_t _pad0;
    double developability_tolerance; /* 0 = 1e-4 */
} ages_geom_fill_holes_opts;
#define AGES_GEOM_FILL_HOLES_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_fill_holes_opts, 48);

#define AGES_GEOM_WELD_ONLY_UNIQUE_PAIRS 1u
#define AGES_GEOM_WELD_ATTRIBUTES 2u   /* also weld attribute seams along merged edges */

/* OBJECT: merges coincident boundary edges (cracks between pieces).
 * Report: counts[0] = edges merged, counts[1] = boundary edges left. */
typedef struct ages_geom_weld_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_WELD_OPTS_VERSION */
    ages_geom_mesh mesh;             /* written in place */
    uint32_t flags;
    uint32_t _pad0;
    double tolerance;                /* 0 = 1e-6 */
    double search_tolerance;         /* 0 = 2 * tolerance */
} ages_geom_weld_opts;
#define AGES_GEOM_WELD_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_weld_opts, 40);

#define AGES_GEOM_ORIENT_NO_OUTWARD 1u /* only make each component consistent; skip the global outward test */
#define AGES_GEOM_ORIENT_INVERT 2u     /* afterwards, reverse every triangle */

/* OBJECT: makes triangle orientation consistent per component, then turns each
 * component to face outward. Report: counts[0] = triangles flipped. */
typedef struct ages_geom_orient_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_ORIENT_OPTS_VERSION */
    ages_geom_mesh mesh;             /* written in place */
    uint32_t flags;
    uint32_t _pad0;
} ages_geom_orient_opts;
#define AGES_GEOM_ORIENT_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_orient_opts, 24);

/* OBJECT: labels edge-connected components 0..n-1, ordered by their lowest
 * triangle id, into the material ids or polygroups. Report: counts[0] = n. */
typedef struct ages_geom_components_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_COMPONENTS_OPTS_VERSION */
    ages_geom_mesh mesh;             /* written in place */
    int32_t key;                     /* AGES_GEOM_KEY_* to write */
    uint32_t flags;                  /* 0 */
} ages_geom_components_opts;
#define AGES_GEOM_COMPONENTS_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_components_opts, 24);

#define AGES_GEOM_EXTRACT_REMOVE 1u /* also remove the triangles from mesh */

/* OBJECT: copies the triangles whose key equals value (with their attributes) into
 * out, replacing its contents. Report: counts[0] = triangles copied. */
typedef struct ages_geom_extract_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_EXTRACT_OPTS_VERSION */
    ages_geom_mesh mesh;             /* read (written with EXTRACT_REMOVE) */
    ages_geom_mesh out;
    int32_t key;                     /* AGES_GEOM_KEY_* */
    int32_t value;
    uint32_t flags;
    uint32_t _pad0;
} ages_geom_extract_opts;
#define AGES_GEOM_EXTRACT_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_extract_opts, 40);

/* OBJECT: convex hull of mesh's vertices (if mesh is set) or of points. A
 * degenerate input (all points coplanar) fails with AGES_GEOM_ERR_FAILED.
 * Report: counts[0] = hull vertices. */
typedef struct ages_geom_hull_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_HULL_OPTS_VERSION */
    ages_geom_mesh out;
    ages_geom_mesh mesh;             /* optional source */
    ages_cview points;               /* ages_vec3, used when mesh is null */
    int32_t max_vertices;            /* <= 0 = exact hull; else a simplified hull with at most this many */
    uint32_t flags;                  /* 0 */
    double degenerate_edge_tol;      /* 0 = 0 */
    double skip_distance;            /* simplification: skip points within this of the hull; 0 = off */
} ages_geom_hull_opts;
#define AGES_GEOM_HULL_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_hull_opts, 72);

/* ---- surface operations (simplify, remesh, normals, tangents, UVs) ------------------ */
#define AGES_GEOM_EDGE_FREE 0           /* constraint flags for boundary edges (bit set) */
#define AGES_GEOM_EDGE_NO_FLIP 1
#define AGES_GEOM_EDGE_NO_SPLIT 2
#define AGES_GEOM_EDGE_NO_COLLAPSE 4
#define AGES_GEOM_EDGE_NO_TOPOLOGY_MERGE 8
#define AGES_GEOM_EDGE_FIXED 15

#define AGES_GEOM_SIMPLIFY_TRIANGLES 0  /* to target_count triangles (default) */
#define AGES_GEOM_SIMPLIFY_VERTICES 1   /* to target_count vertices */
#define AGES_GEOM_SIMPLIFY_MAX_ERROR 2  /* until the next collapse would exceed max_error */
#define AGES_GEOM_SIMPLIFY_EDGE_LENGTH 3 /* until no edge is shorter than min_edge_length */
#define AGES_GEOM_SIMPLIFY_PLANAR 4     /* only collapses that keep the shape within planar_angle_deg */

#define AGES_GEOM_QUADRIC_ATTRIBUTE 0   /* position + normal/UV-aware quadric (default) */
#define AGES_GEOM_QUADRIC_ATTRIBUTE_V2 1 /* newer attribute quadric (Eigen LDLT solve) */
#define AGES_GEOM_QUADRIC_PLAIN 2       /* classic plane quadric */
#define AGES_GEOM_QUADRIC_VOLUME 3      /* volume-preserving quadric */

#define AGES_GEOM_COLLAPSE_OPTIMAL 0    /* position minimising quadric error (default) */
#define AGES_GEOM_COLLAPSE_EXISTING 1   /* the better of the two existing vertices */
#define AGES_GEOM_COLLAPSE_AVERAGE 2

#define AGES_GEOM_SIMPLIFY_NO_PRESERVE_BOUNDARY 1u
#define AGES_GEOM_SIMPLIFY_NO_SEAM_COLLAPSE 2u
#define AGES_GEOM_SIMPLIFY_PREVENT_TINY_TRIANGLES 4u
#define AGES_GEOM_SIMPLIFY_LIMIT_SEAM_MOVEMENT 8u
#define AGES_GEOM_SIMPLIFY_RETAIN_QUADRICS 16u
#define AGES_GEOM_SIMPLIFY_GEOMETRIC_CHECK 32u /* reject collapses that leave the input surface by more than geometric_tolerance */
#define AGES_GEOM_SIMPLIFY_REGULARIZE_POSITION 64u /* regularize toward the original position (default: along the normal line) */

/* OBJECT. max_error is a distance in host units (the library squares it for the
 * quadric, as Unreal Engine's tools do, and also applies it as a distance limit
 * against the input surface, since the quadric alone is area weighted). Report: counts[0] = triangles after,
 * counts[1] = vertices after, values[0] = largest collapse error (distance). */
typedef struct ages_geom_simplify_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_SIMPLIFY_OPTS_VERSION */
    ages_geom_mesh mesh;
    ages_geom_mesh out;              /* null id = in place */
    int32_t target;                  /* AGES_GEOM_SIMPLIFY_* */
    int32_t quadric;                 /* AGES_GEOM_QUADRIC_* */
    int32_t collapse_mode;           /* AGES_GEOM_COLLAPSE_* */
    uint32_t flags;
    int32_t target_count;
    int32_t mesh_boundary;           /* AGES_GEOM_EDGE_* bits for mesh boundary edges; 0 = free */
    int32_t group_boundary;          /* for polygroup boundaries */
    int32_t material_boundary;       /* for material boundaries */
    double max_error;
    double min_edge_length;
    double planar_angle_deg;         /* 0 = 0.1 */
    double regularize_weight;        /* 0 = off */
    double geometric_tolerance;
} ages_geom_simplify_opts;
#define AGES_GEOM_SIMPLIFY_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_simplify_opts, 96);

#define AGES_GEOM_SMOOTH_UNIFORM 0
#define AGES_GEOM_SMOOTH_COTAN 1
#define AGES_GEOM_SMOOTH_MEAN_VALUE 2

#define AGES_GEOM_FLIP_OPTIMAL_VALENCE 0
#define AGES_GEOM_FLIP_MIN_EDGE_LENGTH 1

#define AGES_GEOM_REMESH_NO_FLIPS 1u
#define AGES_GEOM_REMESH_NO_SPLITS 2u
#define AGES_GEOM_REMESH_NO_COLLAPSES 4u
#define AGES_GEOM_REMESH_NO_SMOOTHING 8u
#define AGES_GEOM_REMESH_PREVENT_NORMAL_FLIPS 16u
#define AGES_GEOM_REMESH_PREVENT_TINY_TRIANGLES 32u
#define AGES_GEOM_REMESH_NO_REPROJECT 64u /* default: vertices are projected back onto the input surface */
#define AGES_GEOM_REMESH_QUEUE 128u       /* queue-based passes (faster on large meshes) */

/* OBJECT: isotropic remeshing toward target_edge_length (edges kept within
 * [0.66, 1.33] of it). Report: counts[0] = triangles after, counts[1] = passes. */
typedef struct ages_geom_remesh_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_REMESH_OPTS_VERSION */
    ages_geom_mesh mesh;
    ages_geom_mesh out;              /* null id = in place */
    double target_edge_length;       /* 0 = the input's mean edge length */
    double smooth_speed;             /* 0 = 0.1 (per pass, in [0, 1]) */
    int32_t passes;                  /* 0 = 20 */
    int32_t smooth_type;             /* AGES_GEOM_SMOOTH_* */
    int32_t flip_metric;             /* AGES_GEOM_FLIP_* */
    uint32_t flags;
    int32_t mesh_boundary;           /* AGES_GEOM_EDGE_* bits; 0 = free */
    int32_t group_boundary;
    int32_t material_boundary;
    uint32_t _pad0;
} ages_geom_remesh_opts;
#define AGES_GEOM_REMESH_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_remesh_opts, 72);

#define AGES_GEOM_NORMALS_KEEP_TOPOLOGY 0 /* recompute values on the existing layer (per-vertex if none) (default) */
#define AGES_GEOM_NORMALS_PER_VERTEX 1    /* smooth: one normal per vertex */
#define AGES_GEOM_NORMALS_PER_TRIANGLE 2  /* faceted */
#define AGES_GEOM_NORMALS_SPLIT_ANGLE 3   /* split where the dihedral angle exceeds split_angle_deg */
#define AGES_GEOM_NORMALS_SPLIT_GROUPS 4  /* split at polygroup borders */

#define AGES_GEOM_NORMALS_NO_AREA_WEIGHT 1u
#define AGES_GEOM_NORMALS_NO_ANGLE_WEIGHT 2u
#define AGES_GEOM_NORMALS_INVERT 4u

/* OBJECT: (re)computes the normal layer. */
typedef struct ages_geom_normals_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_NORMALS_OPTS_VERSION */
    ages_geom_mesh mesh;             /* written in place */
    int32_t topology;                /* AGES_GEOM_NORMALS_* */
    uint32_t flags;
    float split_angle_deg;           /* 0 = 60 */
    uint32_t _pad0;
} ages_geom_normals_opts;
#define AGES_GEOM_NORMALS_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_normals_opts, 32);

#define AGES_GEOM_TANGENTS_MIKKT 0     /* MikkTSpace, as most importers use (default) */
#define AGES_GEOM_TANGENTS_AVERAGED 1  /* per-vertex average of triangle tangents */
#define AGES_GEOM_TANGENTS_PER_TRIANGLE 2

/* OBJECT: computes the tangent layer from the normal layer and a UV layer (both
 * required; AGES_ERR_STATE otherwise). */
typedef struct ages_geom_tangents_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_TANGENTS_OPTS_VERSION */
    ages_geom_mesh mesh;             /* written in place */
    int32_t method;                  /* AGES_GEOM_TANGENTS_* */
    int32_t uv_layer;
    uint32_t flags;                  /* AGES_GEOM_NORMALS_NO_ANGLE_WEIGHT applies to AVERAGED */
    uint32_t _pad0;
} ages_geom_tangents_opts;
#define AGES_GEOM_TANGENTS_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_tangents_opts, 32);

#define AGES_GEOM_UNWRAP_ATLAS 0         /* chart segmentation + parameterization (xatlas) (default) */
#define AGES_GEOM_UNWRAP_PATCHES 1       /* patch-based: grow patches, exponential-map each */
#define AGES_GEOM_UNWRAP_CONFORMAL 2     /* free-boundary conformal per existing UV island (Eigen) */
#define AGES_GEOM_UNWRAP_SPECTRAL 3      /* spectral conformal per existing UV island (Eigen) */
#define AGES_GEOM_UNWRAP_BOX 4           /* box projection (sized by box_size) */

#define AGES_GEOM_UNWRAP_NO_PACK 1u        /* charts stay in mesh units instead of being packed into [0, 1] */
#define AGES_GEOM_UNWRAP_FIX_WINDING 2u    /* ATLAS: consistent UV winding */
#define AGES_GEOM_UNWRAP_USE_INPUT_UVS 4u  /* ATLAS: start from the layer's current charts */
#define AGES_GEOM_UNWRAP_NO_NORMAL_WEIGHT 8u /* PATCHES */

/* OBJECT: writes UV layer uv_layer (created if needed, up to the limit). Zero
 * weights mean the chart builder's defaults. Input UVs that are read (packing,
 * USE_INPUT_UVS) must be finite and within +-1e6, else AGES_GEOM_ERR_FAILED.
 * Report: counts[0] = charts. */
typedef struct ages_geom_unwrap_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_UNWRAP_OPTS_VERSION */
    ages_geom_mesh mesh;             /* written in place */
    int32_t method;                  /* AGES_GEOM_UNWRAP_* */
    int32_t uv_layer;
    uint32_t flags;
    int32_t resolution;              /* packing resolution in texels; 0 = 512 */
    float gutter;                    /* texels; 0 = 1 */
    float texels_per_unit;           /* ATLAS: 0 = fit to resolution */
    /* ATLAS chart options */
    float max_chart_area;            /* 0 = unlimited */
    float max_boundary_length;       /* 0 = unlimited */
    float normal_deviation_weight;   /* 0 = 2 */
    float roundness_weight;          /* 0 = 0.01 */
    float straightness_weight;       /* 0 = 6 */
    float normal_seam_weight;        /* 0 = 4 */
    float texture_seam_weight;       /* 0 = 0.5 */
    float max_cost;                  /* 0 = 2 */
    int32_t max_iterations;          /* 0 = 1 */
    /* PATCHES options */
    int32_t target_patches;          /* 0 = 100 */
    int32_t min_patch_size;          /* 0 = 2 */
    float merging_threshold;         /* 0 = 1.5 */
    float max_normal_deviation_deg;  /* 0 = 45 */
    float box_size;                  /* BOX: 0 = the mesh bounds */
} ages_geom_unwrap_opts;
#define AGES_GEOM_UNWRAP_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_unwrap_opts, 96);

#define AGES_GEOM_PACK_PRESERVE_SCALE 1u
#define AGES_GEOM_PACK_PRESERVE_ROTATION 2u
#define AGES_GEOM_PACK_ALLOW_FLIPS 4u
#define AGES_GEOM_PACK_TEXEL_RATIO 8u    /* scale islands by their world-space texel ratio */

/* OBJECT: packs the existing islands of a UV layer into [0, 1]. UVs must be
 * finite and within +-1e6, else AGES_GEOM_ERR_FAILED. */
typedef struct ages_geom_pack_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_PACK_OPTS_VERSION */
    ages_geom_mesh mesh;             /* written in place */
    int32_t uv_layer;
    int32_t resolution;              /* 0 = 512 */
    float gutter;                    /* texels; 0 = 1 */
    uint32_t flags;                  /* AGES_GEOM_PACK_* */
} ages_geom_pack_opts;
#define AGES_GEOM_PACK_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_pack_opts, 32);

/* ---- voxel operations ------------------------------------------------------------------
 * A dense grid: sample (i, j, k) sits at origin + (i, j, k) * cell_size on the host's
 * x, y, z axes, at index i + nx * (j + ny * k). Values below iso are inside
 * (signed distance: negative inside). */
typedef struct ages_geom_grid {
    ages_cview values;               /* float [nx * ny * nz] */
    ages_vec3 origin;
    float cell_size;
    uint32_t nx, ny, nz;
    uint32_t _pad0;
} ages_geom_grid;
AGES_ASSERT_SIZE(ages_geom_grid, 56);

/* OBJECT: extracts the iso-surface of a host grid. */
typedef struct ages_geom_marching_cubes_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_MARCHING_CUBES_OPTS_VERSION */
    ages_geom_mesh out;
    ages_geom_grid grid;
    float iso_value;
    int32_t root_steps;              /* 0 = linear interpolation; > 0 = bisection steps on the trilinear field */
} ages_geom_marching_cubes_opts;
#define AGES_GEOM_MARCHING_CUBES_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_marching_cubes_opts, 80);

#define AGES_GEOM_SOLIDIFY_NOT_SOLID_AT_BOUNDARIES 1u

/* OBJECT: voxel wrap. Rebuilds mesh as a closed, manifold surface around its
 * winding-number inside (works on open, overlapping, self-intersecting input). */
typedef struct ages_geom_solidify_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_SOLIDIFY_OPTS_VERSION */
    ages_geom_mesh mesh;
    ages_geom_mesh out;              /* null id = in place */
    double cell_size;                /* 0 = bounds' largest side / 64 */
    double winding_threshold;        /* 0 = 0.5 */
    double extend_bounds;            /* 0 = one cell */
    int32_t surface_search_steps;    /* 0 = 4 */
    uint32_t flags;
} ages_geom_solidify_opts;
#define AGES_GEOM_SOLIDIFY_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_solidify_opts, 56);

#define AGES_GEOM_MORPH_DILATE 0
#define AGES_GEOM_MORPH_CONTRACT 1
#define AGES_GEOM_MORPH_CLOSE 2  /* dilate then contract: fills gaps and dents */
#define AGES_GEOM_MORPH_OPEN 3   /* contract then dilate: removes thin parts */

/* OBJECT: offsets the surface through a narrow-band signed distance field. */
typedef struct ages_geom_morphology_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_MORPHOLOGY_OPTS_VERSION */
    ages_geom_mesh mesh;
    ages_geom_mesh out;              /* null id = in place */
    int32_t operation;               /* AGES_GEOM_MORPH_* */
    uint32_t flags;                  /* 0 */
    double distance;                 /* > 0, host units */
    double grid_cell_size;           /* 0 = distance / 4, at least bounds / 256 */
    double mesh_cell_size;           /* 0 = grid_cell_size */
} ages_geom_morphology_opts;
#define AGES_GEOM_MORPHOLOGY_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_morphology_opts, 56);

#define AGES_GEOM_SDF_SIGN_WINDING 1u /* sign by winding number (robust for open meshes; default: ray parity
                                         on the narrow band) */

/* OBJECT (writes only the caller's view): samples the mesh's signed distance on a
 * grid laid out like ages_geom_grid. Outside the narrow band, cells get
 * +/- narrow_band. */
typedef struct ages_geom_sdf_opts {
    uint32_t size; uint32_t version; /* AGES_GEOM_SDF_OPTS_VERSION */
    ages_geom_mesh mesh;
    ages_view values;                /* float [nx * ny * nz] */
    ages_vec3 origin;
    float cell_size;
    uint32_t nx, ny, nz;
    uint32_t flags;
    float narrow_band;               /* host units; 0 = 3 cells */
    uint32_t _pad0;
} ages_geom_sdf_opts;
#define AGES_GEOM_SDF_OPTS_VERSION 1u
AGES_ASSERT_SIZE(ages_geom_sdf_opts, 80);

/* ---- function table -------------------------------------------------------------- */
typedef struct ages_geom_api {
    uint32_t size; uint32_t version; /* sizeof(ages_geom_api), AGES_GEOM_API_MINOR */

    /* MAIN: applies to later calls (meshes are stored in one internal convention). */
    ages_result (AGES_CALL *config_set)(ages_plugin_ctx* ctx, const ages_geom_config* config);

    /* MAIN: an empty mesh. `user` is the host's own value (e.g. an owner tag). */
    ages_result (AGES_CALL *mesh_create)(ages_plugin_ctx* ctx, uint64_t user, ages_geom_mesh* out_mesh);
    /* MAIN: AGES_ERR_STATE while a spatial uses the mesh. */
    ages_result (AGES_CALL *mesh_destroy)(ages_plugin_ctx* ctx, ages_geom_mesh mesh);
    /* READ: live meshes in id order: writes min(count, capacity) and the total to *out_count. */
    ages_result (AGES_CALL *mesh_list)(ages_plugin_ctx* ctx, ages_geom_mesh_entry* out_entries,
                                       uint32_t capacity, uint32_t* out_count);

    /* OBJECT (writes mesh): replaces the contents from arrays. Report: warnings only. */
    ages_result (AGES_CALL *mesh_set_arrays)(ages_plugin_ctx* ctx, ages_geom_mesh mesh,
                                             const ages_geom_mesh_desc* desc, const ages_geom_exec* exec);
    /* OBJECT (writes mesh): replaces the contents with a primitive. */
    ages_result (AGES_CALL *mesh_set_primitive)(ages_plugin_ctx* ctx, ages_geom_mesh mesh,
                                                const ages_geom_primitive_desc* desc);
    /* OBJECT (reads src, writes dst). */
    ages_result (AGES_CALL *mesh_copy)(ages_plugin_ctx* ctx, ages_geom_mesh src, ages_geom_mesh dst);
    /* OBJECT (reads src, writes dst): appends src, placed by src_to_dst (optional).
     * Missing layers on either side are added and filled with defaults. */
    ages_result (AGES_CALL *mesh_append)(ages_plugin_ctx* ctx, ages_geom_mesh dst, ages_geom_mesh src,
                                         const ages_transform* src_to_dst);
    /* OBJECT (writes mesh): a mirroring transform also reverses the triangles. */
    ages_result (AGES_CALL *mesh_transform)(ages_plugin_ctx* ctx, ages_geom_mesh mesh, const ages_transform* transform);
    /* OBJECT (writes mesh): removes id gaps. Ids change; the change stamp too. */
    ages_result (AGES_CALL *mesh_compact)(ages_plugin_ctx* ctx, ages_geom_mesh mesh);
    /* OBJECT (writes mesh): sets key (AGES_GEOM_KEY_*) of every triangle to value,
     * adding the attribute if needed. */
    ages_result (AGES_CALL *mesh_fill_triangles)(ages_plugin_ctx* ctx, ages_geom_mesh mesh, int32_t key, int32_t value);

    /* READ */
    ages_result (AGES_CALL *mesh_info)(ages_plugin_ctx* ctx, ages_geom_mesh mesh, ages_geom_mesh_info* out_info);
    /* READ (may allocate temporary memory). */
    ages_result (AGES_CALL *mesh_check)(ages_plugin_ctx* ctx, ages_geom_mesh mesh, uint32_t flags,
                                        ages_geom_mesh_check* out_check);
    /* READ: the sizes mesh_export needs for this desc. */
    ages_result (AGES_CALL *mesh_export_counts)(ages_plugin_ctx* ctx, ages_geom_mesh mesh,
                                                const ages_geom_export_desc* desc, ages_geom_export_counts* out_counts);
    /* READ: compacting export into caller views (AGES_ERR_BUFFER_TOO_SMALL if a
     * needed view is short; nothing is written then). */
    ages_result (AGES_CALL *mesh_export)(ages_plugin_ctx* ctx, ages_geom_mesh mesh,
                                         const ages_geom_export_desc* desc, const ages_geom_mesh_out* out);

    /* MAIN: a spatial index over mesh (not built yet). flags: AGES_GEOM_SPATIAL_*. */
    ages_result (AGES_CALL *spatial_create)(ages_plugin_ctx* ctx, ages_geom_mesh mesh, uint32_t flags,
                                            ages_geom_spatial* out_spatial);
    /* MAIN */
    ages_result (AGES_CALL *spatial_destroy)(ages_plugin_ctx* ctx, ages_geom_spatial spatial);
    /* OBJECT (reads its mesh, writes spatial): (re)builds for the mesh's current contents. */
    ages_result (AGES_CALL *spatial_build)(ages_plugin_ctx* ctx, ages_geom_spatial spatial, const ages_geom_exec* exec);
    /* RANGE over batch->input [begin, end). No allocation, no callbacks. */
    ages_result (AGES_CALL *query_range)(ages_plugin_ctx* ctx, const ages_geom_query_batch* batch,
                                         uint32_t begin, uint32_t end, uint32_t worker_index);

    /* OBJECT operations (see each options struct). */
    ages_result (AGES_CALL *op_boolean)(ages_plugin_ctx* ctx, const ages_geom_boolean_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_self_union)(ages_plugin_ctx* ctx, const ages_geom_self_union_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_plane_cut)(ages_plugin_ctx* ctx, const ages_geom_plane_cut_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_fill_holes)(ages_plugin_ctx* ctx, const ages_geom_fill_holes_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_weld)(ages_plugin_ctx* ctx, const ages_geom_weld_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_orient)(ages_plugin_ctx* ctx, const ages_geom_orient_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_components)(ages_plugin_ctx* ctx, const ages_geom_components_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_extract)(ages_plugin_ctx* ctx, const ages_geom_extract_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_convex_hull)(ages_plugin_ctx* ctx, const ages_geom_hull_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_simplify)(ages_plugin_ctx* ctx, const ages_geom_simplify_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_remesh)(ages_plugin_ctx* ctx, const ages_geom_remesh_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_normals)(ages_plugin_ctx* ctx, const ages_geom_normals_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_tangents)(ages_plugin_ctx* ctx, const ages_geom_tangents_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_unwrap)(ages_plugin_ctx* ctx, const ages_geom_unwrap_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_pack_uvs)(ages_plugin_ctx* ctx, const ages_geom_pack_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_marching_cubes)(ages_plugin_ctx* ctx, const ages_geom_marching_cubes_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_solidify)(ages_plugin_ctx* ctx, const ages_geom_solidify_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_morphology)(ages_plugin_ctx* ctx, const ages_geom_morphology_opts* opts, const ages_geom_exec* exec);
    ages_result (AGES_CALL *op_sdf)(ages_plugin_ctx* ctx, const ages_geom_sdf_opts* opts, const ages_geom_exec* exec);
} ages_geom_api;
AGES_ASSERT_SIZE(ages_geom_api, 8 + 38 * 8);

AGES_END_C

#endif /* AGES_GEOM_H */
