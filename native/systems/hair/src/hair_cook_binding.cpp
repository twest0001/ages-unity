// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Binding cook (ours): closest point of the rest mesh for every strand and guide
// root, through a uniform grid with the same result as a brute-force search.
#include "ages/core/core.hpp"
#include "src/hair_blob.hpp"
#include "src/hair_cook.h"

namespace {

using namespace ages::dmath;
using ages::Array;
using ages::Host;
using ages::hair::align16;
using ages::hair::fnv1a;

constexpr uint32_t kNone = 0xFFFFFFFFu;

// Closest point of a triangle by Voronoi regions; returns the weights of b and c.
void closest_on_triangle(ages_vec3 p, ages_vec3 a, ages_vec3 b, ages_vec3 c, float* wb, float* wc)
{
    const ages_vec3 ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    *wb = 0.0f;
    *wc = 0.0f;
    if (d1 <= 0.0f && d2 <= 0.0f) return;
    const ages_vec3 bp = sub(p, b);
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) {
        *wb = 1.0f;
        return;
    }
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        *wb = d1 / (d1 - d3);
        return;
    }
    const ages_vec3 cp = sub(p, c);
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) {
        *wc = 1.0f;
        return;
    }
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        *wc = d2 / (d2 - d6);
        return;
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && d4 - d3 >= 0.0f && d5 - d6 >= 0.0f) {
        *wc = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        *wb = 1.0f - *wc;
        return;
    }
    const float denom = 1.0f / (va + vb + vc);
    *wb = vb * denom;
    *wc = vc * denom;
}

struct Grid {
    explicit Grid(const Host& host) : start(host), items(host) {}
    ages_vec3       origin;
    float           cell = 1.0f;
    int32_t         dims[3] = {1, 1, 1};
    Array<uint32_t> start, items;

    int32_t axis(float v, float lo, int32_t n) const
    {
        const float f = (v - lo) / cell;
        if (!(f > 0.0f)) return 0;
        return f >= (float)(n - 1) ? n - 1 : (int32_t)f;
    }
    void cell_of(ages_vec3 p, int32_t* out) const
    {
        out[0] = axis(p.x, origin.x, dims[0]);
        out[1] = axis(p.y, origin.y, dims[1]);
        out[2] = axis(p.z, origin.z, dims[2]);
    }
    uint32_t index(int32_t x, int32_t y, int32_t z) const { return (uint32_t)((z * dims[1] + y) * dims[0] + x); }
};

float minf(float a, float b) { return a < b ? a : b; }
float maxf(float a, float b) { return a > b ? a : b; }

