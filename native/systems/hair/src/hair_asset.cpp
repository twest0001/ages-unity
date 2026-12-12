// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The trust boundary: full validation of cooked blobs before anything reads them.
#include "ages/core/core.hpp"
#include "src/hair_blob.hpp"
#include "src/hair_cook.h"

namespace {

using ages::hair::align16;
using ages::hair::fnv1a;

bool finite_floats(const float* f, uint64_t count)
{
    for (uint64_t i = 0u; i < count; ++i) {
        if (!__builtin_isfinite(f[i])) return false;
    }
    return true;
}

// Common prefix: asset header, content hash, and the room for header + sections.
ages_result open_asset(const void* blob, uint64_t size, uint32_t magic, uint32_t version, uint64_t header_size,
                       uint32_t section_count, const ages_asset_header** out)
{
    if (!blob || ((uintptr_t)blob & 15u)) return AGES_ERR_CORRUPT_DATA;
    const uint64_t fixed = sizeof(ages_asset_header) + header_size + section_count * sizeof(ages_hair_section);
    if (size < fixed) return AGES_ERR_CORRUPT_DATA;
    const ages_asset_header* a = static_cast<const ages_asset_header*>(blob);
    if (a->magic != magic) return AGES_ERR_CORRUPT_DATA;
    if (a->version != version) return AGES_ERR_VERSION;
    if (a->total_size != size || a->flags != 0u) return AGES_ERR_CORRUPT_DATA;
    const uint8_t* body = static_cast<const uint8_t*>(blob) + sizeof(ages_asset_header);
    if (fnv1a(body, size - sizeof(ages_asset_header)) != a->content_hash) return AGES_ERR_CORRUPT_DATA;
    *out = a;
    return AGES_OK;
}

// Section i must have the expected tag, stride and count and lie inside the blob.
const void* section(const void* blob, uint64_t size, uint64_t header_size, uint32_t i, uint32_t tag, uint32_t stride,
                    uint64_t count)
{
    const uint8_t* base = static_cast<const uint8_t*>(blob);
    const ages_hair_section* s = reinterpret_cast<const ages_hair_section*>(base + sizeof(ages_asset_header) +
                                                                          header_size) + i;
    if (s->tag != tag || s->stride != stride || s->count != count) return nullptr;
    if (s->offset != align16(s->offset) || s->offset > size) return nullptr;
    if (count > (size - s->offset) / stride) return nullptr;
    return base + s->offset;
}

bool points_ok(const ages_hair_point* p, uint32_t count)
{
    for (uint32_t i = 0u; i < count; ++i) {
        if (!finite_floats(p[i].pos, 3u)) return false;
    }
    return true;
}

} // namespace

