// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// op_tangents: MikkT equals mikktspace.c bit for bit on three meshes and matches
// the host convention; averaged and per-triangle modes; errors; parallel == serial.
#include "surface_common.hpp"

#include <string.h>

#include "mikktspace.h"

using namespace surface_test;

namespace {

ages_geom_tangents_opts tangent_opts(ages_geom_mesh mesh, int32_t method)
{
    auto o = options<ages_geom_tangents_opts>(AGES_GEOM_TANGENTS_OPTS_VERSION);
    o.mesh = mesh;
    o.method = method;
    return o;
}

// MikkTSpace over a corner soup, writing tangent + sign per corner.
struct Soup {
    std::vector<float> position, normal, uv, tangent;
    int faces = 0;
};

void run_mikktspace(Soup& soup)
{
    soup.faces = (int)soup.position.size() / 9;
    soup.tangent.assign((size_t)soup.faces * 12, 0.0f);
    SMikkTSpaceInterface in{};
    in.m_getNumFaces = [](const SMikkTSpaceContext* c) { return static_cast<Soup*>(c->m_pUserData)->faces; };
    in.m_getNumVerticesOfFace = [](const SMikkTSpaceContext*, const int) { return 3; };
    in.m_getPosition = [](const SMikkTSpaceContext* c, float out[], const int f, const int v) {
        memcpy(out, &static_cast<Soup*>(c->m_pUserData)->position[(size_t)(f * 3 + v) * 3], 12);
    };
    in.m_getNormal = [](const SMikkTSpaceContext* c, float out[], const int f, const int v) {
        memcpy(out, &static_cast<Soup*>(c->m_pUserData)->normal[(size_t)(f * 3 + v) * 3], 12);
    };
    in.m_getTexCoord = [](const SMikkTSpaceContext* c, float out[], const int f, const int v) {
        memcpy(out, &static_cast<Soup*>(c->m_pUserData)->uv[(size_t)(f * 3 + v) * 2], 8);
    };
    in.m_setTSpaceBasic = [](const SMikkTSpaceContext* c, const float t[], const float sign, const int f, const int v) {
        float* out = &static_cast<Soup*>(c->m_pUserData)->tangent[(size_t)(f * 3 + v) * 4];
        memcpy(out, t, 12);
        out[3] = sign;
    };
    SMikkTSpaceContext context{&in, &soup};
    CHECK(genTangSpaceDefault(&context));
}

void check_mikkt(const TriMesh& src)
{
    Fixture f;
    const ages_geom_mesh handle = f.create(src);
    const auto o = tangent_opts(handle, AGES_GEOM_TANGENTS_MIKKT);
    CHECK(f.api->op_tangents(f.ctx, &o, nullptr) == AGES_OK);
    const FDynamicMesh3& mesh = f.get(handle);
    const auto* attributes = mesh.Attributes();
    CHECK(attributes->NumNormalLayers() == 3 && mesh.CheckValidity());

    // Reference 1: mikktspace.c on the overlay input as the library holds it.
    Soup internal;
    for (int t : mesh.TriangleIndicesItr()) {
        const FIndex3i tri = mesh.GetTriangle(t);
        const FIndex3i ntri = attributes->PrimaryNormals()->GetTriangle(t);
        const FIndex3i utri = attributes->GetUVLayer(0)->GetTriangle(t);
        for (int k = 0; k < 3; ++k) {
            const FVector3d p = mesh.GetVertex(tri[k]);
            const FVector3f n = attributes->PrimaryNormals()->GetElement(ntri[k]);
            const FVector2f u = attributes->GetUVLayer(0)->GetElement(utri[k]);
            internal.position.insert(internal.position.end(), {(float)p.X, (float)p.Y, (float)p.Z});
            internal.normal.insert(internal.normal.end(), {n.X, n.Y, n.Z});
            internal.uv.insert(internal.uv.end(), {u.X, u.Y});
        }
    }
    run_mikktspace(internal);

    // Reference 2: mikktspace.c on the host's own arrays (host triangle order).
    Soup host;
    for (size_t c = 0; c < src.indices.size(); ++c) {
        const Vec p = src.positions[(size_t)src.indices[c]];
        host.position.insert(host.position.end(), {(float)p.x, (float)p.y, (float)p.z});
        host.normal.insert(host.normal.end(), &src.normals[3 * c], &src.normals[3 * c] + 3);
        host.uv.insert(host.uv.end(), &src.uvs[2 * c], &src.uvs[2 * c] + 2);
    }
    run_mikktspace(host);

    int mirrored = 0, row = 0;
    for (int t : mesh.TriangleIndicesItr()) {
        for (int k = 0; k < 3; ++k) {
            FVector3f n, tangent, bitangent;
            attributes->PrimaryNormals()->GetTriElement(t, k, n);
            attributes->PrimaryTangents()->GetTriElement(t, k, tangent);
            attributes->PrimaryBiTangents()->GetTriElement(t, k, bitangent);

            // Bit for bit.
            const float* a = &internal.tangent[(size_t)(row * 3 + k) * 4];
            CHECK(memcmp(&tangent.X, &a[0], 4) == 0 && memcmp(&tangent.Y, &a[1], 4) == 0 &&
                  memcmp(&tangent.Z, &a[2], 4) == 0);

            // What a host exports: w = sign(dot(cross(N, T), B)).
            const int host_corner = k == 0 ? 0 : 3 - k;  // b and c are swapped
            const float* h = &host.tangent[(size_t)(row * 3 + host_corner) * 4];
            const Vec nt = cross({n.X, n.Y, n.Z}, {tangent.X, tangent.Y, tangent.Z});
            const double w = dot(nt, {bitangent.X, bitangent.Y, bitangent.Z}) >= 0 ? 1.0 : -1.0;
            CHECK(w == h[3]);
            CHECK(length({tangent.X - h[0], tangent.Y - h[1], tangent.Z - h[2]}) < 1e-4);
            if (w < 0) ++mirrored;
        }
        ++row;
    }
    CHECK(mirrored < row * 3);
}

}  // namespace

