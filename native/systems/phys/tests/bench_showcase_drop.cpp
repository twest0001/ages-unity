// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The showcase's physics beat natively: boxes and spheres rain onto a static mesh
// ground in three waves (100, 300, then 1,000 bodies), each wave 5.7 s at 50 Hz with
// the default world settings, in the host's space. Prints the step mean and worst
// per wave (as the beat logs them), the library's phase times in the last wave, and
// a hash of every body state at the end, serial and on 8 threads. A bench, not a
// test: it never fails on time.
//   ages_phys_bench_showcase_drop [seconds per wave] [serial|threads]
#include <algorithm>
#include <string.h>

#include "parallel_host.hpp"
#include "solver_scene.hpp"

using namespace test;

namespace {

constexpr uint64_t kGround = 301;
constexpr float kCell = 1.5f;     // DestructionBudgets.GroundCell
constexpr int kCells = 32;        // 48 m across, as BuildGround with radius 24

struct Rng {
    uint64_t s = 500;
    float next(float lo, float hi)
    {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        return lo + float(uint32_t(s >> 40)) / float(1u << 24) * (hi - lo);
    }
};

void register_ground(const Phys& p)
{
    constexpr int side = kCells + 1;
    static ages_vec3 points[side * side];
    static uint32_t indices[kCells * kCells * 6];
    for (int z = 0; z < side; ++z)
        for (int x = 0; x < side; ++x) {
            const float fx = (float(x) - kCells * 0.5f) * kCell, fz = (float(z) - kCells * 0.5f) * kCell;
            // a gently uneven stage floor
            const float y = 0.15f * sinf(fx * 0.37f) * cosf(fz * 0.29f) + 0.05f * sinf(fx * 1.3f + fz * 0.7f);
            points[z * side + x] = p.ruf(fx, y, fz);
        }
    int t = 0;
    for (int z = 0; z < kCells; ++z)
        for (int x = 0; x < kCells; ++x) {
            const uint32_t v00 = uint32_t(z * side + x), v10 = v00 + 1, v01 = v00 + side, v11 = v01 + 1;
            const uint32_t tri[6] = {v00, v01, v11, v00, v11, v10};
            for (uint32_t v : tri) indices[t++] = v;
        }
    ages_phys_mesh_cook_desc mesh = {};
    mesh.size = sizeof(mesh);
    mesh.version = AGES_PHYS_MESH_COOK_DESC_VERSION;
    mesh.points = {points, side * side, sizeof(ages_vec3), 0};
    mesh.indices = {indices, uint32_t(t), sizeof(uint32_t), 0};
    Blob blob;
    CHECK_OK(p.api->mesh_cook(p.ctx, &mesh, &blob.writer));
    CHECK_OK(p.api->geometry_register(p.ctx, kGround, blob.data, blob.size, 0));
}

ages_quat random_rotation(Rng& rng)
{
    const float u1 = rng.next(0, 1), u2 = rng.next(0, 6.2831853f), u3 = rng.next(0, 6.2831853f);
    const float a = sqrtf(1 - u1), b = sqrtf(u1);
    return ages_quat{a * sinf(u2), a * cosf(u2), b * sinf(u3), b * cosf(u3)};
}

struct Result {
    double mean_ms[3], worst_ms[3], phase_ms[5];
    uint32_t awake, contacts, islands, parallel_calls;
    uint64_t hash;
};

Result run(bool threaded, float wave_seconds)
{
    ThreadPool pool;
    Phys p(space_unity());
    if (threaded) pool.attach(p.host);
    register_ground(p);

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

    ages_phys_shape_desc ground = p.shape(AGES_PHYS_GEOM_MESH);
    ground.geometry_id = kGround;
    p.body(w, AGES_PHYS_BODY_STATIC, v3(0, 0, 0), ground);

    Rng rng;
    static ages_phys_body bodies[1000];
    int count = 0;
    ages_phys_stats stats = {};
    stats.size = sizeof(stats);
    stats.version = AGES_PHYS_STATS_VERSION;
    Result r = {};
    const int waves[3] = {100, 300, 1000};
    const int steps = int(wave_seconds * 50);
    ages_phys_step_desc step = {sizeof(step), AGES_PHYS_STEP_DESC_VERSION, 0.02f, 1, 0, 0};
    for (int wave = 0; wave < 3; ++wave) {
        for (int i = 0; i < steps; ++i) {
            // the frame gate adds 100 bodies a frame until the wave's count
            for (int n = 0; n < 100 && count < waves[wave]; ++n) {
                const bool ball = rng.next(0, 1) < 0.35f;
                const float s = rng.next(0.35f, 0.9f);
                ages_phys_shape_desc shape =
                    ball ? p.sphere(0.5f * s)
                         : p.box(0.5f * s * rng.next(0.8f, 1.6f), 0.5f * s * rng.next(0.6f, 1.2f), 0.5f * s * rng.next(0.8f, 1.6f));
                const ages_vec3 pos = p.ruf(rng.next(-5, 5), rng.next(6, 22), rng.next(-5, 5));
                ages_phys_body_desc b = p.body_desc(AGES_PHYS_BODY_DYNAMIC, pos, &shape, 1);
                b.transform.rot = random_rotation(rng);
                b.angular_velocity = v3(rng.next(-2, 2), rng.next(-2, 2), rng.next(-2, 2));
                bodies[count++] = p.create(w, b);
            }
            const auto t0 = std::chrono::steady_clock::now();
            CHECK_OK(p.api->world_step(p.ctx, w, &step));
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            r.mean_ms[wave] += ms;
            r.worst_ms[wave] = std::max(r.worst_ms[wave], ms);
            CHECK_OK(p.api->world_stats(p.ctx, w, &stats));
            if (wave == 2) {
                const uint64_t phase[5] = {stats.time_broadphase_ns, stats.time_narrowphase_ns, stats.time_islands_ns,
                                           stats.time_solve_ns, stats.time_integrate_ns};
                for (int k = 0; k < 5; ++k) r.phase_ms[k] += double(phase[k]) / 1e6;
            }
            r.parallel_calls += stats.parallel_calls;
        }
        r.mean_ms[wave] /= steps;
    }
    for (double& t : r.phase_ms) t /= steps;
    r.awake = stats.bodies_awake;
    r.contacts = stats.contact_points;
    r.islands = stats.islands;
    r.hash = 1469598103934665603ull;
    for (int i = 0; i < count; ++i) {
        const ages_phys_body_state st = p.state(w, bodies[i]);
        const unsigned char* bytes = reinterpret_cast<const unsigned char*>(&st);
        for (size_t k = 0; k < sizeof st; ++k) r.hash = (r.hash ^ bytes[k]) * 1099511628211ull;
    }
    CHECK_OK(p.api->world_destroy(p.ctx, w));
    return r;
}

}  // namespace

int main(int argc, char** argv)
{
    const float seconds = argc > 1 ? float(atof(argv[1])) : 5.7f;
    const char* only = argc > 2 ? argv[2] : "";
    for (int threaded = 0; threaded < 2; ++threaded) {
        if ((threaded && !strcmp(only, "serial")) || (!threaded && !strcmp(only, "threads"))) continue;
        const Result r = run(threaded != 0, seconds);
        printf("showcase drop %-10s step mean/worst ms: 100 %.2f/%.2f, 300 %.2f/%.2f, 1000 %.2f/%.2f | last wave broad %.2f "
               "narrow %.2f islands %.2f solve %.2f integrate %.2f ms | at end %u awake, %u contact points, %u islands, "
               "%u parallel calls, state %016llx\n",
               threaded ? "8 threads" : "serial", r.mean_ms[0], r.worst_ms[0], r.mean_ms[1], r.worst_ms[1], r.mean_ms[2],
               r.worst_ms[2], r.phase_ms[0], r.phase_ms[1], r.phase_ms[2], r.phase_ms[3], r.phase_ms[4], r.awake,
               r.contacts, r.islands, r.parallel_calls, (unsigned long long)r.hash);
    }
    return 0;
}
