/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_hair_asset.h - cooked blob layout of the "hair" system. The records are
 * also the GPU structured-buffer layout: a host uploads a section as-is
 * (docs/systems/hair/DESIGN.md section 3). Our own layout. Little-endian,
 * pointer-free.
 *
 * Blob = ages_asset_header (ages_anim_types.h)
 *      + ages_hair_groom_header | ages_hair_binding_header
 *      + section_count x ages_hair_section
 *      + section payloads, each starting on a 16-byte offset from the blob start.
 * content_hash covers every byte after ages_asset_header. Blobs are untrusted
 * input: every offset, count and index is validated on register.
 *
 * Lead-owned contract.
 */
#ifndef AGES_HAIR_ASSET_H
#define AGES_HAIR_ASSET_H

#include "ages/ages_anim_types.h" /* ages_asset_id, ages_asset_header */

AGES_BEGIN_C

#define AGES_ASSET_HAIR_GROOM    AGES_FOURCC('H','G','R','M') /* ages_asset_header.magic */
#define AGES_ASSET_HAIR_BINDING  AGES_FOURCC('H','B','N','D')
#define AGES_HAIR_GROOM_VERSION   1u
#define AGES_HAIR_BINDING_VERSION 1u

/* Groom sections. */
#define AGES_HAIR_SECTION_POINTS        AGES_FOURCC('R','P','N','T') /* ages_hair_point, strands */
#define AGES_HAIR_SECTION_CURVES        AGES_FOURCC('R','C','U','R') /* ages_hair_curve, strands, shuffled */
#define AGES_HAIR_SECTION_INTERP        AGES_FOURCC('I','N','T','P') /* ages_hair_interp, one per strand curve */
#define AGES_HAIR_SECTION_GUIDE_POINTS  AGES_FOURCC('G','P','N','T') /* ages_hair_point, guides */
#define AGES_HAIR_SECTION_GUIDE_CURVES  AGES_FOURCC('G','C','U','R') /* ages_hair_curve, guides */
/* Binding sections. */
#define AGES_HAIR_SECTION_UNIQUE_VERTS  AGES_FOURCC('U','V','T','X') /* uint32_t mesh vertex index */
#define AGES_HAIR_SECTION_UNIQUE_TRIS   AGES_FOURCC('U','T','R','I') /* ages_hair_triangle */
#define AGES_HAIR_SECTION_ROOTS         AGES_FOURCC('R','R','O','T') /* ages_hair_root, per strand curve */
#define AGES_HAIR_SECTION_GUIDE_ROOTS   AGES_FOURCC('G','R','O','T') /* ages_hair_root, per guide */
#define AGES_HAIR_SECTION_REST_VERTS    AGES_FOURCC('R','P','O','S') /* ages_vec3, per unique vertex */

typedef struct ages_hair_section {
    uint32_t tag;    /* AGES_HAIR_SECTION_* */
    uint32_t stride; /* bytes per record */
    uint64_t offset; /* from the start of the blob, 16-byte aligned */
    uint64_t count;  /* records */
} ages_hair_section;
AGES_ASSERT_SIZE(ages_hair_section, 24);

typedef struct ages_hair_groom_header {
    uint32_t section_count;
    uint32_t curve_count;       /* render strands */
    uint32_t point_count;       /* render points */
    uint32_t guide_count;
    uint32_t guide_point_count; /* guide_count * points_per_guide */
    uint32_t points_per_guide;  /* 4, 8, 16 or 32 */
    uint32_t max_points_per_curve;
    uint32_t flags;             /* reserved, 0 */
    float    bounds_min[3];     /* groom space, host units */
    float    max_radius;        /* host units; scales ages_hair_point.radius_u */
    float    bounds_max[3];
    float    max_strand_length; /* host units */
} ages_hair_groom_header;
AGES_ASSERT_SIZE(ages_hair_groom_header, 64);

typedef struct ages_hair_binding_header {
    uint32_t section_count;
    uint32_t curve_count;
    uint32_t guide_count;
    uint32_t unique_vertex_count;
    uint32_t unique_triangle_count;
    uint32_t mesh_vertex_count;
    uint32_t mesh_index_count;
    uint32_t flags;      /* reserved, 0 */
    uint64_t groom_hash; /* content_hash of the groom blob it was built from */
    uint64_t mesh_hash;  /* FNV-1a 64 over the mesh index bytes */
} ages_hair_binding_header;
AGES_ASSERT_SIZE(ages_hair_binding_header, 48);

/* radius_u: bits 0..15 = radius / max_radius (unorm16), bits 16..31 = u, the
 * arc-length coordinate along the curve, 0 at the root and 1 at the tip (unorm16).
 * Points of one curve are consecutive. */
typedef struct ages_hair_point {
    float    pos[3];
    uint32_t radius_u;
} ages_hair_point;
AGES_ASSERT_SIZE(ages_hair_point, 16);

typedef struct ages_hair_curve {
    uint32_t first_point;
    uint32_t point_count;
    float    root_u, root_v; /* surface UV at the root; 0 if the source had none */
    float    length;         /* host units */
    uint32_t seed;           /* per-strand random value for shading and LOD */
} ages_hair_curve;
AGES_ASSERT_SIZE(ages_hair_curve, 24);

/* Strand curve -> two guides. Weight of guide1 is 1 - weight0. A strand point
 * at u follows each guide's displacement sampled at the same u. */
typedef struct ages_hair_interp {
    uint32_t guide0, guide1;
    float    weight0;
    uint32_t _pad0;
} ages_hair_interp;
AGES_ASSERT_SIZE(ages_hair_interp, 16);

/* Indices into the unique vertex list. */
typedef struct ages_hair_triangle {
    uint32_t v0, v1, v2;
    uint32_t _pad0;
} ages_hair_triangle;
AGES_ASSERT_SIZE(ages_hair_triangle, 16);

/* Root on a unique triangle: p = (1-b1-b2)*v0 + b1*v1 + b2*v2. Frame (the same
 * formula in rest and deformed poses, C and HLSL): x = normalize(v1-v0),
 * z = normalize(cross(v1-v0, v2-v0)), y = cross(z, x); identity if degenerate. */
typedef struct ages_hair_root {
    uint32_t triangle;
    float    b1, b2;
    uint32_t _pad0;
} ages_hair_root;
AGES_ASSERT_SIZE(ages_hair_root, 16);

/* Per guide point, written by simulate_range: current position minus the skinned
 * rest position, instance space, host units. */
typedef struct ages_hair_gpu_guide_delta {
    float    delta[3];
    uint32_t _pad0;
} ages_hair_gpu_guide_delta;
AGES_ASSERT_SIZE(ages_hair_gpu_guide_delta, 16);

AGES_END_C

#endif /* AGES_HAIR_ASSET_H */
