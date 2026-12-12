// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/ChaosFlesh/Source/ChaosFleshEngine/Private/ChaosFlesh/TetAndSurfaceBindings.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Modifications: a render vertex inside a tet takes its barycentric coordinates;
// any other is projected to the closest surface triangle of the tet mesh with no
// search radius (so there are no orphans to reparent), stored against that
// triangle's tet with a zero fourth weight, and keeps its offset as pos - embedded.
#include "src/internal.hpp"
#include "src/view.hpp"

#include <stdlib.h>

namespace ages {
namespace flesh {
namespace {

struct Face {
    uint32_t key[3]; // sorted vertex indices
    uint32_t tet;
    uint32_t corner; // the tet corner opposite the face
};

int compare_faces(const void* a, const void* b)
{
    const Face& x = *static_cast<const Face*>(a);
    const Face& y = *static_cast<const Face*>(b);
    for (int i = 0; i < 3; ++i)
        if (x.key[i] != y.key[i]) return x.key[i] < y.key[i] ? -1 : 1;
    return x.tet < y.tet ? -1 : x.tet > y.tet ? 1 : 0;
}

ages_vec3 sub(ages_vec3 a, ages_vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float dot(ages_vec3 a, ages_vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// Barycentric weights of the point of triangle abc closest to p (Voronoi regions).
void closest_on_triangle(ages_vec3 p, ages_vec3 a, ages_vec3 b, ages_vec3 c, float w[3])
{
    const ages_vec3 ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    w[0] = 1.0f;
    w[1] = w[2] = 0.0f;
    if (d1 <= 0.0f && d2 <= 0.0f) return;
    const ages_vec3 bp = sub(p, b);
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) {
        w[0] = 0.0f;
        w[1] = 1.0f;
        return;
    }
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        w[1] = d1 / (d1 - d3);
        w[0] = 1.0f - w[1];
        return;
    }
    const ages_vec3 cp = sub(p, c);
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) {
        w[0] = 0.0f;
        w[2] = 1.0f;
        return;
    }
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        w[2] = d2 / (d2 - d6);
        w[0] = 1.0f - w[2];
        return;
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && d4 - d3 >= 0.0f && d5 - d6 >= 0.0f) {
        w[0] = 0.0f;
        w[2] = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        w[1] = 1.0f - w[2];
        return;
    }
    const float k = 1.0f / (va + vb + vc);
    w[1] = vb * k;
    w[2] = vc * k;
    w[0] = 1.0f - w[1] - w[2];
}

struct Parents {
    uint32_t v[4];
};
struct Weights {
    float w[4];
};

} // namespace

