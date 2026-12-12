// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Lattice tet mesher: the cells of a grid that lie in (or on) a closed triangle
// surface, five tetrahedra each with alternating parity so faces match.
#include "internal.hpp"
#include "view.hpp"

#include "fmath.hpp"

namespace ages {
namespace flesh {
namespace {

float axis_of(ages_vec3 v, uint32_t a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; }

} // namespace

ages_result tetrahedralize(Host host, const ages_flesh_tetrahedralize_desc& desc, const ages_view& out_positions,
                           uint32_t* out_vertex_count, const ages_view& out_tets, uint32_t* out_tet_count)
{
    if (desc.size < sizeof(desc) || desc.version != AGES_FLESH_DESC_VERSION || !out_vertex_count || !out_tet_count)
        return AGES_ERR_INVALID_ARG;
    *out_vertex_count = 0;
    *out_tet_count = 0;
    if (!view_ok(desc.positions, 12) || !view_ok(desc.indices, 4) || desc.positions.count < 4 ||
        desc.positions.count > 0x7FFFFFFFu || desc.indices.count < 12 || desc.indices.count % 3 ||
        desc.indices.count > 3u * 1000000u || !(desc.cell_size > 0.0f))
        return AGES_ERR_INVALID_ARG;

    const uint32_t nv = uint32_t(desc.positions.count), ni = uint32_t(desc.indices.count);
    Array<ages_vec3> x(host);
    Array<uint32_t> index(host);
    if (!x.resize(nv) || !index.resize(ni)) return AGES_ERR_OUT_OF_MEMORY;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (uint32_t i = 0; i < nv; ++i) {
        x[i] = read_at<ages_vec3>(desc.positions, i);
        if (!finite3(x[i])) return AGES_ERR_INVALID_ARG;
        for (uint32_t a = 0; a < 3; ++a) {
            lo[a] = __builtin_fminf(lo[a], axis_of(x[i], a));
            hi[a] = __builtin_fmaxf(hi[a], axis_of(x[i], a));
        }
    }
    for (uint32_t i = 0; i < ni; ++i) {
        index[i] = read_at<uint32_t>(desc.indices, i);
        if (index[i] >= nv) return AGES_ERR_INVALID_ARG;
    }

    const float cell = desc.cell_size;
    uint32_t count[3];
    uint64_t cells = 1;
    for (uint32_t a = 0; a < 3; ++a) {
        const float c = __builtin_ceilf((hi[a] - lo[a]) / cell - 1e-3f);
        if (!(c <= 1024.0f)) return AGES_ERR_INVALID_ARG; // cell size far too small
        count[a] = c < 1.0f ? 1u : uint32_t(c);
        cells *= count[a];
    }
    if (cells > 4u * 1024u * 1024u) return AGES_ERR_INVALID_ARG;

    Array<uint8_t> keep(host);
    if (!keep.resize(uint32_t(cells))) return AGES_ERR_OUT_OF_MEMORY;
    auto cell_index = [&](uint32_t i, uint32_t j, uint32_t k) { return (k * count[1] + j) * count[0] + i; };

    // Cells the surface passes through: triangle box and triangle plane both meet the cell.
    if (!(desc.flags & AGES_FLESH_TETMESH_INSIDE_ONLY)) {
        for (uint32_t t = 0; t < ni; t += 3) {
            const ages_vec3 a = x[index[t]], b = x[index[t + 1]], c = x[index[t + 2]];
            uint32_t from[3], to[3];
            for (uint32_t d = 0; d < 3; ++d) {
                const float mn = __builtin_fminf(axis_of(a, d), __builtin_fminf(axis_of(b, d), axis_of(c, d)));
                const float mx = __builtin_fmaxf(axis_of(a, d), __builtin_fmaxf(axis_of(b, d), axis_of(c, d)));
                const float f = (mn - lo[d]) / cell + 1e-3f, g = (mx - lo[d]) / cell - 1e-3f;
                from[d] = f > 0.0f ? uint32_t(f) : 0u;
                to[d] = g > 0.0f ? uint32_t(g) : 0u;
                if (from[d] >= count[d]) from[d] = count[d] - 1u;
                if (to[d] >= count[d]) to[d] = count[d] - 1u;
            }
            const ages_vec3 e1{b.x - a.x, b.y - a.y, b.z - a.z}, e2{c.x - a.x, c.y - a.y, c.z - a.z};
            const ages_vec3 n{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x};
            const float reach = 0.5f * cell * (fabsolute(n.x) + fabsolute(n.y) + fabsolute(n.z));
            for (uint32_t k = from[2]; k <= to[2]; ++k)
                for (uint32_t j = from[1]; j <= to[1]; ++j)
                    for (uint32_t i = from[0]; i <= to[0]; ++i) {
                        const float s = n.x * (lo[0] + (float(i) + 0.5f) * cell - a.x) +
                                        n.y * (lo[1] + (float(j) + 0.5f) * cell - a.y) +
                                        n.z * (lo[2] + (float(k) + 0.5f) * cell - a.z);
                        if (fabsolute(s) <= reach) keep[cell_index(i, j, k)] = 1;
                    }
        }
    }

    // Cells whose centre is inside: parity of crossings along +x, per (j,k) column.
    Array<float> hits(host);
    for (uint32_t k = 0; k < count[2]; ++k)
        for (uint32_t j = 0; j < count[1]; ++j) {
            // Slightly off centre, so a ray does not run along a shared edge.
            const float py = lo[1] + (float(j) + 0.5f) * cell + cell * 1.3e-4f;
            const float pz = lo[2] + (float(k) + 0.5f) * cell + cell * 0.7e-4f;
            hits.clear();
            for (uint32_t t = 0; t < ni; t += 3) {
                const ages_vec3 a = x[index[t]], b = x[index[t + 1]], c = x[index[t + 2]];
                const float d = (b.y - a.y) * (c.z - a.z) - (b.z - a.z) * (c.y - a.y);
                if (d == 0.0f) continue;
                const float u = ((py - a.y) * (c.z - a.z) - (pz - a.z) * (c.y - a.y)) / d;
                const float v = ((b.y - a.y) * (pz - a.z) - (b.z - a.z) * (py - a.y)) / d;
                if (u < 0.0f || v < 0.0f || u + v > 1.0f) continue;
                if (!hits.push(a.x + u * (b.x - a.x) + v * (c.x - a.x))) return AGES_ERR_OUT_OF_MEMORY;
            }
            for (uint32_t i = 0; i < count[0]; ++i) {
                const float px = lo[0] + (float(i) + 0.5f) * cell;
                uint32_t beyond = 0;
                for (float h : hits)
                    if (h > px) ++beyond;
                if (beyond & 1u) keep[cell_index(i, j, k)] = 1;
            }
        }

    // Number the grid nodes the kept cells use, then emit.
    const uint32_t nodes[3] = {count[0] + 1u, count[1] + 1u, count[2] + 1u};
    const uint64_t node_count = uint64_t(nodes[0]) * nodes[1] * nodes[2];
    if (node_count > 16u * 1024u * 1024u) return AGES_ERR_INVALID_ARG;
    Array<uint32_t> id(host);
    if (!id.resize(uint32_t(node_count))) return AGES_ERR_OUT_OF_MEMORY;
    auto node = [&](uint32_t i, uint32_t j, uint32_t k) { return (k * nodes[1] + j) * nodes[0] + i; };
    uint32_t vertices = 0, tets = 0;
    for (uint32_t k = 0; k < count[2]; ++k)
        for (uint32_t j = 0; j < count[1]; ++j)
            for (uint32_t i = 0; i < count[0]; ++i) {
                if (!keep[cell_index(i, j, k)]) continue;
                tets += 5u;
                for (uint32_t c = 0; c < 8; ++c) {
                    uint32_t& slot = id[node(i + (c & 1u), j + ((c >> 1) & 1u), k + (c >> 2))];
                    if (!slot) slot = ++vertices; // 1-based; 0 = unused
                }
                if (vertices > AGES_FLESH_MAX_VERTICES || tets > AGES_FLESH_MAX_TETS) return AGES_ERR_INVALID_ARG;
            }
    if (!tets) return AGES_FLESH_ERR_DEGENERATE_MESH;

    *out_vertex_count = vertices;
    *out_tet_count = tets;
    if (!out_positions.data || out_positions.count < vertices || out_positions.stride < 12 || !out_tets.data ||
        out_tets.count < tets || out_tets.stride < 16)
        return AGES_ERR_BUFFER_TOO_SMALL;

    for (uint32_t k = 0; k < nodes[2]; ++k)
        for (uint32_t j = 0; j < nodes[1]; ++j)
            for (uint32_t i = 0; i < nodes[0]; ++i) {
                const uint32_t slot = id[node(i, j, k)];
                if (!slot) continue;
                const ages_vec3 p{lo[0] + float(i) * cell, lo[1] + float(j) * cell, lo[2] + float(k) * cell};
                memcpy(static_cast<unsigned char*>(out_positions.data) + uint64_t(slot - 1u) * out_positions.stride, &p,
                       sizeof(p));
            }

    // Corners are numbered x | y<<1 | z<<2.
    static const uint8_t kSplit[2][5][4] = {
        {{0, 3, 5, 6}, {1, 0, 3, 5}, {2, 0, 6, 3}, {4, 0, 5, 6}, {7, 3, 6, 5}},
        {{1, 2, 4, 7}, {0, 1, 2, 4}, {3, 1, 7, 2}, {5, 1, 4, 7}, {6, 2, 7, 4}}};
    uint32_t written = 0;
    for (uint32_t k = 0; k < count[2]; ++k)
        for (uint32_t j = 0; j < count[1]; ++j)
            for (uint32_t i = 0; i < count[0]; ++i) {
                if (!keep[cell_index(i, j, k)]) continue;
                for (uint32_t t = 0; t < 5; ++t) {
                    uint32_t tet[4];
                    ages_vec3 p[4];
                    for (uint32_t v = 0; v < 4; ++v) {
                        const uint32_t c = kSplit[(i + j + k) & 1u][t][v];
                        const uint32_t gi = i + (c & 1u), gj = j + ((c >> 1) & 1u), gk = k + (c >> 2);
                        tet[v] = id[node(gi, gj, gk)] - 1u;
                        p[v] = {float(gi), float(gj), float(gk)};
                    }
                    const uint32_t order[4] = {0, 1, 2, 3};
                    if (mat3_det(tet_edges(p, order)) < 0.0f) {
                        const uint32_t swap = tet[2];
                        tet[2] = tet[3];
                        tet[3] = swap;
                    }
                    memcpy(static_cast<unsigned char*>(out_tets.data) + uint64_t(written++) * out_tets.stride, tet,
                           sizeof(tet));
                }
            }
    return AGES_OK;
}

} // namespace flesh
} // namespace ages
