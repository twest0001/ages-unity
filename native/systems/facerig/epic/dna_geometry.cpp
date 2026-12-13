// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/Private/dna/DNA.h (RawMesh, RawGeometry; file layout only)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The geometry layer of a .dna file: one mesh at a time, converted into the
// host's space for a GPU mesh (see ages_facerig.h, dna_mesh_info). The file is
// scanned once to find the mesh's arrays; they are read in place.
//
// Mesh layout: positions (xs, ys, zs), texture coordinates (us, vs), normals
// (xs, ys, zs), vertex layouts (position, uv, normal index arrays), faces (each
// a list of layout indices), u16 max influences, skin weights per position
// (weights, joint indices), blend shape targets (deltas xs ys zs, position
// indices, u16 channel). 2.1 meshes start with the absolute offset of the next
// mesh; later ones with their size.

#include <math.h>

#include "ages/core/core.hpp"
#include "dna_format.hpp"

namespace ages {
namespace facerig {
namespace {

using dna::Cursor;

struct Span {
    uint64_t at = 0;  // first element
    uint32_t count = 0;
};

struct MeshView {
    dna::Layout layout;
    dna::Descriptor descriptor;
    uint32_t mesh_count = 0, joint_count = 0, lod = AGES_FACERIG_MAX_LODS;
    uint64_t name_at = 0;
    uint32_t name_length = 0;
    Span px, py, pz, u, v, nx, ny, nz, lp, lu, ln;
    uint64_t faces_at = 0;
    uint32_t face_count = 0;
    uint32_t skin_count = 0;
    uint64_t skin_at = 0;
    uint32_t target_count = 0;
    uint64_t targets_at = 0;
    uint64_t end = 0;
};

Span span(Cursor& c, uint32_t bytes)
{
    Span s;
    s.count = c.count(bytes);
    s.at = c.at;
    c.skip(uint64_t(s.count) * bytes);
    return s;
}

// Definition: mesh names, the mesh LOD mapping and the joint count.
bool read_definition(Cursor& c, MeshView& m, uint32_t mesh)
{
    c.seek(m.layout.defn);
    c.skip_lod_mapping();
    c.skip_lod_mapping();
    c.skip_lod_mapping();
    // Mesh LOD mapping: the first LOD whose row lists the mesh.
    const uint32_t lods = c.count(2);
    const uint64_t lods_at = c.at;
    c.skip(uint64_t(lods) * 2u);
    const uint32_t rows = c.count(4);
    uint64_t row_at[AGES_FACERIG_MAX_LODS + 1] = {};
    uint32_t row_n[AGES_FACERIG_MAX_LODS + 1] = {};
    for (uint32_t r = 0; r < rows && c.ok; ++r) {
        const uint32_t n = c.count(2);
        if (r <= AGES_FACERIG_MAX_LODS) {
            row_at[r] = c.at;
            row_n[r] = n;
        }
        c.skip(uint64_t(n) * 2u);
    }
    if (!c.ok) return false;
    for (uint32_t l = 0; l < lods && l < AGES_FACERIG_MAX_LODS && m.lod == AGES_FACERIG_MAX_LODS; ++l) {
        const uint32_t row = uint32_t(c.p[lods_at + 2u * l] << 8 | c.p[lods_at + 2u * l + 1]);
        if (row >= rows || row > AGES_FACERIG_MAX_LODS) return false;
        for (uint32_t i = 0; i < row_n[row]; ++i)
            if (uint32_t(c.p[row_at[row] + 2u * i] << 8 | c.p[row_at[row] + 2u * i + 1]) == mesh) m.lod = l;
    }
    c.skip_strings();  // GUI
    c.skip_strings();  // raw
    m.joint_count = c.count(4);
    for (uint32_t i = 0; i < m.joint_count && c.ok; ++i) c.skip_string();
    c.skip_strings();  // channels
    c.skip_strings();  // maps
    const uint32_t meshes = c.count(4);
    for (uint32_t i = 0; i < meshes && c.ok; ++i) {
        const uint32_t n = c.count(1);
        if (i == mesh) {
            m.name_at = c.at;
            m.name_length = n;
        }
        c.skip(n);
    }
    return c.ok;
}

ages_result find_mesh(Cursor& c, uint32_t mesh, MeshView& m)
{
    ages_result res = dna::locate(c, m.layout);
    if (res != AGES_OK) return res;
    if (!dna::read_descriptor(c, m.layout, m.descriptor)) return AGES_ERR_CORRUPT_DATA;
    if (!m.layout.geom) return AGES_ERR_NOT_FOUND;
    if (!read_definition(c, m, mesh)) return AGES_ERR_CORRUPT_DATA;
    const bool v21 = m.layout.version == dna::kVersion21;
    const uint64_t layer_end = v21 ? c.size : m.layout.geom_end;
    c.seek(m.layout.geom);
    m.mesh_count = c.count(4);
    if (!c.ok) return AGES_ERR_CORRUPT_DATA;
    if (mesh >= m.mesh_count) return AGES_ERR_NOT_FOUND;
    for (uint32_t i = 0;; ++i) {
        const uint32_t word = c.u32();
        const uint64_t base = c.at;
        const uint64_t end = v21 ? uint64_t(word) : base + word;
        if (!c.ok || end < base || end > layer_end) return AGES_ERR_CORRUPT_DATA;
        if (i < mesh) {
            c.seek(end);
            continue;
        }
        m.end = end;
        break;
    }
    m.px = span(c, 4);
    m.py = span(c, 4);
    m.pz = span(c, 4);
    m.u = span(c, 4);
    m.v = span(c, 4);
    m.nx = span(c, 4);
    m.ny = span(c, 4);
    m.nz = span(c, 4);
    m.lp = span(c, 4);
    m.lu = span(c, 4);
    m.ln = span(c, 4);
    m.face_count = c.count(4);
    m.faces_at = c.at;
    for (uint32_t f = 0; f < m.face_count && c.ok; ++f) c.skip_array(4);
    c.u16();  // max influences
    m.skin_count = c.count(8);
    m.skin_at = c.at;
    for (uint32_t i = 0; i < m.skin_count && c.ok; ++i) {
        c.skip_array(4);
        c.skip_array(2);
    }
    m.target_count = c.count(4 * 4 + 2);
    m.targets_at = c.at;
    if (!c.ok || c.at > m.end) return AGES_ERR_CORRUPT_DATA;
    const uint32_t positions = m.px.count;
    if (m.py.count != positions || m.pz.count != positions || m.v.count != m.u.count || m.ny.count != m.nx.count ||
        m.nz.count != m.nx.count || m.lu.count != m.lp.count || m.ln.count != m.lp.count ||
        (m.skin_count && m.skin_count != positions))
        return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
float bef(const uint8_t* p)
{
    const uint32_t u = be32(p);
    float f;
    memcpy(&f, &u, 4);
    return f;
}
uint32_t at32(const Cursor& c, const Span& s, uint32_t i) { return be32(c.p + s.at + 4u * i); }
float atf(const Cursor& c, const Span& s, uint32_t i) { return bef(c.p + s.at + 4u * i); }
bool finite(float f) { return f - f == 0.0f; }

// Validates the indices and counts the output; fills `info`.
ages_result measure(Cursor& c, const MeshView& m, const Host& host, ages_facerig_dna_mesh_info* info,
                    Array<uint32_t>* layouts_of_position, Array<uint32_t>* first_of_position)
{
    const uint32_t positions = m.px.count, layouts = m.lp.count;
    for (uint32_t i = 0; i < layouts; ++i)
        if (at32(c, m.lp, i) >= positions || (m.u.count ? at32(c, m.lu, i) >= m.u.count : at32(c, m.lu, i) != 0) ||
            (m.nx.count ? at32(c, m.ln, i) >= m.nx.count : at32(c, m.ln, i) != 0))
            return AGES_ERR_CORRUPT_DATA;
    // Layouts per position (CSR), for spreading position deltas over vertices.
    Array<uint32_t> first(host, AGES_MEM_TEMP), list(host, AGES_MEM_TEMP);
    if (!first.resize(positions + 1u) || !list.resize(layouts)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < layouts; ++i) ++first[at32(c, m.lp, i) + 1u];
    for (uint32_t p = 0; p < positions; ++p) first[p + 1] += first[p];
    {
        Array<uint32_t> fill(host, AGES_MEM_TEMP);
        if (!fill.resize(positions)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < layouts; ++i) {
            const uint32_t p = at32(c, m.lp, i);
            list[first[p] + fill[p]++] = i;
        }
    }
    uint64_t triangles = 0;
    Cursor f = c;
    f.seek(m.faces_at);
    for (uint32_t i = 0; i < m.face_count; ++i) {
        const uint32_t n = f.count(4);
        for (uint32_t k = 0; k < n && f.ok; ++k)
            if (f.u32() >= layouts) return AGES_ERR_CORRUPT_DATA;
        if (n >= 3) triangles += n - 2u;
    }
    Cursor s = c;
    s.seek(m.skin_at);
    for (uint32_t i = 0; i < m.skin_count && s.ok; ++i) {
        const uint32_t n = s.count(4);
        s.skip(uint64_t(n) * 4u);
        if (s.count(2) != n) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t k = 0; k < n && s.ok; ++k)
            if (s.u16() >= m.joint_count) return AGES_ERR_CORRUPT_DATA;
    }
    uint64_t deltas = 0;
    Cursor t = c;
    t.seek(m.targets_at);
    for (uint32_t i = 0; i < m.target_count && t.ok; ++i) {
        const Span dx = span(t, 4), dy = span(t, 4), dz = span(t, 4), vi = span(t, 4);
        t.u16();
        if (!t.ok || dy.count != dx.count || dz.count != dx.count || vi.count != dx.count) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t k = 0; k < vi.count; ++k) {
            const uint32_t p = at32(t, vi, k);
            if (p >= positions) return AGES_ERR_CORRUPT_DATA;
            deltas += first[p + 1] - first[p];
        }
    }
    if (!f.ok || !s.ok || !t.ok || t.at > m.end) return AGES_ERR_CORRUPT_DATA;
    if (triangles > 0x7FFFFFFFu / 3u || deltas > 0x7FFFFFFFu) return AGES_ERR_UNSUPPORTED;