ages_result cook_binding(Host host, const ages_flesh_binding_cook_desc& desc, const ages_writer& out)
{
    if (desc.size < sizeof(desc) || desc.version != AGES_FLESH_DESC_VERSION || !out.write || !desc.asset_blob ||
        desc.asset_blob_size > 0x7FFFFFFFu)
        return AGES_ERR_INVALID_ARG;
    const uint64_t count = desc.positions.count;
    if (!count || count > AGES_FLESH_MAX_RENDER_VERTICES || desc.normals.count != count ||
        (desc.tangents.count && desc.tangents.count != count) || !view_ok(desc.positions, 12) ||
        !view_ok(desc.normals, 12) || !view_ok(desc.tangents, 16))
        return AGES_ERR_INVALID_ARG;

    Array<uint64_t> copy(host); // parse_asset wants 8-byte alignment
    if (!copy.resize(uint32_t((desc.asset_blob_size + 7u) / 8u))) return AGES_ERR_OUT_OF_MEMORY;
    if (desc.asset_blob_size) memcpy(copy.data(), desc.asset_blob, size_t(desc.asset_blob_size));
    AssetView asset{};
    const ages_result parsed = parse_asset(copy.data(), desc.asset_blob_size, &asset);
    if (parsed != AGES_OK) return parsed;
    const uint32_t nt = asset.header->tet_count;
    const ages_vec3* rest = static_cast<const ages_vec3*>(asset.section[kRest]);
    const auto* tets = static_cast<const uint32_t(*)[4]>(asset.section[kTets]);

    // Surface triangles: tet faces that no second tet shares.
    Array<Face> faces(host), surface(host);
    if (!faces.resize(nt * 4u)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t t = 0; t < nt; ++t)
        for (uint32_t c = 0; c < 4; ++c) {
            Face& f = faces[t * 4u + c];
            uint32_t k = 0;
            for (uint32_t v = 0; v < 4; ++v)
                if (v != c) f.key[k++] = tets[t][v];
            for (uint32_t i = 1; i < 3; ++i)
                for (uint32_t j = i; j > 0 && f.key[j] < f.key[j - 1]; --j) {
                    const uint32_t swap = f.key[j];
                    f.key[j] = f.key[j - 1];
                    f.key[j - 1] = swap;
                }
            f.tet = t;
            f.corner = c;
        }
    qsort(faces.data(), faces.size(), sizeof(Face), compare_faces);
    for (uint32_t i = 0; i < faces.size();) {
        uint32_t j = i + 1u;
        while (j < faces.size() && faces[j].key[0] == faces[i].key[0] && faces[j].key[1] == faces[i].key[1] &&
               faces[j].key[2] == faces[i].key[2])
            ++j;
        if (j == i + 1u && !surface.push(faces[i])) return AGES_ERR_OUT_OF_MEMORY;
        i = j;
    }

    // Per tet: inverse edge matrix and a bounding box.
    Array<Mat3> inverse(host);
    Array<ages_vec3> lo(host), hi(host);
    if (!inverse.resize(nt) || !lo.resize(nt) || !hi.resize(nt)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t t = 0; t < nt; ++t) {
        if (!mat3_inverse(tet_edges(rest, tets[t]), &inverse[t])) inverse[t] = mat3_identity();
        ages_vec3 mn = rest[tets[t][0]], mx = mn;
        for (uint32_t k = 1; k < 4; ++k) {
            const ages_vec3 p = rest[tets[t][k]];
            mn = {__builtin_fminf(mn.x, p.x), __builtin_fminf(mn.y, p.y), __builtin_fminf(mn.z, p.z)};
            mx = {__builtin_fmaxf(mx.x, p.x), __builtin_fmaxf(mx.y, p.y), __builtin_fmaxf(mx.z, p.z)};
        }
        lo[t] = {mn.x - 1e-5f, mn.y - 1e-5f, mn.z - 1e-5f};
        hi[t] = {mx.x + 1e-5f, mx.y + 1e-5f, mx.z + 1e-5f};
    }

    const uint32_t n = uint32_t(count);
    Array<Parents> parents(host);
    Array<Weights> weights(host);
    Array<ages_vec3> offsets(host), normals(host);
    Array<ages_flesh_vec4> tangents(host);
    if (!parents.resize(n) || !weights.resize(n) || !offsets.resize(n) || !normals.resize(n) ||
        (desc.tangents.count && !tangents.resize(n)))
        return AGES_ERR_OUT_OF_MEMORY;

    const float to_m = host.space().meters_per_unit;
    for (uint32_t i = 0; i < n; ++i) {
        ages_vec3 p = read_at<ages_vec3>(desc.positions, i);
        normals[i] = read_at<ages_vec3>(desc.normals, i);
        if (!finite3(p) || !finite3(normals[i])) return AGES_ERR_INVALID_ARG;
        if (desc.tangents.count) {
            tangents[i] = read_at<ages_flesh_vec4>(desc.tangents, i);
            if (!finite3({tangents[i].x, tangents[i].y, tangents[i].z}) || !(tangents[i].w - tangents[i].w == 0.0f))
                return AGES_ERR_INVALID_ARG;
        }
        p = {p.x * to_m, p.y * to_m, p.z * to_m};

        bool bound = false;
        for (uint32_t t = 0; t < nt && !bound; ++t) {
            if (p.x < lo[t].x || p.y < lo[t].y || p.z < lo[t].z || p.x > hi[t].x || p.y > hi[t].y || p.z > hi[t].z) continue;
            const ages_vec3 b = mat3_mul_vec(inverse[t], sub(p, rest[tets[t][0]]));
            const float w0 = 1.0f - b.x - b.y - b.z;
            if (w0 < -1e-4f || b.x < -1e-4f || b.y < -1e-4f || b.z < -1e-4f) continue;
            for (uint32_t k = 0; k < 4; ++k) parents[i].v[k] = tets[t][k];
            weights[i] = {{w0, b.x, b.y, b.z}};
            offsets[i] = {0.0f, 0.0f, 0.0f};
            bound = true;
        }
        if (bound) continue;

        float best = 1e30f;
        for (const Face& f : surface) {
            uint32_t corner[3], k = 0;
            for (uint32_t v = 0; v < 4; ++v)
                if (v != f.corner) corner[k++] = v;
            const ages_vec3 a = rest[tets[f.tet][corner[0]]], b = rest[tets[f.tet][corner[1]]], c = rest[tets[f.tet][corner[2]]];
            float w[3];
            closest_on_triangle(p, a, b, c, w);
            const ages_vec3 e{a.x * w[0] + b.x * w[1] + c.x * w[2], a.y * w[0] + b.y * w[1] + c.y * w[2],
                              a.z * w[0] + b.z * w[1] + c.z * w[2]};
            const ages_vec3 d = sub(p, e);
            const float distance = dot(d, d);
            if (distance < best) {
                best = distance;
                for (uint32_t v = 0; v < 4; ++v) {
                    parents[i].v[v] = tets[f.tet][v];
                    weights[i].w[v] = 0.0f;
                }
                for (uint32_t v = 0; v < 3; ++v) weights[i].w[corner[v]] = w[v];
                offsets[i] = d;
            }
        }
        if (!(best < 1e30f)) return AGES_FLESH_ERR_DEGENERATE_MESH;
    }

    BindingHeader header{};
    header.magic = AGES_FLESH_BLOB_BINDING;
    header.version = kBlobVersion;
    header.asset_hash = asset.header->content_hash;
    header.render_count = n;
    header.vertex_count = asset.header->vertex_count;
    const void* data[kBindingSections] = {parents.data(), weights.data(), offsets.data(), normals.data(), tangents.data()};
    const uint64_t sizes[kBindingSections] = {uint64_t(n) * 16u, uint64_t(n) * 16u, uint64_t(n) * 12u, uint64_t(n) * 12u,
                                              uint64_t(tangents.size()) * 16u};
    return write_blob(host, header, data, sizes, out);
}

} // namespace flesh
} // namespace ages
