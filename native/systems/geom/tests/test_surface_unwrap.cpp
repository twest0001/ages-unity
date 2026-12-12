// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// op_unwrap and op_pack_uvs: every method gives UVs in [0, 1] with no two
// charts sharing a texel, all oriented alike and unmirrored on a left-handed,
// bottom-left host.
#include "surface_common.hpp"

#include <algorithm>
#include <set>

using namespace surface_test;

namespace {

constexpr int kRaster = 1024;

// A square grid bent into a shallow dome with a round outline, planar UVs.
TriMesh dome(int n)
{
    TriMesh m;
    auto point = [n](int i, int j) {
        const double x = 2.0 * i / n - 1.0, z = 2.0 * j / n - 1.0;
        const double px = x * sqrt(1.0 - z * z / 2), pz = z * sqrt(1.0 - x * x / 2);
        return Vec{px, 0.4 * (1.0 - px * px - pz * pz), pz};
    };
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) m.positions.push_back(point(i, j));
    auto emit = [&](int a, int b, int c) {
        m.triangle(a, b, c);
        const int corners[3] = {a, b, c};
        for (int v : corners) {
            const Vec p = m.positions[v];
            m.corner({0, 1, 0}, 0.5 + 0.5 * p.x, 0.5 - 0.5 * p.z);
        }
    };
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i, b = a + 1, c = a + n + 1, d = c + 1;
            emit(a, c, b);  // +y is outward
            emit(b, c, d);
        }
    }
    return m;
}

// The sphere with one UV per vertex: a single closed island.
TriMesh closed_island()
{
    TriMesh m = sphere(8);
    for (size_t corner = 0; corner < m.indices.size(); ++corner) {
        const Vec p = m.positions[m.indices[corner]];
        m.uvs[2 * corner] = (float)p.x;
        m.uvs[2 * corner + 1] = (float)(p.y + 0.37 * p.z);
    }
    return m;
}

struct Layout {
    int islands = 0;
    int shared_texels = 0;  // texel centres covered by two islands
    int mirrored = 0;       // read mirrored on a left-handed, bottom-left host
    int triangles = 0;
    double angle_error_deg = 0;
    FVector2f lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
};

