// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The serial host and the 8-thread host give bit-identical state after 600 steps,
// of a scene with every feature and of the 1,000-body pile, and after 300 steps of
// one tight heap with joints, an island big enough to be solved across workers.
#include "parallel_host.hpp"
#include "solver_scene.hpp"

using namespace test;

// The mixed scene plus separate heaps, so several island groups run at once.
static Scene heaps(const Phys& p)
{
    Scene scene = mixed_scene(p, 160);
    for (int heap = 0; heap < 6; ++heap) {
        const float right = float(heap % 3) * 5.0f - 5.0f, forward = float(heap / 3) * 4.0f - 8.0f;
        for (int i = 0; i < 24; ++i)
            p.body(scene.world, AGES_PHYS_BODY_DYNAMIC,
                   p.ruf(right + 0.4f * float(i % 2), 0.5f + 0.6f * float(i / 4), forward + 0.4f * float((i / 2) % 2)),
                   mixed_shape(p, i + heap));
    }
    return scene;
}

// The pile test's scene: many islands of every size, then asleep.
static void pile_matches(ThreadPool& pool)
{
    static ages_phys_body bodies[1000];
    Phys serial(space_ue());
    Phys threaded(space_ue());
    pool.attach(threaded.host);
    const ages_phys_world a = serial.world();
    const ages_phys_world b = threaded.world();
    pile(serial, a, bodies, 1000);
    pile(threaded, b, bodies, 1000);
    for (int step = 1; step <= 600; ++step) {
        serial.step(a);
        threaded.step(b);
        if (step % 100 == 0) {
            Blob x, y;
            save(serial, x);
            save(threaded, y);
            if (!same_bytes(x, y)) {
                fprintf(stderr, "serial and threaded pile states differ at step %d\n", step);
                exit(1);
            }
        }
    }
}

// 400 boxes in one heap, ball joints between some of them: one island of well over
// the 256 contacts that send a group across all workers.
static void build_heap(const Phys& p, ages_phys_world w)
{
    p.body(w, AGES_PHYS_BODY_STATIC, p.ruf(0, -0.5f, 0), p.box(12, 0.5f, 12));
    ages_phys_body bodies[400];
    for (int i = 0; i < 400; ++i) {
        const float right = float(i % 6) * 0.42f - 1.05f + 0.01f * float(i % 7);
        const float forward = float((i / 6) % 6) * 0.42f - 1.05f + 0.01f * float(i % 5);
        bodies[i] = p.body(w, AGES_PHYS_BODY_DYNAMIC, p.ruf(right, 0.25f + 0.42f * float(i / 36), forward),
                           p.box(0.2f, 0.2f, 0.2f));
    }
    for (int i = 0; i + 1 < 400; i += 37) {
        ages_phys_joint_desc joint = {};
        joint.size = sizeof(joint);
        joint.version = AGES_PHYS_JOINT_DESC_VERSION;
        joint.body0 = bodies[i];
        joint.body1 = bodies[i + 1];
        joint.frame0.rot = identity();
        joint.frame0.scale = v3(1, 1, 1);
        joint.frame1 = joint.frame0;
        joint.frame0.pos = p.ruf(0.21f, 0, 0);
        joint.frame1.pos = p.ruf(-0.21f, 0, 0);
        for (int k = 0; k < 3; ++k) {
            joint.linear_motion[k] = AGES_PHYS_MOTION_LOCKED;
            joint.angular_motion[k] = AGES_PHYS_MOTION_FREE;
        }
        joint.stiffness = 1;
        joint.angular_drive_position = identity();
        ages_phys_joint handle = {};
        CHECK_OK(p.api->joint_create(p.ctx, w, &joint, &handle));
    }
}

static void heap_matches(ThreadPool& pool)
{
    Phys serial(space_ue());
    Phys threaded(space_ue());
    pool.attach(threaded.host);
    const ages_phys_world a = serial.world();
    const ages_phys_world b = threaded.world();
    build_heap(serial, a);
    build_heap(threaded, b);
    ages_phys_stats stats = {};
    stats.size = sizeof(stats);
    stats.version = AGES_PHYS_STATS_VERSION;
    uint32_t most_pairs = 0, fewest_islands = ~0u;
    for (int step = 1; step <= 300; ++step) {
        serial.step(a);
        threaded.step(b);
        CHECK_OK(threaded.api->world_stats(threaded.ctx, b, &stats));
        if (stats.contact_pairs > most_pairs) most_pairs = stats.contact_pairs;
        if (stats.islands < fewest_islands) fewest_islands = stats.islands;
        if (step % 50 == 0) {
            Blob x, y;
            save(serial, x);
            save(threaded, y);
            if (!same_bytes(x, y)) {
                fprintf(stderr, "serial and threaded heap states differ at step %d\n", step);
                exit(1);
            }
        }
    }
    CHECK(most_pairs >= 600 && fewest_islands <= 2);   // one big island, not loose bodies
}

int main()
{
    ThreadPool pool;
    Phys serial(space_ue());
    Phys threaded(space_ue());
    pool.attach(threaded.host);
    Scene a = heaps(serial);
    Scene b = heaps(threaded);

    ages_phys_stats stats = {};
    stats.size = sizeof(stats);
    stats.version = AGES_PHYS_STATS_VERSION;
    uint64_t parallel_calls = 0;
    for (int step = 1; step <= 600; ++step) {
        advance(serial, a);
        advance(threaded, b);
        CHECK_OK(threaded.api->world_stats(threaded.ctx, b.world, &stats));
        parallel_calls += stats.parallel_calls;
        if (step % 100 == 0) {
            Blob x, y;
            save(serial, x);
            save(threaded, y);
            if (!same_bytes(x, y)) {
                fprintf(stderr, "serial and threaded states differ at step %d\n", step);
                return 1;
            }
        }
    }
    CHECK(parallel_calls > 600);
    pile_matches(pool);
    heap_matches(pool);
    printf("AGES-PASS ages_phys_solver_parallel\n");
    return 0;
}