    if (info) {
        memset(info, 0, sizeof(*info));
        info->size = sizeof(*info);
        info->version = AGES_FACERIG_DNA_MESH_VERSION;
        info->mesh_count = m.mesh_count;
        info->vertex_count = layouts;
        info->triangle_count = uint32_t(triangles);
        info->target_count = m.target_count;
        info->delta_count = uint32_t(deltas);
        info->lod = m.lod;
        info->skinned = m.skin_count ? 1u : 0u;
        info->joint_count = m.joint_count;
        const uint32_t n = m.name_length < sizeof(info->name) - 1u ? m.name_length : uint32_t(sizeof(info->name) - 1u);
        if (n) memcpy(info->name, c.p + m.name_at, n);
    }
    if (layouts_of_position) layouts_of_position->swap(list);
    if (first_of_position) first_of_position->swap(first);
    return AGES_OK;
}

}  // namespace
}  // namespace facerig
}  // namespace ages

using namespace ages::facerig;

ages_result ages_facerig_epic_dna_mesh_info(const ages_host_api* host, const void* bytes, uint64_t byte_count,
                                            uint32_t mesh, ages_facerig_dna_mesh_info* out)
{
    if (!host || !bytes || !out) return AGES_ERR_INVALID_ARG;
    dna::Cursor c(bytes, byte_count);
    MeshView m;
    const ages_result res = find_mesh(c, mesh, m);
    if (res != AGES_OK) return res;
    return measure(c, m, ages::Host(host), out, nullptr, nullptr);
}