int main()
{
    check_mikkt(sphere(24, 0.05));
    check_mikkt(cube());
    check_mikkt(mirrored_wave(40));

    const TriMesh wave = mirrored_wave(150);
    std::vector<uint8_t> serial[3];
    {
        Fixture f;
        for (int method = 0; method < 3; ++method) {
            const ages_geom_mesh handle = f.create(wave);
            const auto o = tangent_opts(handle, method);
            CHECK(f.api->op_tangents(f.ctx, &o, nullptr) == AGES_OK);
            const FDynamicMesh3& mesh = f.get(handle);
            CHECK(mesh.Attributes()->NumNormalLayers() == 3 && mesh.CheckValidity());
            // Unit tangents that roughly follow +/-x (u runs along x, mirrored on one half;
            // the surface slope reaches 2.2, so |x| can drop to 0.41).
            for (int t : mesh.TriangleIndicesItr()) {
                FVector3f tangent;
                mesh.Attributes()->PrimaryTangents()->GetTriElement(t, 0, tangent);
                CHECK(fabs(length({tangent.X, tangent.Y, tangent.Z}) - 1.0) < 1e-4);
                CHECK(fabs(tangent.X) > 0.3f);
            }
            serial[method] = dump(mesh);
        }

        // Errors leave the mesh alone.
        const ages_geom_mesh no_uv = f.create(cube(), true, false);
        auto o = tangent_opts(no_uv, AGES_GEOM_TANGENTS_MIKKT);
        CHECK(f.api->op_tangents(f.ctx, &o, nullptr) == AGES_ERR_STATE);
        const ages_geom_mesh no_normals = f.create(cube(), false, true);
        o = tangent_opts(no_normals, AGES_GEOM_TANGENTS_MIKKT);
        CHECK(f.api->op_tangents(f.ctx, &o, nullptr) == AGES_ERR_STATE);
        CHECK(f.get(no_normals).Attributes()->NumNormalLayers() == 1);
        const ages_geom_mesh empty = f.create();
        o = tangent_opts(empty, AGES_GEOM_TANGENTS_MIKKT);
        CHECK(f.api->op_tangents(f.ctx, &o, nullptr) == AGES_ERR_STATE);
        o = tangent_opts(no_uv, 3);
        CHECK(f.api->op_tangents(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
        o = tangent_opts(no_uv, 0);
        o.uv_layer = 8;
        CHECK(f.api->op_tangents(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
        o = tangent_opts(ages_geom_mesh{}, 0);
        CHECK(f.api->op_tangents(f.ctx, &o, nullptr) == AGES_ERR_INVALID_HANDLE);
        CHECK(f.host.errors_logged.load() == 0);
    }
    {
        // Triangles with no UV area take the degenerate path, whose list is
        // gathered by several threads.
        TriMesh flat = wave;
        for (size_t t = 0; t < flat.indices.size() / 3; t += 97)
            for (int c = 0; c < 6; ++c) flat.uvs[6 * t + c] = 0.5f;
        for (int method = 1; method < 3; ++method) {
            std::vector<uint8_t> first;
            for (int threads : {0, 4}) {
                Fixture f(threads);
                const ages_geom_mesh handle = f.create(flat);
                const auto o = tangent_opts(handle, method);
                auto exec = options<ages_geom_exec>(AGES_GEOM_EXEC_VERSION);
                exec.flags = threads ? AGES_GEOM_EXEC_PARALLEL : 0;
                CHECK(f.api->op_tangents(f.ctx, &o, &exec) == AGES_OK);
                if (!threads)
                    first = dump(f.get(handle));
                else
                    CHECK(dump(f.get(handle)) == first);
            }
        }
    }
    {
        Fixture f(4);
        for (int method = 0; method < 3; ++method) {
            const ages_geom_mesh handle = f.create(wave);
            const auto o = tangent_opts(handle, method);
            auto exec = options<ages_geom_exec>(AGES_GEOM_EXEC_VERSION);
            exec.flags = AGES_GEOM_EXEC_PARALLEL;
            CHECK(f.api->op_tangents(f.ctx, &o, &exec) == AGES_OK);
            CHECK(dump(f.get(handle)) == serial[method]);
        }
        CHECK(f.host.parallel_calls.load() > 0);
    }
    std::printf("AGES-PASS geom surface tangents\n");
    return 0;
}