// Fills the grid with the non-degenerate triangles. False when out of memory.
bool build(Grid& grid, const ages_hair_mesh_desc& mesh, const Array<uint32_t>& tris, ages_vec3 lo, ages_vec3 hi)
{
    uint32_t resolution = 1u;
    while ((uint64_t)resolution * resolution * resolution < tris.size() && resolution < 64u) resolution *= 2u;
    const ages_vec3 extent = sub(hi, lo);
    const float largest = maxf(extent.x, maxf(extent.y, extent.z));
    grid.origin = lo;

    for (;; resolution /= 2u) {
        grid.cell = largest > 0.0f ? largest / (float)resolution : 1.0f;
        const float e[3] = {extent.x, extent.y, extent.z};
        for (int k = 0; k < 3; ++k) {
            const int32_t n = (int32_t)(e[k] / grid.cell) + 1;
            grid.dims[k] = n > 65 ? 65 : n;
        }
        const uint32_t cells = (uint32_t)(grid.dims[0] * grid.dims[1] * grid.dims[2]);
        if (!grid.start.resize(cells + 1u)) return false;
        for (uint32_t i = 0u; i <= cells; ++i) grid.start[i] = 0u;

        // Pass 0 counts, pass 1 fills (start[c] is the running end, shifted back).
        uint64_t entries = 0u;
        for (int pass = 0; pass < 2; ++pass) {
            for (uint32_t t = 0u; t < tris.size(); ++t) {
                const uint32_t* ix = mesh.indices + tris[t] * 3u;
                const ages_vec3 a = mesh.positions[ix[0]], b = mesh.positions[ix[1]], c = mesh.positions[ix[2]];
                int32_t from[3], to[3];
                grid.cell_of(v3(minf(a.x, minf(b.x, c.x)), minf(a.y, minf(b.y, c.y)), minf(a.z, minf(b.z, c.z))), from);
                grid.cell_of(v3(maxf(a.x, maxf(b.x, c.x)), maxf(a.y, maxf(b.y, c.y)), maxf(a.z, maxf(b.z, c.z))), to);
                for (int32_t z = from[2]; z <= to[2]; ++z)
                    for (int32_t y = from[1]; y <= to[1]; ++y)
                        for (int32_t x = from[0]; x <= to[0]; ++x) {
                            const uint32_t cell = grid.index(x, y, z);
                            if (pass == 0) {
                                ++grid.start[cell + 1u];
                                ++entries;
                            } else {
                                grid.items[grid.start[cell]++] = tris[t];
                            }
                        }
                if (pass == 0 && entries > (1u << 25) && resolution > 1u) break;
            }
            if (pass == 0) {
                if (entries > (1u << 25) && resolution > 1u) break;
                if (entries > (1u << 28) || !grid.items.resize((uint32_t)entries)) return false;
                for (uint32_t i = 0u; i < cells; ++i) grid.start[i + 1u] += grid.start[i];
            }
        }
        if (entries <= (1u << 25) || resolution <= 1u) {
            for (uint32_t i = cells; i > 0u; --i) grid.start[i] = grid.start[i - 1u];
            grid.start[0] = 0u;
            return true;
        }
    }
}

struct Hit {
    uint32_t triangle;
    float    b1, b2, distance_sq;
};

Hit closest(const Grid& grid, const ages_hair_mesh_desc& mesh, ages_vec3 p)
{
    Hit best = {kNone, 0.0f, 0.0f, 3.402823466e38f};
    int32_t centre[3];
    grid.cell_of(p, centre);
    const int32_t rings = grid.dims[0] + grid.dims[1] + grid.dims[2];
    for (int32_t r = 0; r <= rings; ++r) {
        for (int32_t z = centre[2] - r; z <= centre[2] + r; ++z) {
            if (z < 0 || z >= grid.dims[2]) continue;
            for (int32_t y = centre[1] - r; y <= centre[1] + r; ++y) {
                if (y < 0 || y >= grid.dims[1]) continue;
                for (int32_t x = centre[0] - r; x <= centre[0] + r; ++x) {
                    if (x < 0 || x >= grid.dims[0]) continue;
                    const bool shell = x == centre[0] - r || x == centre[0] + r || y == centre[1] - r ||
                                       y == centre[1] + r || z == centre[2] - r || z == centre[2] + r;
                    if (!shell) continue;
                    const uint32_t cell = grid.index(x, y, z);
                    for (uint32_t i = grid.start[cell]; i < grid.start[cell + 1u]; ++i) {
                        const uint32_t t = grid.items[i];
                        const uint32_t* ix = mesh.indices + t * 3u;
                        const ages_vec3 a = mesh.positions[ix[0]], b = mesh.positions[ix[1]], c = mesh.positions[ix[2]];
                        float b1, b2;
                        closest_on_triangle(p, a, b, c, &b1, &b2);
                        const ages_vec3 q = add(a, add(scale(sub(b, a), b1), scale(sub(c, a), b2)));
                        const float d = distance_sq(p, q);
                        if (d < best.distance_sq || (d == best.distance_sq && t < best.triangle)) {
                            best = {t, b1, b2, d};
                        }
                    }
                }
            }
        }
        // Every cell not visited yet is at least r cells away.
        const float reach = (float)r * grid.cell;
        if (best.triangle != kNone && best.distance_sq < reach * reach) break;
    }
    return best;
}

