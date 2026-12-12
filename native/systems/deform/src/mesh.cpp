// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Checks a host mesh, copies it and builds every GPU stream its data allows.
// Duplicate vertices and neighbours are welded by exact position.

#include <stdlib.h>
#include <string.h>

#include "ages/epic/ages_deform_epic.h"

namespace ages {
namespace deform {

void Mesh::init(Host host)
{
    id = 0;
    memset(counts, 0, sizeof counts);
    index_count = influences = morph_count = duplicate_count = users = 0;
    for (MeshStream& s : streams) {
        s.bytes.init(host, AGES_MEM_STATE);
        s.stride = s.count = 0;
    }
}

void Mesh::reset()
{
    for (MeshStream& s : streams) {
        s.bytes.reset();
        s.stride = s.count = 0;
    }
}

namespace {

constexpr uint32_t kMaxMorphDeltas = 16u * 1024u * 1024u;
constexpr uint32_t kMaxDuplicatesListed = 64;  // per vertex

bool finite(const float* v, uint64_t count)
{
    for (uint64_t i = 0; i < count; ++i)
        if (!(v[i] - v[i] == 0.0f)) return false;
    return true;
}

bool valid(const ages_deform_mesh_desc& d)
{
    const uint32_t n = d.vertex_count;
    if (!n || n > AGES_DEFORM_MAX_VERTICES || !d.positions || d.index_count % 3) return false;
    if (d.index_count > AGES_DEFORM_MAX_VERTICES * 8u || (d.index_count && !d.indices)) return false;
    if (d.uv_channel_count > 4 || (d.uv_channel_count && !d.uvs)) return false;
    if (d.bone_count > AGES_DEFORM_MAX_BONES || d.influences_per_vertex > AGES_DEFORM_MAX_INFLUENCES) return false;
    if (d.morph_count > AGES_DEFORM_MAX_MORPHS || (d.morph_count && !d.morphs)) return false;
    if (!finite(&d.positions[0].x, uint64_t(n) * 3)) return false;
    if (d.normals && !finite(&d.normals[0].x, uint64_t(n) * 3)) return false;
    if (d.tangents && !finite(d.tangents, uint64_t(n) * 4)) return false;
    if (d.uvs && !finite(d.uvs, uint64_t(n) * 2 * d.uv_channel_count)) return false;
    for (uint32_t i = 0; i < d.index_count; ++i)
        if (d.indices[i] >= n) return false;
    if (d.influences_per_vertex) {
        if (!d.bone_count || !d.bone_indices || !d.bone_weights) return false;
        const uint64_t total = uint64_t(n) * d.influences_per_vertex;
        if (!finite(d.bone_weights, total)) return false;
        for (uint64_t i = 0; i < total; ++i)
            if (d.bone_indices[i] >= d.bone_count) return false;
    }
    uint64_t deltas = 0;
    for (uint32_t m = 0; m < d.morph_count; ++m) {
        const ages_deform_morph& morph = d.morphs[m];
        deltas += morph.delta_count;
        if (deltas > kMaxMorphDeltas) return false;
        if (!morph.delta_count) continue;
        if (!morph.vertex_indices || !morph.position_deltas) return false;
        for (uint32_t i = 0; i < morph.delta_count; ++i)
            if (morph.vertex_indices[i] >= n) return false;
        if (!finite(&morph.position_deltas[0].x, uint64_t(morph.delta_count) * 3)) return false;
        if (morph.normal_deltas && !finite(&morph.normal_deltas[0].x, uint64_t(morph.delta_count) * 3)) return false;
    }
    return true;
}

// Zeroed storage of `count` elements, or null.
uint8_t* make(Mesh& mesh, int32_t stream, uint32_t stride, uint32_t count)
{
    MeshStream& s = mesh.streams[stream];
    if (!s.bytes.resize(stride * count)) return nullptr;
    s.stride = stride;
    s.count = count;
    return s.bytes.data();
}

bool copy_stream(Mesh& mesh, int32_t stream, uint32_t stride, uint32_t count, const void* from)
{
    if (!count) return true;
    uint8_t* to = make(mesh, stream, stride, count);
    if (to) memcpy(to, from, size_t(stride) * count);
    return to != nullptr;
}

struct Point {
    float x, y, z;
    uint32_t index;
};
int compare_points(const void* a, const void* b)
{
    const Point& l = *static_cast<const Point*>(a);
    const Point& r = *static_cast<const Point*>(b);
    if (l.x != r.x) return l.x < r.x ? -1 : 1;
    if (l.y != r.y) return l.y < r.y ? -1 : 1;
    if (l.z != r.z) return l.z < r.z ? -1 : 1;
    return l.index < r.index ? -1 : (l.index > r.index ? 1 : 0);
}

// rep[v], and the {length, start} / list streams of the other vertices at v.
bool weld(Host host, const ages_deform_mesh_desc& d, Mesh& mesh, Array<uint32_t>& rep)
{
    const uint32_t n = d.vertex_count;
    Array<Point> points(host, AGES_MEM_TEMP);
    Array<uint32_t> others(host, AGES_MEM_TEMP);
    if (!points.resize(n) || !rep.resize(n)) return false;
    for (uint32_t v = 0; v < n; ++v) points[v] = Point{d.positions[v].x, d.positions[v].y, d.positions[v].z, v};
    qsort(points.data(), n, sizeof(Point), compare_points);
    uint32_t* ranges = reinterpret_cast<uint32_t*>(make(mesh, AGES_DEFORM_STREAM_DUP_RANGES, 8, n));
    if (!ranges) return false;
    for (uint32_t first = 0; first < n;) {
        uint32_t end = first + 1;
        while (end < n && points[end].x == points[first].x && points[end].y == points[first].y &&
               points[end].z == points[first].z)
            ++end;
        for (uint32_t i = first; i < end; ++i) {
            const uint32_t v = points[i].index;
            rep[v] = points[first].index;
            ranges[v * 2 + 1] = others.size();
            uint32_t listed = 0;
            for (uint32_t j = first; j < end && listed < kMaxDuplicatesListed; ++j) {
                if (j == i) continue;
                if (!others.push(points[j].index)) return false;
                ++listed;
            }
            ranges[v * 2] = listed;
        }
        first = end;
    }
    mesh.duplicate_count = others.size();
    uint8_t* to = make(mesh, AGES_DEFORM_STREAM_DUPS, 4, others.size() ? others.size() : 1);
    if (!to) return false;
    if (others.size()) memcpy(to, others.data(), size_t(others.size()) * 4);
    return true;
}

bool build_morphs(Host host, const ages_deform_mesh_desc& d, Mesh& mesh)
{
    const uint32_t n = d.vertex_count;
    Array<uint32_t> at(host, AGES_MEM_TEMP);
    uint32_t* ranges = reinterpret_cast<uint32_t*>(make(mesh, AGES_DEFORM_STREAM_MORPH_RANGES, 8, n));
    if (!ranges || !at.resize(n)) return false;
    uint32_t total = 0;
    for (uint32_t m = 0; m < d.morph_count; ++m) {
        total += d.morphs[m].delta_count;
        for (uint32_t i = 0; i < d.morphs[m].delta_count; ++i) ++ranges[d.morphs[m].vertex_indices[i] * 2 + 1];
    }
    for (uint32_t v = 0, start = 0; v < n; ++v) {
        ranges[v * 2] = at[v] = start;
        start += ranges[v * 2 + 1];
    }
    struct Delta {
        uint32_t morph;
        ages_vec3 position, normal;
    };
    static_assert(sizeof(Delta) == 28, "matches di_morph");
    Delta* out = reinterpret_cast<Delta*>(make(mesh, AGES_DEFORM_STREAM_MORPH_DELTAS, 28, total ? total : 1));
    if (!out) return false;
    for (uint32_t m = 0; m < d.morph_count; ++m) {
        const ages_deform_morph& morph = d.morphs[m];
        for (uint32_t i = 0; i < morph.delta_count; ++i) {
            Delta& x = out[at[morph.vertex_indices[i]]++];
            x.morph = m;
            x.position = morph.position_deltas[i];
            if (morph.normal_deltas) x.normal = morph.normal_deltas[i];
        }
    }
    return true;
}

}  // namespace

ages_result mesh_build(Host host, const ages_deform_mesh_desc& d, Mesh& out)
{
    out.init(host);
    if (!valid(d)) return AGES_ERR_INVALID_ARG;
    const uint32_t n = d.vertex_count;
    out.counts[DIM_VERTEX] = n;
    out.counts[DIM_TRIANGLE] = d.index_count / 3;
    out.counts[DIM_BONE] = d.bone_count;
    out.counts[DIM_UVCHANNEL] = d.uv_channel_count;
    out.counts[DIM_MORPH] = d.morph_count;
    out.index_count = d.index_count;
    out.influences = d.influences_per_vertex;
    out.morph_count = d.morph_count;

    bool ok = copy_stream(out, AGES_DEFORM_STREAM_POSITIONS, 12, n, d.positions) &&
              copy_stream(out, AGES_DEFORM_STREAM_UVS, 8, n * d.uv_channel_count, d.uvs) &&
              copy_stream(out, AGES_DEFORM_STREAM_COLORS, 4, d.colors ? n : 0, d.colors) &&
              copy_stream(out, AGES_DEFORM_STREAM_INDICES, 4, d.index_count, d.indices);

    float* frames = ok ? reinterpret_cast<float*>(make(out, AGES_DEFORM_STREAM_TANGENTS, 16, n * 2)) : nullptr;
    ok = frames != nullptr;
    for (uint32_t v = 0; ok && v < n; ++v) {
        float* t = frames + v * 8;
        for (int c = 0; c < 3; ++c) t[c] = d.tangents ? d.tangents[v * 4 + c] : (c == 0 ? 1.0f : 0.0f);
        t[3] = 1.0f;
        t[4] = d.normals ? d.normals[v].x : 0.0f;
        t[5] = d.normals ? d.normals[v].y : 0.0f;
        t[6] = d.normals ? d.normals[v].z : 1.0f;
        t[7] = d.tangents ? d.tangents[v * 4 + 3] : 1.0f;
    }

    if (ok && d.influences_per_vertex) {
        const uint32_t total = n * d.influences_per_vertex;
        struct Influence {
            uint32_t bone;
            float weight;
        };
        Influence* to = reinterpret_cast<Influence*>(make(out, AGES_DEFORM_STREAM_INFLUENCES, 8, total));
        ok = to != nullptr;
        for (uint32_t i = 0; ok && i < total; ++i) to[i] = Influence{d.bone_indices[i], d.bone_weights[i]};
    }

    Array<uint32_t> rep(host, AGES_MEM_TEMP);
    ok = ok && weld(host, d, out, rep);
    if (ok && d.index_count) {
        int32_t* vertex_edge = reinterpret_cast<int32_t*>(make(out, AGES_DEFORM_STREAM_VERTEX_EDGE, 4, n));
        int32_t* twins = reinterpret_cast<int32_t*>(make(out, AGES_DEFORM_STREAM_EDGE_TWIN, 4, d.index_count));
        uint32_t* neighbours = reinterpret_cast<uint32_t*>(make(out, AGES_DEFORM_STREAM_NEIGHBOURS, 4, n * 12));
        ok = vertex_edge && twins && neighbours &&
             epic::build_half_edges(host, rep.data(), n, d.indices, d.index_count, vertex_edge, twins);
        if (ok) {
            uint32_t dropped = 0;
            epic::build_neighbours(rep.data(), n, d.indices, d.index_count, neighbours, &dropped);
            if (dropped)
                host.logf(AGES_LOG_WARN, "deform", "%u vertex connections over 12 per vertex were left out", dropped);
        }
    }
    if (ok && d.morph_count) ok = build_morphs(host, d, out);
    if (!ok) {
        out.reset();
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

}  // namespace deform
}  // namespace ages