Layout layout(const FDynamicMesh3& mesh, int layer = 0)
{
    const auto* uv = mesh.Attributes()->GetUVLayer(layer);
    Layout out;

    std::vector<int> parent(mesh.MaxTriangleID());
    for (size_t i = 0; i < parent.size(); ++i) parent[i] = (int)i;
    auto find = [&](int i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    std::map<std::pair<int, int>, int> edges;
    for (int t : mesh.TriangleIndicesItr()) {
        CHECK(uv->IsSetTriangle(t));
        const FIndex3i tri = uv->GetTriangle(t);
        for (int j = 0; j < 3; ++j) {
            const int a = tri[j], b = tri[(j + 1) % 3];
            const auto found = edges.emplace(std::minmax(a, b), t);
            if (!found.second) parent[find(t)] = find(found.first->second);
        }
    }

    std::vector<int> owner(kRaster * kRaster, -1);
    std::set<int> islands;
    double angle_sum = 0;
    int angle_count = 0;
    for (int t : mesh.TriangleIndicesItr()) {
        const FIndex3i tri = uv->GetTriangle(t);
        const FIndex3i verts = mesh.GetTriangle(t);
        const int island = find(t);
        islands.insert(island);
        FVector2f p[3];
        FVector3d q[3];
        for (int j = 0; j < 3; ++j) {
            p[j] = uv->GetElement(tri[j]);
            q[j] = mesh.GetVertex(verts[j]);
            out.lo = FVector2f(fminf(out.lo.X, p[j].X), fminf(out.lo.Y, p[j].Y));
            out.hi = FVector2f(fmaxf(out.hi.X, p[j].X), fmaxf(out.hi.Y, p[j].Y));
        }
        const double ax = p[0].X, ay = p[0].Y, bx = p[1].X, by = p[1].Y, cx = p[2].X, cy = p[2].Y;
        const double area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        ++out.triangles;
        // Host order is (a, c, b). A left-handed host draws its front faces
        // clockwise, so there UVs unmirrored with v up have negative area in host
        // order: positive here.
        if (area < -1e-12) ++out.mirrored;

        for (int j = 0; j < 3; ++j) {
            const FVector3d e1 = q[(j + 1) % 3] - q[j], e2 = q[(j + 2) % 3] - q[j];
            const FVector2f f1 = p[(j + 1) % 3] - p[j], f2 = p[(j + 2) % 3] - p[j];
            const double l3 = e1.Length() * e2.Length();
            const double l2 = (double)f1.Length() * (double)f2.Length();
            if (l3 <= 0 || l2 <= 0) continue;
            const double c3 = (e1.X * e2.X + e1.Y * e2.Y + e1.Z * e2.Z) / l3;
            const double c2 = ((double)f1.X * f2.X + (double)f1.Y * f2.Y) / l2;
            angle_sum += fabs(acos(fmax(-1.0, fmin(1.0, c3))) - acos(fmax(-1.0, fmin(1.0, c2))));
            ++angle_count;
        }

        if (fabs(area) <= 0) continue;
        const int x0 = (int)fmax(0.0, floor(fmin(ax, fmin(bx, cx)) * kRaster));
        const int x1 = (int)fmin(kRaster - 1.0, ceil(fmax(ax, fmax(bx, cx)) * kRaster));
        const int y0 = (int)fmax(0.0, floor(fmin(ay, fmin(by, cy)) * kRaster));
        const int y1 = (int)fmin(kRaster - 1.0, ceil(fmax(ay, fmax(by, cy)) * kRaster));
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                const double px = (x + 0.5) / kRaster, py = (y + 0.5) / kRaster;
                const double w0 = ((bx - px) * (cy - py) - (by - py) * (cx - px)) / area;
                const double w1 = ((cx - px) * (ay - py) - (cy - py) * (ax - px)) / area;
                const double w2 = 1.0 - w0 - w1;
                if (w0 <= 1e-6 || w1 <= 1e-6 || w2 <= 1e-6) continue;
                int& cell = owner[y * kRaster + x];
                if (cell >= 0 && cell != island) ++out.shared_texels;
                cell = island;
            }
        }
    }
    out.islands = (int)islands.size();
    out.angle_error_deg = angle_count ? angle_sum / angle_count * 180.0 / 3.14159265358979323846 : 0.0;
    return out;
}

bool in_unit_square(const Layout& l)
{
    return l.lo.X >= -1e-6f && l.lo.Y >= -1e-6f && l.hi.X <= 1.0f + 1e-6f && l.hi.Y <= 1.0f + 1e-6f;
}

ages_geom_unwrap_opts unwrap_opts(ages_geom_mesh mesh, int method)
{
    auto o = options<ages_geom_unwrap_opts>(AGES_GEOM_UNWRAP_OPTS_VERSION);
    o.mesh = mesh;
    o.method = method;
    return o;
}

ages_geom_pack_opts pack_opts(ages_geom_mesh mesh)
{
    auto o = options<ages_geom_pack_opts>(AGES_GEOM_PACK_OPTS_VERSION);
    o.mesh = mesh;
    return o;
}

const char* const kMethods[] = {"atlas", "patches", "conformal", "spectral", "box"};

}  // namespace