bool finite3(ages_vec3 v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

} // namespace

extern "C" ages_result hair_cook_binding(const ages_host_api* api, const hair_groom_view* groom,
                                         const ages_hair_mesh_desc* mesh, const ages_hair_binding_settings* settings,
                                         const ages_writer* out)
{
    const Host host(api);
    const ages_hair_mesh_desc& m = *mesh;
    if (!m.positions || !m.indices || m.vertex_count < 3u || m.index_count < 3u || m.index_count % 3u ||
        m.index_count / 3u > (1u << 24) || !(settings->max_distance_m >= 0.0f)) {
        return AGES_ERR_INVALID_ARG;
    }
    ages_vec3 lo = v3(3.0e38f, 3.0e38f, 3.0e38f), hi = v3(-3.0e38f, -3.0e38f, -3.0e38f);
    for (uint32_t i = 0u; i < m.vertex_count; ++i) {
        const ages_vec3 p = m.positions[i];
        if (!finite3(p)) return AGES_HAIR_ERR_BAD_CURVES;
        lo = v3(minf(lo.x, p.x), minf(lo.y, p.y), minf(lo.z, p.z));
        hi = v3(maxf(hi.x, p.x), maxf(hi.y, p.y), maxf(hi.z, p.z));
    }
    Array<uint32_t> tris(host);
    for (uint32_t t = 0u; t < m.index_count / 3u; ++t) {
        const uint32_t* ix = m.indices + t * 3u;
        if (ix[0] >= m.vertex_count || ix[1] >= m.vertex_count || ix[2] >= m.vertex_count) return AGES_ERR_INVALID_ARG;
        const ages_vec3 a = m.positions[ix[0]];
        const ages_vec3 n = cross(sub(m.positions[ix[1]], a), sub(m.positions[ix[2]], a));
        if (length_sq(n) > 0.0f && !tris.push(t)) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (tris.empty()) {
        host.logf(AGES_LOG_ERROR, "hair", "binding: the mesh has no triangle with an area");
        return AGES_HAIR_ERR_BAD_CURVES;
    }
    Grid grid(host);
    if (!build(grid, m, tris, lo, hi)) return AGES_ERR_OUT_OF_MEMORY;

    const ages_hair_groom_header& g = *groom->header;
    Array<uint32_t> triangle_map(host), vertex_map(host), unique_vertices(host);
    Array<ages_hair_triangle> unique_triangles(host);
    Array<ages_hair_root> roots(host), guide_roots(host);
    Array<ages_vec3> rest(host);
    if (!triangle_map.resize(m.index_count / 3u) || !vertex_map.resize(m.vertex_count) ||
        !roots.resize(g.curve_count) || !guide_roots.resize(g.guide_count)) {
        return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t i = 0u; i < triangle_map.size(); ++i) triangle_map[i] = kNone;
    for (uint32_t i = 0u; i < vertex_map.size(); ++i) vertex_map[i] = kNone;

    const float limit = settings->max_distance_m / host.space().meters_per_unit;
    float worst = 0.0f;
    const uint32_t total_roots = g.curve_count + g.guide_count;
    for (uint32_t i = 0u; i < total_roots; ++i) {
        const bool guide = i >= g.curve_count;
        const ages_hair_point& p = guide ? groom->guide_points[groom->guide_curves[i - g.curve_count].first_point]
                                         : groom->points[groom->curves[i].first_point];
        const Hit hit = closest(grid, m, v3(p.pos[0], p.pos[1], p.pos[2]));
        if (hit.triangle == kNone) return AGES_ERR_INTERNAL;
        worst = maxf(worst, sqrt(hit.distance_sq));
        if (triangle_map[hit.triangle] == kNone) {
            const uint32_t* ix = m.indices + hit.triangle * 3u;
            uint32_t v[3];
            for (int k = 0; k < 3; ++k) {
                if (vertex_map[ix[k]] == kNone) {
                    vertex_map[ix[k]] = unique_vertices.size();
                    if (!unique_vertices.push(ix[k]) || !rest.push(m.positions[ix[k]])) return AGES_ERR_OUT_OF_MEMORY;
                }
                v[k] = vertex_map[ix[k]];
            }
            triangle_map[hit.triangle] = unique_triangles.size();
            if (!unique_triangles.push(ages_hair_triangle{v[0], v[1], v[2], 0u})) return AGES_ERR_OUT_OF_MEMORY;
        }
        const ages_hair_root root = {triangle_map[hit.triangle], hit.b1, hit.b2, 0u};
        if (guide) guide_roots[i - g.curve_count] = root;
        else roots[i] = root;
    }
    if (limit > 0.0f && worst > limit) {
        host.logf(AGES_LOG_ERROR, "hair", "binding: a root is %.4f units from the mesh (limit %.4f)", (double)worst,
                  (double)limit);
        return AGES_HAIR_ERR_BAD_CURVES;
    }

    ages_hair_binding_header header = {};
    header.section_count = ages::hair::kBindingSections;
    header.curve_count = g.curve_count;
    header.guide_count = g.guide_count;
    header.unique_vertex_count = unique_vertices.size();
    header.unique_triangle_count = unique_triangles.size();
    header.mesh_vertex_count = m.vertex_count;
    header.mesh_index_count = m.index_count;
    header.groom_hash = groom->content_hash;
    header.mesh_hash = fnv1a(m.indices, (uint64_t)m.index_count * sizeof(uint32_t));

    const void* data[5] = {unique_vertices.data(), unique_triangles.data(), roots.data(), guide_roots.data(),
                           rest.data()};
    ages_hair_section sections[5] = {
        {AGES_HAIR_SECTION_UNIQUE_VERTS, sizeof(uint32_t), 0u, unique_vertices.size()},
        {AGES_HAIR_SECTION_UNIQUE_TRIS, sizeof(ages_hair_triangle), 0u, unique_triangles.size()},
        {AGES_HAIR_SECTION_ROOTS, sizeof(ages_hair_root), 0u, roots.size()},
        {AGES_HAIR_SECTION_GUIDE_ROOTS, sizeof(ages_hair_root), 0u, guide_roots.size()},
        {AGES_HAIR_SECTION_REST_VERTS, sizeof(ages_vec3), 0u, rest.size()},
    };
    uint64_t total = align16(sizeof(ages_asset_header) + sizeof(header) + sizeof(sections));
    for (int i = 0; i < 5; ++i) {
        sections[i].offset = total;
        total = align16(total + sections[i].count * sections[i].stride);
    }
    if (total > 0xFFFFFFFFull) return AGES_ERR_UNSUPPORTED;
    Array<uint8_t> blob(host);
    if (!blob.resize((uint32_t)total)) return AGES_ERR_OUT_OF_MEMORY;
    uint8_t* bytes = blob.data();
    memcpy(bytes + sizeof(ages_asset_header), &header, sizeof(header));
    memcpy(bytes + sizeof(ages_asset_header) + sizeof(header), sections, sizeof(sections));
    for (int i = 0; i < 5; ++i) memcpy(bytes + sections[i].offset, data[i], sections[i].count * sections[i].stride);

    ages_asset_header asset = {};
    asset.magic = AGES_ASSET_HAIR_BINDING;
    asset.version = AGES_HAIR_BINDING_VERSION;
    asset.total_size = total;
    asset.content_hash = fnv1a(bytes + sizeof(asset), total - sizeof(asset));
    memcpy(bytes, &asset, sizeof(asset));
    return out->write(out->user, bytes, total);
}
