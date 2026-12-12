/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * hair_cook.h - the internal seam between the plugin (Track A) and cooking and
 * blob reading (Track B). Lead-owned contract. Track B implements every function
 * here; Track A calls them from its table entries. Neither side includes the
 * other's private headers.
 */
#ifndef AGES_HAIR_COOK_H
#define AGES_HAIR_COOK_H

#include "ages/ages_hair.h"

AGES_BEGIN_C

/* Pointers into a validated blob; valid while the blob lives. */
typedef struct hair_groom_view {
    const ages_hair_groom_header* header;
    const ages_hair_point*        points;
    const ages_hair_curve*        curves;
    const ages_hair_interp*       interp;
    const ages_hair_point*        guide_points;
    const ages_hair_curve*        guide_curves;
    uint64_t                      content_hash;
} hair_groom_view;

typedef struct hair_binding_view {
    const ages_hair_binding_header* header;
    const uint32_t*                 unique_vertices;
    const ages_hair_triangle*       triangles;
    const ages_hair_root*           roots;
    const ages_hair_root*           guide_roots;
    const ages_vec3*                rest_vertices;
    uint64_t                        content_hash;
} hair_binding_view;

/* Full validation of an untrusted blob (sizes, offsets, indices, finite floats,
 * content_hash). `blob` must be 16-byte aligned. AGES_ERR_CORRUPT_DATA or
 * AGES_ERR_VERSION; `out` is filled only on AGES_OK. */
ages_result hair_groom_open(const void* blob, uint64_t size, hair_groom_view* out);
ages_result hair_binding_open(const void* blob, uint64_t size, hair_binding_view* out);

/* settings is non-null with size and version already checked. */
void        hair_cook_default_settings(ages_hair_cook_settings* out);
ages_result hair_cook_groom(const ages_host_api* host, const ages_hair_groom_desc* desc,
                            const ages_hair_cook_settings* settings, const ages_writer* out);
ages_result hair_cook_binding(const ages_host_api* host, const hair_groom_view* groom, const ages_hair_mesh_desc* mesh,
                              const ages_hair_binding_settings* settings, const ages_writer* out);

AGES_END_C

#endif /* AGES_HAIR_COOK_H */