int main()
{
    const TriMesh meshes[] = {sphere(24, 0.05), dome(40), cube(), mirrored_wave(40)};
    const char* const names[] = {"sphere", "dome", "cube", "wave"};
    std::vector<uint8_t> serial[5];
    {
        Fixture f;
        auto report = options<ages_geom_report>(AGES_GEOM_REPORT_VERSION);
        auto exec = options<ages_geom_exec>(AGES_GEOM_EXEC_VERSION);
        exec.report = &report;

        for (int method = AGES_GEOM_UNWRAP_ATLAS; method <= AGES_GEOM_UNWRAP_BOX; ++method) {
            for (int i = 0; i < 4; ++i) {
                const ages_geom_mesh handle = f.create(meshes[i]);
                auto o = unwrap_opts(handle, method);
                o.flags = AGES_GEOM_UNWRAP_FIX_WINDING;
                const ages_result r = f.api->op_unwrap(f.ctx, &o, &exec);
                std::printf("%s %s: result %d\n", kMethods[method], names[i], (int)r);
                CHECK(r == AGES_OK);
                const Layout l = layout(f.get(handle));
                std::printf("  %d charts, %d shared texels, %d/%d mirrored, angle error %.3f deg\n", l.islands,
                            l.shared_texels, l.mirrored, l.triangles, l.angle_error_deg);
                CHECK(in_unit_square(l));
                CHECK(l.shared_texels == 0);
                CHECK(report.counts[0] == l.islands);
                CHECK(l.mirrored <= l.triangles / 100);
                CHECK(f.get(handle).CheckValidity(FDynamicMesh3::FValidityOptions::Permissive()));
                const bool conformal = method == AGES_GEOM_UNWRAP_CONFORMAL || method == AGES_GEOM_UNWRAP_SPECTRAL;
                if (conformal && i == 1) CHECK(l.angle_error_deg < 2.0);
                if (conformal && i == 0) CHECK(l.islands == 8);
                if (method == AGES_GEOM_UNWRAP_BOX && i == 2) CHECK(l.islands == 6);
                if (i == 0) serial[method] = dump(f.get(handle));
            }
        }

        // The other UV origin mirrors v, so a bottom-left reader sees the mirror image.
        ages_geom_config config = f.ctx->config;
        config.uv_origin = AGES_GEOM_UV_ORIGIN_TOP_LEFT;
        CHECK(f.api->config_set(f.ctx, &config) == AGES_OK);
        for (int method = AGES_GEOM_UNWRAP_ATLAS; method <= AGES_GEOM_UNWRAP_BOX; ++method) {
            const ages_geom_mesh handle = f.create(meshes[1]);
            auto o = unwrap_opts(handle, method);
            o.flags = AGES_GEOM_UNWRAP_FIX_WINDING;
            CHECK(f.api->op_unwrap(f.ctx, &o, nullptr) == AGES_OK);
            const Layout l = layout(f.get(handle));
            std::printf("top-left %s: %d/%d mirrored\n", kMethods[method], l.mirrored, l.triangles);
            CHECK(l.mirrored >= l.triangles - l.triangles / 100);
        }
        config.uv_origin = AGES_GEOM_UV_ORIGIN_BOTTOM_LEFT;
        CHECK(f.api->config_set(f.ctx, &config) == AGES_OK);

        // Atlas options: input charts, texel density, no packing, a new layer.
        {
            const ages_geom_mesh handle = f.create(meshes[0]);
            auto o = unwrap_opts(handle, AGES_GEOM_UNWRAP_ATLAS);
            o.flags = AGES_GEOM_UNWRAP_USE_INPUT_UVS;
            CHECK(f.api->op_unwrap(f.ctx, &o, &exec) == AGES_OK);
            Layout l = layout(f.get(handle));
            CHECK(in_unit_square(l) && l.shared_texels == 0 && l.islands >= 8);

            o.flags = 0;
            o.texels_per_unit = 100.0f;
            o.uv_layer = 2;
            CHECK(f.api->op_unwrap(f.ctx, &o, &exec) == AGES_OK);
            CHECK(f.get(handle).Attributes()->NumUVLayers() == 3);
            l = layout(f.get(handle), 2);
            CHECK(in_unit_square(l) && l.shared_texels == 0);

            o.flags = AGES_GEOM_UNWRAP_NO_PACK;  // mesh units
            CHECK(f.api->op_unwrap(f.ctx, &o, &exec) == AGES_OK);
            l = layout(f.get(handle), 2);
            CHECK(l.hi.X - l.lo.X > 1.5f);

            const std::vector<uint8_t> before = dump(f.get(handle));
            o.texels_per_unit = 1e9f;
            CHECK(f.api->op_unwrap(f.ctx, &o, &exec) == AGES_GEOM_ERR_TOO_LARGE);
            CHECK(dump(f.get(handle)) == before);
        }

        // Errors leave the mesh alone.
        {
            const ages_geom_mesh closed = f.create(closed_island());
            const std::vector<uint8_t> before = dump(f.get(closed));
            for (int method : {AGES_GEOM_UNWRAP_CONFORMAL, AGES_GEOM_UNWRAP_SPECTRAL}) {
                const auto o = unwrap_opts(closed, method);
                CHECK(f.api->op_unwrap(f.ctx, &o, nullptr) == AGES_GEOM_ERR_FAILED);
            }
            CHECK(dump(f.get(closed)) == before);

            const ages_geom_mesh no_uv = f.create(cube(), true, false);
            auto o = unwrap_opts(no_uv, AGES_GEOM_UNWRAP_CONFORMAL);
            CHECK(f.api->op_unwrap(f.ctx, &o, nullptr) == AGES_ERR_STATE);
            auto p = pack_opts(no_uv);
            CHECK(f.api->op_pack_uvs(f.ctx, &p, nullptr) == AGES_ERR_STATE);
            o = unwrap_opts(no_uv, 5);
            CHECK(f.api->op_unwrap(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
            o = unwrap_opts(no_uv, 0);
            o.gutter = NAN;
            CHECK(f.api->op_unwrap(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
            o = unwrap_opts(no_uv, 0);
            o.uv_layer = 8;
            CHECK(f.api->op_unwrap(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
            o = unwrap_opts(ages_geom_mesh{}, 0);
            CHECK(f.api->op_unwrap(f.ctx, &o, nullptr) == AGES_ERR_INVALID_HANDLE);
            const ages_geom_mesh empty = f.create();
            for (int method = AGES_GEOM_UNWRAP_ATLAS; method <= AGES_GEOM_UNWRAP_BOX; ++method) {
                o = unwrap_opts(empty, method);
                const bool conformal = method == AGES_GEOM_UNWRAP_CONFORMAL || method == AGES_GEOM_UNWRAP_SPECTRAL;
                CHECK(f.api->op_unwrap(f.ctx, &o, nullptr) == (conformal ? AGES_ERR_STATE : AGES_OK));
            }

            const int32_t cancel = 1;
            auto stop = options<ages_geom_exec>(AGES_GEOM_EXEC_VERSION);
            stop.cancel = &cancel;
            const ages_geom_mesh handle = f.create(meshes[0]);
            const std::vector<uint8_t> original = dump(f.get(handle));
            for (int method = AGES_GEOM_UNWRAP_ATLAS; method <= AGES_GEOM_UNWRAP_BOX; ++method) {
                o = unwrap_opts(handle, method);
                CHECK(f.api->op_unwrap(f.ctx, &o, &stop) == AGES_GEOM_ERR_CANCELLED);
                CHECK(dump(f.get(handle)) == original);
            }
        }

        // Pack: islands far outside the square come back inside, angles kept.
        {
            TriMesh far = meshes[0];
            for (size_t i = 0; i < far.uvs.size(); ++i) far.uvs[i] = far.uvs[i] * 40.0f + (i & 1 ? -7.0f : 13.0f);
            for (uint32_t flags = 0; flags < 16; ++flags) {
                const ages_geom_mesh handle = f.create(far);
                const double angles = layout(f.get(handle)).angle_error_deg;
                auto o = pack_opts(handle);
                o.flags = flags;
                CHECK(f.api->op_pack_uvs(f.ctx, &o, &exec) == AGES_OK);
                CHECK(report.counts[0] == 8);
                const Layout l = layout(f.get(handle));
                if (!(flags & AGES_GEOM_PACK_PRESERVE_SCALE)) {
                    CHECK(in_unit_square(l) && l.shared_texels == 0);
                    CHECK(fabs(l.angle_error_deg - angles) < 0.01);
                }
            }
            for (float& v : far.uvs) v = 0.0f;
            const ages_geom_mesh flat = f.create(far);
            const auto o = pack_opts(flat);
            CHECK(f.api->op_pack_uvs(f.ctx, &o, nullptr) == AGES_GEOM_ERR_FAILED);
        }
    }
    {
        Fixture f(4);
        for (int method = AGES_GEOM_UNWRAP_ATLAS; method <= AGES_GEOM_UNWRAP_BOX; ++method) {
            const ages_geom_mesh handle = f.create(meshes[0]);
            auto o = unwrap_opts(handle, method);
            o.flags = AGES_GEOM_UNWRAP_FIX_WINDING;
            auto exec = options<ages_geom_exec>(AGES_GEOM_EXEC_VERSION);
            exec.flags = AGES_GEOM_EXEC_PARALLEL;
            CHECK(f.api->op_unwrap(f.ctx, &o, &exec) == AGES_OK);
            CHECK(dump(f.get(handle)) == serial[method]);
        }
    }
    std::printf("AGES-PASS geom surface unwrap\n");
    return 0;
}