extern "C" ages_result hair_groom_open(const void* blob, uint64_t size, hair_groom_view* out)
{
    const ages_asset_header* a = nullptr;
    const ages_result r = open_asset(blob, size, AGES_ASSET_HAIR_GROOM, AGES_HAIR_GROOM_VERSION,
                                     sizeof(ages_hair_groom_header), ages::hair::kGroomSections, &a);
    if (r != AGES_OK) return r;
    const ages_hair_groom_header* h = reinterpret_cast<const ages_hair_groom_header*>(a + 1);
    const uint32_t ppg = h->points_per_guide;
    if (h->section_count != ages::hair::kGroomSections || h->flags != 0u || h->curve_count == 0u ||
        h->curve_count > AGES_HAIR_MAX_CURVES || h->guide_count == 0u || h->guide_count > AGES_HAIR_MAX_GUIDES ||
        (ppg != 4u && ppg != 8u && ppg != 16u && ppg != 32u) || h->guide_point_count != h->guide_count * ppg ||
        h->max_points_per_curve > AGES_HAIR_MAX_POINTS_PER_CURVE || !finite_floats(h->bounds_min, 3u) ||
        !finite_floats(h->bounds_max, 3u) || !finite_floats(&h->max_radius, 1u) ||
        !finite_floats(&h->max_strand_length, 1u)) {
        return AGES_ERR_CORRUPT_DATA;
    }
    const uint64_t hs = sizeof(*h);
    hair_groom_view v;
    v.header = h;
    v.content_hash = a->content_hash;
    v.points = static_cast<const ages_hair_point*>(
        section(blob, size, hs, 0u, AGES_HAIR_SECTION_POINTS, sizeof(ages_hair_point), h->point_count));
    v.curves = static_cast<const ages_hair_curve*>(
        section(blob, size, hs, 1u, AGES_HAIR_SECTION_CURVES, sizeof(ages_hair_curve), h->curve_count));
    v.interp = static_cast<const ages_hair_interp*>(
        section(blob, size, hs, 2u, AGES_HAIR_SECTION_INTERP, sizeof(ages_hair_interp), h->curve_count));
    v.guide_points = static_cast<const ages_hair_point*>(
        section(blob, size, hs, 3u, AGES_HAIR_SECTION_GUIDE_POINTS, sizeof(ages_hair_point), h->guide_point_count));
    v.guide_curves = static_cast<const ages_hair_curve*>(
        section(blob, size, hs, 4u, AGES_HAIR_SECTION_GUIDE_CURVES, sizeof(ages_hair_curve), h->guide_count));
    if (!v.points || !v.curves || !v.interp || !v.guide_points || !v.guide_curves) return AGES_ERR_CORRUPT_DATA;

    for (uint32_t i = 0u; i < h->curve_count; ++i) {
        const ages_hair_curve& c = v.curves[i];
        if (c.point_count < 2u || c.point_count > h->max_points_per_curve || c.first_point > h->point_count ||
            c.point_count > h->point_count - c.first_point || !finite_floats(&c.root_u, 3u)) {
            return AGES_ERR_CORRUPT_DATA;
        }
        const ages_hair_interp& in = v.interp[i];
        if (in.guide0 >= h->guide_count || in.guide1 >= h->guide_count ||
            !(in.weight0 >= 0.0f && in.weight0 <= 1.0f)) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    // The simulation relies on guide g owning points [g * ppg, (g + 1) * ppg).
    for (uint32_t g = 0u; g < h->guide_count; ++g) {
        const ages_hair_curve& c = v.guide_curves[g];
        if (c.point_count != ppg || c.first_point != g * ppg || !finite_floats(&c.root_u, 3u)) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    if (!points_ok(v.points, h->point_count) || !points_ok(v.guide_points, h->guide_point_count)) {
        return AGES_ERR_CORRUPT_DATA;
    }
    *out = v;
    return AGES_OK;
}

extern "C" ages_result hair_binding_open(const void* blob, uint64_t size, hair_binding_view* out)
{
    const ages_asset_header* a = nullptr;
    const ages_result r = open_asset(blob, size, AGES_ASSET_HAIR_BINDING, AGES_HAIR_BINDING_VERSION,
                                     sizeof(ages_hair_binding_header), ages::hair::kBindingSections, &a);
    if (r != AGES_OK) return r;
    const ages_hair_binding_header* h = reinterpret_cast<const ages_hair_binding_header*>(a + 1);
    if (h->section_count != ages::hair::kBindingSections || h->flags != 0u || h->curve_count == 0u ||
        h->curve_count > AGES_HAIR_MAX_CURVES || h->guide_count == 0u || h->guide_count > AGES_HAIR_MAX_GUIDES ||
        h->unique_vertex_count == 0u || h->unique_triangle_count == 0u ||
        h->unique_vertex_count > h->mesh_vertex_count) {
        return AGES_ERR_CORRUPT_DATA;
    }
    const uint64_t hs = sizeof(*h);
    hair_binding_view v;
    v.header = h;
    v.content_hash = a->content_hash;
    v.unique_vertices = static_cast<const uint32_t*>(
        section(blob, size, hs, 0u, AGES_HAIR_SECTION_UNIQUE_VERTS, sizeof(uint32_t), h->unique_vertex_count));
    v.triangles = static_cast<const ages_hair_triangle*>(
        section(blob, size, hs, 1u, AGES_HAIR_SECTION_UNIQUE_TRIS, sizeof(ages_hair_triangle), h->unique_triangle_count));
    v.roots = static_cast<const ages_hair_root*>(
        section(blob, size, hs, 2u, AGES_HAIR_SECTION_ROOTS, sizeof(ages_hair_root), h->curve_count));
    v.guide_roots = static_cast<const ages_hair_root*>(
        section(blob, size, hs, 3u, AGES_HAIR_SECTION_GUIDE_ROOTS, sizeof(ages_hair_root), h->guide_count));
    v.rest_vertices = static_cast<const ages_vec3*>(
        section(blob, size, hs, 4u, AGES_HAIR_SECTION_REST_VERTS, sizeof(ages_vec3), h->unique_vertex_count));
    if (!v.unique_vertices || !v.triangles || !v.roots || !v.guide_roots || !v.rest_vertices) {
        return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0u; i < h->unique_vertex_count; ++i) {
        if (v.unique_vertices[i] >= h->mesh_vertex_count) return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0u; i < h->unique_triangle_count; ++i) {
        const ages_hair_triangle& t = v.triangles[i];
        if (t.v0 >= h->unique_vertex_count || t.v1 >= h->unique_vertex_count || t.v2 >= h->unique_vertex_count) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    const ages_hair_root* lists[2] = {v.roots, v.guide_roots};
    const uint32_t counts[2] = {h->curve_count, h->guide_count};
    for (int l = 0; l < 2; ++l) {
        for (uint32_t i = 0u; i < counts[l]; ++i) {
            const ages_hair_root& root = lists[l][i];
            if (root.triangle >= h->unique_triangle_count || !finite_floats(&root.b1, 2u)) return AGES_ERR_CORRUPT_DATA;
        }
    }
    if (!finite_floats(&v.rest_vertices[0].x, (uint64_t)h->unique_vertex_count * 3u)) return AGES_ERR_CORRUPT_DATA;
    *out = v;
    return AGES_OK;
}
