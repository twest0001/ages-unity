// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The editor's Pile demo (AgesPhysicsDemo.BuildPile) natively: 1,000 mixed bodies
// dropped into a 48 m bowl height field, in the host's space, with the editor's world settings,
// 10 s at 60 Hz. Prints the mean and worst step and the library's phase times,
// serial and on 8 threads. A bench, not a test: it never fails on time.
//   ages_phys_bench_pile_bowl [steps]
#include <algorithm>

#include "parallel_host.hpp"
#include "solver_scene.hpp"

using namespace test;

namespace {

constexpr uint64_t kBowlGeometry = 201, kOctahedron = 202;

struct Rng {  // any fixed sequence will do; the demo uses System.Random
    uint64_t s = 0x9E3779B97F4A7C15ull;
    float next(float lo, float hi)
    {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        return lo + float(uint32_t(s >> 40)) / float(1u << 24) * (hi - lo);
    }
};

// Smooth value noise in [0, 1], standing in for Mathf.PerlinNoise.
float noise(float x, float y)
{
    auto hash = [](int i, int j) {
        uint32_t h = uint32_t(i) * 374761393u + uint32_t(j) * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return float(h & 0xFFFFFF) / float(0xFFFFFF);
    };
    const int i = int(floorf(x)), j = int(floorf(y));
    float u = x - float(i), v = y - float(j);
    u = u * u * (3 - 2 * u);
    v = v * v * (3 - 2 * v);
    const float a = hash(i, j) + (hash(i + 1, j) - hash(i, j)) * u;
    const float b = hash(i, j + 1) + (hash(i + 1, j + 1) - hash(i, j + 1)) * u;
    return a + (b - a) * v;
}

void register_bowl(const Phys& p)
{
    constexpr uint32_t kRes = 129;
    constexpr float kSize = 48, kHeight = 6;
    static float heights[kRes * kRes];
    for (uint32_t z = 0; z < kRes; ++z)
        for (uint32_t x = 0; x < kRes; ++x) {
            const float u = float(x) / (kRes - 1) * 2 - 1, v = float(z) / (kRes - 1) * 2 - 1;
            const float bowl = std::min(1.0f, (u * u + v * v) * 1.4f);
            const float bumps = noise(float(x) * 0.09f, float(z) * 0.09f) * 0.18f;
            heights[z * kRes + x] = std::min(1.0f, bowl * 0.8f + bumps) * kHeight;
        }
    ages_phys_heightfield_cook_desc field = {};
    field.size = sizeof(field);
    field.version = AGES_PHYS_HEIGHTFIELD_COOK_DESC_VERSION;
    field.rows = kRes;
    field.cols = kRes;
    field.heights = {heights, kRes * kRes, sizeof(float), 0};
    field.row_spacing = kSize / (kRes - 1);
    field.col_spacing = kSize / (kRes - 1);
    Blob blob;
    CHECK_OK(p.api->heightfield_cook(p.ctx, &field, &blob.writer));
    CHECK_OK(p.api->geometry_register(p.ctx, kBowlGeometry, blob.data, blob.size, 0));

    const float r = 0.425f;  // the demo's gem: a unit octahedron scaled 0.85
    const ages_vec3 points[6] = {v3(r, 0, 0), v3(-r, 0, 0), v3(0, r, 0), v3(0, -r, 0), v3(0, 0, r), v3(0, 0, -r)};
    ages_phys_convex_cook_desc convex = {};
    convex.size = sizeof(convex);
    convex.version = AGES_PHYS_CONVEX_COOK_DESC_VERSION;
    convex.points = {points, 6, sizeof(ages_vec3), 0};
    convex.margin = -1;
    Blob gem;
    CHECK_OK(p.api->convex_cook(p.ctx, &convex, &gem.writer));
    CHECK_OK(p.api->geometry_register(p.ctx, kOctahedron, gem.data, gem.size, 0));
}

ages_quat euler(float x, float y, float z)  // degrees, any order: only needs to be random
{
    const float d = 3.14159265f / 360.0f;
    const float cx = cosf(x * d), sx = sinf(x * d), cy = cosf(y * d), sy = sinf(y * d), cz = cosf(z * d), sz = sinf(z * d);
    return ages_quat{sx * cy * cz + cx * sy * sz, cx * sy * cz - sx * cy * sz, cx * cy * sz - sx * sy * cz,
                     cx * cy * cz + sx * sy * sz};
}

struct Result {
    double mean_ms, worst_ms, phase_ms[5];
    uint32_t awake, contacts, islands, parallel_calls;
    uint64_t hash;   // of every body state at the end: must not change with speed work
};

Result run(bool threaded, int steps)
{
    ThreadPool pool;
    Phys p(space_unity());
    if (threaded) pool.attach(p.host);
    register_bowl(p);

    ages_phys_world_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_PHYS_WORLD_DESC_VERSION;
    d.flags = AGES_PHYS_WORLD_EXPLICIT_GRAVITY;
    d.gravity = v3(0, -9.81f, 0);
    d.position_iterations = 8;
    d.velocity_iterations = 1;
    d.projection_iterations = 1;
    d.collision_cull_distance = -1;
    ages_phys_world w = {};
    CHECK_OK(p.api->world_create(p.ctx, &d, &w));

    ages_phys_shape_desc ground = p.shape(AGES_PHYS_GEOM_HEIGHTFIELD);
    ground.geometry_id = kBowlGeometry;
    p.body(w, AGES_PHYS_BODY_STATIC, v3(-24, 0, -24), ground);

    Rng rng;
    static ages_phys_body bodies[1000];
    for (int i = 0; i < 1000; ++i) {
        const int x = i % 10, z = i / 10 % 10, y = i / 100;
        const ages_vec3 pos = v3((float(x) - 4.5f) * 1.15f + rng.next(-0.1f, 0.1f), 7 + float(y) * 1.15f,
                                 (float(z) - 4.5f) * 1.15f + rng.next(-0.1f, 0.1f));
        const float ex = rng.next(0, 360), ey = rng.next(0, 360), ez = rng.next(0, 360);
        ages_phys_shape_desc s;
        switch (i % 4) {
        case 0: s = p.box(rng.next(0.25f, 0.45f), rng.next(0.25f, 0.45f), rng.next(0.25f, 0.45f)); break;
        case 1: s = p.sphere(rng.next(0.3f, 0.42f)); break;
        case 2: s = p.capsule(0.25f, 0.95f * 0.5f - 0.25f); break;
        default:
            s = p.shape(AGES_PHYS_GEOM_CONVEX);
            s.geometry_id = kOctahedron;
            break;
        }
        ages_phys_body_desc b = p.body_desc(AGES_PHYS_BODY_DYNAMIC, pos, &s, 1);
        if (i % 4 != 1) b.transform.rot = euler(ex, ey, ez);
        bodies[i] = p.create(w, b);
    }

    ages_phys_stats stats = {};
    stats.size = sizeof(stats);
    stats.version = AGES_PHYS_STATS_VERSION;
    Result r = {};
    ages_phys_step_desc step = {sizeof(step), AGES_PHYS_STEP_DESC_VERSION, 1.0f / 60.0f, 1, 0, 0};
    for (int i = 0; i < steps; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        CHECK_OK(p.api->world_step(p.ctx, w, &step));
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        r.mean_ms += ms;
        r.worst_ms = std::max(r.worst_ms, ms);
        CHECK_OK(p.api->world_stats(p.ctx, w, &stats));
        const uint64_t phase[5] = {stats.time_broadphase_ns, stats.time_narrowphase_ns, stats.time_islands_ns,
                                   stats.time_solve_ns, stats.time_integrate_ns};
        for (int k = 0; k < 5; ++k) r.phase_ms[k] += double(phase[k]) / 1e6;
        r.parallel_calls += stats.parallel_calls;
    }
    r.mean_ms /= steps;
    for (double& t : r.phase_ms) t /= steps;
    r.awake = stats.bodies_awake;
    r.contacts = stats.contact_points;
    r.islands = stats.islands;
    r.hash = 1469598103934665603ull;
    for (const ages_phys_body& body : bodies) {
        const ages_phys_body_state st = p.state(w, body);
        const unsigned char* bytes = reinterpret_cast<const unsigned char*>(&st);
        for (size_t k = 0; k < sizeof st; ++k) r.hash = (r.hash ^ bytes[k]) * 1099511628211ull;
    }
    CHECK_OK(p.api->world_destroy(p.ctx, w));
    return r;
}

}  // namespace

int main(int argc, char** argv)
{
    const int steps = argc > 1 ? atoi(argv[1]) : 600;
    for (int threaded = 0; threaded < 2; ++threaded) {
        const Result r = run(threaded != 0, steps);
        printf("bowl pile %-10s %d steps: mean %.2f ms, worst %.2f ms | broad %.2f narrow %.2f islands %.2f "
               "solve %.2f integrate %.2f ms | at end %u awake, %u contact points, %u islands, %u parallel calls, state %016llx\n",
               threaded ? "8 threads" : "serial", steps, r.mean_ms, r.worst_ms, r.phase_ms[0], r.phase_ms[1],
               r.phase_ms[2], r.phase_ms[3], r.phase_ms[4], r.awake, r.contacts, r.islands, r.parallel_calls,
               (unsigned long long)r.hash);
    }
    return 0;
}
