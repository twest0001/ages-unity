// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Self-collision on two flat layers of one mesh, without cloth constraints: a layer
// moving down does not pass through the other (a first part of acceptance 6), and
// running the chunks in reverse order gives the same bits (a first part of 7).
#include <string.h>

#include <vector>

#include "ages/cloth/colliders.hpp"

#include "colliders_api.hpp"

#include "cloth_collision_common.hpp"

using namespace ages::cloth;

namespace {

struct Layers {
    int side;
    std::vector<Vec3> rest, x, v;
    std::vector<PAndInvM> p;
    std::vector<Real> m, inv_m;
    std::vector<Tri> tris;
    std::vector<int32_t> edges, offsets, point_tris;

    explicit Layers(int n) : side(n)
    {
        for (int layer = 0; layer < 2; ++layer) {
            const int base = static_cast<int>(x.size());
            for (int j = 0; j < n; ++j) {
                for (int i = 0; i < n; ++i) {
                    const Real shift = layer ? 0.7f : 0.0f;
                    const Vec3 at(static_cast<Real>(i) * 3 + shift, static_cast<Real>(j) * 3 + shift,
                                  layer ? 6.0f : 0.0f);
                    x.push_back(at);
                    // Far apart in the reference pose, so the layers collide.
                    rest.push_back(Vec3(at.x, at.y, layer ? 100.0f : 0.0f));
                }
            }
            for (int j = 0; j + 1 < n; ++j) {
                for (int i = 0; i + 1 < n; ++i) {
                    const int a = base + j * n + i, b = a + 1, c = a + n, d = c + 1;
                    tris.push_back(Tri{{a, b, d}});
                    tris.push_back(Tri{{a, d, c}});
                    edges.insert(edges.end(), {a, d});
                }
            }
            for (int j = 0; j < n; ++j) {
                for (int i = 0; i + 1 < n; ++i) {
                    edges.insert(edges.end(), {base + j * n + i, base + j * n + i + 1});
                    edges.insert(edges.end(), {base + i * n + j, base + (i + 1) * n + j});
                }
            }
        }
        offsets.push_back(0);
        for (int vertex = 0; vertex < static_cast<int>(x.size()); ++vertex) {
            for (int t = 0; t < static_cast<int>(tris.size()); ++t) {
                const int32_t* corners = tris[static_cast<size_t>(t)].v;
                if (corners[0] == vertex || corners[1] == vertex || corners[2] == vertex) {
                    point_tris.push_back(t);
                }
            }
            offsets.push_back(static_cast<int32_t>(point_tris.size()));
        }
        v.assign(x.size(), Vec3(0));
        m.assign(x.size(), 1);
        inv_m.assign(x.size(), 1);
        for (const Vec3& at : x) {
            p.push_back(PAndInvM{at, 1});
        }
    }

    int count() const { return static_cast<int>(x.size()); }

    LodView lod() const
    {
        LodView l{};
        l.particle_count = count();
        l.positions = {rest.data(), count()};
        l.mesh.elements = {tris.data(), static_cast<int32_t>(tris.size())};
        l.mesh.edges = {edges.data(), static_cast<int32_t>(edges.size())};
        l.mesh.point_to_triangle_offsets = {offsets.data(), static_cast<int32_t>(offsets.size())};
        l.mesh.point_to_triangle = {point_tris.data(), static_cast<int32_t>(point_tris.size())};
        return l;
    }

    ParticlesRange range()
    {
        ParticlesRange r{};
        r.size = count();
        r.x = x.data();
        r.p_inv_m = p.data();
        r.v = v.data();
        r.m = m.data();
        r.inv_m = inv_m.data();
        return r;
    }
};

void count_line(void* user, const Vec3&, const Vec3&, uint32_t)
{
    ++*static_cast<int*>(user);
}

// The layers approach at 30 cm/s each. Returns the smallest height of an upper
// vertex above the lower vertex of the same grid place.
double run(Layers& layers, bool reversed, int steps, bool record = false, int* debug_lines = nullptr)
{
    const LodView lod = layers.lod();
    CollisionSettings body{};
    SelfCollisionSettings self{};
    self.use_self_collisions = 1;
    self.use_self_intersections = 1;
    self.thickness = 1;
    InstanceCollision* c = nullptr;
    CHECK(collision_create_internal(test::host(), lod, layers.inv_m.data(), Vec3(0, 0, 1), body, self, &c) == AGES_OK);
    if (!c || !collision_self(*c)) {
        CHECK(false);
        collision_destroy(c);
        return -1e9;
    }
    if (reversed) {
        collision_set_parallel(*c, Parallel{test::host(), 1, 1});
    }
    if (record) {
        collision_set_record_debug(*c, 1);
    }
    const int half = layers.count() / 2;
    const Real dt = 1.0f / 60.0f;
    for (int i = 0; i < layers.count(); ++i) {
        layers.v[static_cast<size_t>(i)] = Vec3(0, 0, i < half ? 30.0f : -30.0f);
    }
    StepContext ctx{};
    ctx.dt = dt;
    ctx.num_pbd_iterations = 1;
    ctx.num_substeps = 1;
    ctx.detect_self_collisions = 1;
    double lowest = 1e30;
    for (int step = 0; step < steps; ++step) {
        ParticlesRange particles = layers.range();
        for (int i = 0; i < layers.count(); ++i) {
            const size_t k = static_cast<size_t>(i);
            layers.p[k].p = layers.x[k] + layers.v[k] * dt;
        }
        self_collision_init(*collision_self(*c), particles, ctx);
        self_intersection_pre_substep(*collision_self(*c), particles, ctx);
        self_collision_apply(*collision_self(*c), particles, ctx);
        self_intersection_post_substep(*collision_self(*c), particles, ctx);
        for (int i = 0; i < layers.count(); ++i) {
            const size_t k = static_cast<size_t>(i);
            layers.v[k] = (layers.p[k].p - layers.x[k]) / dt;
            layers.x[k] = layers.p[k].p;
        }
        if (debug_lines) {
            const DebugLineSink sink{count_line, debug_lines};
            collision_debug_lines(*c, AGES_CLOTH_DEBUG_SELF_COLLISION, sink);
        }
        for (int i = 0; i < half; ++i) {
            const double gap = layers.x[static_cast<size_t>(i + half)].z - layers.x[static_cast<size_t>(i)].z;
            if (gap < lowest) {
                lowest = gap;
            }
        }
    }
    collision_destroy(c);
    return lowest;
}

}  // namespace

int main()
{
    int before = test::g_failures;
    Layers serial(12);
    CHECK(run(serial, false, 60) > 0);
    test::report("ages_cloth_self_layers", before);

    before = test::g_failures;
    Layers reversed(12);
    run(reversed, true, 60);
    CHECK(memcmp(serial.x.data(), reversed.x.data(), serial.x.size() * sizeof(Vec3)) == 0);
    test::report("ages_cloth_self_chunks", before);
    // Recording debug contacts changes nothing and yields lines (acceptance 8).
    before = test::g_failures;
    Layers recorded(12);
    int lines = 0;
    run(recorded, false, 60, true, &lines);
    CHECK(lines > 0);
    CHECK(memcmp(serial.x.data(), recorded.x.data(), serial.x.size() * sizeof(Vec3)) == 0);
    test::report("ages_cloth_self_debug", before);
    CHECK(test::g_live == 0);
    return test::g_failures ? 1 : 0;
}