ages_result ages_facerig_epic_dna_mesh_read(const ages_host_api* host, const void* bytes, uint64_t byte_count,
                                            uint32_t mesh, ages_facerig_dna_mesh* out)
{
    if (!host || !bytes || !out) return AGES_ERR_INVALID_ARG;
    const ages::Host h(host);
    dna::Cursor c(bytes, byte_count);
    MeshView m;
    ages_result res = find_mesh(c, mesh, m);
    if (res != AGES_OK) return res;
    ages_facerig_dna_mesh_info info;
    ages::Array<uint32_t> list(h, AGES_MEM_TEMP), first(h, AGES_MEM_TEMP);
    if ((res = measure(c, m, h, &info, &list, &first)) != AGES_OK) return res;
    if (out->vertex_count != info.vertex_count || out->triangle_count != info.triangle_count ||
        out->target_count != info.target_count || out->delta_count != info.delta_count)
        return AGES_ERR_INVALID_ARG;

    ages_facerig_epic_basis b;
    res = ages_facerig_epic_basis_init(&h.space(), m.descriptor.axis[0], m.descriptor.axis[1], m.descriptor.axis[2],
                                       m.descriptor.translation_unit == dna::kUnitCm, m.descriptor.rotation_unit != 0,
                                       m.descriptor.sequence, m.descriptor.sign, &b);
    if (res != AGES_OK) return res == AGES_ERR_CORRUPT_DATA ? AGES_ERR_UNSUPPORTED : res;
    auto point = [&b](float x, float y, float z, float scale, float* o) {
        o[0] = (b.m[0] * x + b.m[3] * y + b.m[6] * z) * scale;
        o[1] = (b.m[1] * x + b.m[4] * y + b.m[7] * z) * scale;
        o[2] = (b.m[2] * x + b.m[5] * y + b.m[8] * z) * scale;
    };
    const uint32_t layouts = info.vertex_count;
    for (uint32_t i = 0; i < layouts; ++i) {
        const uint32_t p = at32(c, m.lp, i);
        if (out->positions) point(atf(c, m.px, p), atf(c, m.py, p), atf(c, m.pz, p), b.unit_scale, out->positions + 3u * i);
        if (out->normals) {
            float* n = out->normals + 3u * i;
            if (m.nx.count) {
                const uint32_t k = at32(c, m.ln, i);
                point(atf(c, m.nx, k), atf(c, m.ny, k), atf(c, m.nz, k), 1.0f, n);
                const float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (len > 0.0f && finite(len)) {
                    n[0] /= len;
                    n[1] /= len;
                    n[2] /= len;
                } else {
                    n[0] = n[1] = n[2] = 0.0f;
                }
            } else {
                n[0] = n[1] = n[2] = 0.0f;
            }
        }
        if (out->uvs) {
            const uint32_t k = m.u.count ? at32(c, m.lu, i) : 0u;
            out->uvs[2u * i] = m.u.count ? atf(c, m.u, k) : 0.0f;
            out->uvs[2u * i + 1u] = m.u.count ? atf(c, m.v, k) : 0.0f;
        }
    }

    // Fans; a mirroring basis reverses the winding, as does a clockwise file.
    if (out->triangles) {
        const bool flip = (b.det < 0.0f) != (m.descriptor.winding_cw != 0);
        Cursor f = c;
        f.seek(m.faces_at);
        uint32_t* t = out->triangles;
        for (uint32_t i = 0; i < m.face_count; ++i) {
            const uint32_t n = f.count(4);
            const uint64_t at = f.at;
            f.skip(uint64_t(n) * 4u);
            if (n < 3) continue;
            const uint32_t a = be32(c.p + at);
            for (uint32_t k = 1; k + 1 < n; ++k) {
                const uint32_t p1 = be32(c.p + at + 4u * k), p2 = be32(c.p + at + 4u * (k + 1u));
                *t++ = a;
                *t++ = flip ? p2 : p1;
                *t++ = flip ? p1 : p2;
            }
        }
    }

    // Skinning: the strongest joints of the vertex's position, renormalised.
    if (out->bone_indices || out->bone_weights) {
        const uint32_t K = AGES_FACERIG_DNA_MAX_INFLUENCES;
        ages::Array<uint16_t> pj(h, AGES_MEM_TEMP);
        ages::Array<float> pw(h, AGES_MEM_TEMP);
        if (!pj.resize(m.px.count * K) || !pw.resize(m.px.count * K)) return AGES_ERR_OUT_OF_MEMORY;
        Cursor s = c;
        s.seek(m.skin_at);
        for (uint32_t p = 0; p < m.skin_count; ++p) {
            const uint32_t n = s.count(4);
            const uint64_t w_at = s.at;
            s.skip(uint64_t(n) * 4u);
            s.count(2);
            const uint64_t j_at = s.at;
            s.skip(uint64_t(n) * 2u);
            float best_w[K] = {};
            uint16_t best_j[K] = {};
            for (uint32_t k = 0; k < n; ++k) {
                float w = bef(c.p + w_at + 4u * k);
                if (!(w > 0.0f) || !finite(w)) continue;
                uint16_t j = uint16_t((c.p[j_at + 2u * k] << 8) | c.p[j_at + 2u * k + 1]);
                for (uint32_t slot = 0; slot < K; ++slot)
                    if (w > best_w[slot]) {
                        const float tw = best_w[slot];
                        const uint16_t tj = best_j[slot];
                        best_w[slot] = w;
                        best_j[slot] = j;
                        w = tw;
                        j = tj;
                    }
            }
            const float sum = best_w[0] + best_w[1] + best_w[2] + best_w[3];
            for (uint32_t k = 0; k < K; ++k) {
                pj[p * K + k] = best_j[k];
                pw[p * K + k] = sum > 0.0f ? best_w[k] / sum : 0.0f;
            }
        }
        for (uint32_t i = 0; i < layouts; ++i) {
            const uint32_t p = at32(c, m.lp, i);
            if (out->bone_indices) memcpy(out->bone_indices + K * i, pj.data() + K * p, K * sizeof(uint16_t));
            if (out->bone_weights) memcpy(out->bone_weights + K * i, pw.data() + K * p, K * sizeof(float));
        }
    }

    // Targets: each position delta goes to every vertex on that position.
    if (out->target_channels || out->target_delta_counts || out->delta_vertices || out->deltas) {
        Cursor t = c;
        t.seek(m.targets_at);
        uint32_t written = 0;
        for (uint32_t i = 0; i < m.target_count; ++i) {
            const Span dx = span(t, 4), dy = span(t, 4), dz = span(t, 4), vi = span(t, 4);
            const uint16_t channel = t.u16();
            const uint32_t start = written;
            for (uint32_t k = 0; k < vi.count; ++k) {
                const uint32_t p = at32(c, vi, k);
                float d[3];
                point(atf(c, dx, k), atf(c, dy, k), atf(c, dz, k), b.unit_scale, d);
                for (uint32_t e = first[p]; e < first[p + 1]; ++e, ++written) {
                    if (out->delta_vertices) out->delta_vertices[written] = list[e];
                    if (out->deltas) memcpy(out->deltas + 3u * written, d, sizeof(d));
                }
            }
            if (out->target_channels) out->target_channels[i] = channel;
            if (out->target_delta_counts) out->target_delta_counts[i] = written - start;
        }
    }
    return c.ok ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}
