// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.subgraphs: dynamic subgraphs run when their node runs: data in and out,
// recursion, changes to the child asset, host queries and out of memory.
#include <algorithm>

#include "harness.hpp"

using namespace pcgtest;

namespace {

// sources -> emit(count) -> subgraph 2 -> spawn.
std::vector<uint8_t> caller(bool dynamic = true, uint32_t count = 5, uint64_t child = 2)
{
    Graph g;
    const uint32_t src = g.sources();
    const uint32_t emit = g.emit(count);
    const uint32_t sub = g.subgraph(child, dynamic);
    const uint32_t spawn = g.spawn(1000);
    g.edge(src, "Out", emit, "In");
    g.edge(emit, "Out", sub, "In");
    g.edge(sub, "Out", spawn, "In");
    return g.build();
}

// input -> copy -> spawn, and the copy is the result.
std::vector<uint8_t> passthrough_child(uint64_t asset = 2000)
{
    Graph g;
    const uint32_t copy = g.copy();
    const uint32_t spawn = g.spawn(asset);
    g.edge(g.input(), "In", copy, "In");
    g.edge(copy, "Out", spawn, "In");
    g.edge(copy, "Out", g.output(), "In");
    return g.build();
}

// Drops one point, spawns, and calls itself until nothing is left.
std::vector<uint8_t> shrinking_child()
{
    Graph g;
    const uint32_t shrink = g.shrink();
    const uint32_t spawn = g.spawn(2000);
    const uint32_t again = g.subgraph(2);
    g.edge(g.input(), "In", shrink, "In");
    g.edge(shrink, "Out", spawn, "In");
    g.edge(shrink, "Out", again, "In");
    g.edge(shrink, "Out", g.output(), "In");
    g.edge(again, "Out", g.output(), "In");
    return g.build();
}

std::vector<uint8_t> endless_child(uint32_t calls)
{
    Graph g;
    const uint32_t copy = g.copy();
    g.edge(g.input(), "In", copy, "In");
    for (uint32_t i = 0; i < calls; ++i) {
        const uint32_t again = g.subgraph(2);
        g.edge(copy, "Out", again, "In");
        g.edge(again, "Out", g.output(), "In");
    }
    g.edge(copy, "Out", g.output(), "In");
    return g.build();
}

struct Fixture {
    Pcg pcg;
    ages_pcg_world w;
    ages_pcg_generator g;
    Scene scene;

    Fixture()
    {
        w = pcg.world();
        pcg.volume(w, 5, 1, {32, -32, 0}, {6, 6, 6});
        g = pcg.generator(w, Pcg::gen_desc(1));
    }
    Run run(int32_t what = AGES_PCG_REQUEST_GENERATE, uint32_t workers = 1, uint32_t max_items = 0)
    {
        pcg.request(g, what);
        const Run r = pcg.run(w, workers, max_items);
        scene.follow(pcg, w);
        return r;
    }
    uint64_t instances() { return pcg.info(g).instance_count; }
    std::vector<uint64_t> hashes()
    {
        std::vector<uint64_t> out;
        for (const auto& b : scene.batches) out.push_back(b.second);
        std::sort(out.begin(), out.end());
        return out;
    }
};

void check_like_inlined()
{
    std::vector<uint64_t> expected;
    for (const bool dynamic : {false, true}) {
        Fixture f;
        f.pcg.asset(2, passthrough_child());
        const ages_pcg_asset_info info = f.pcg.asset(1, caller(dynamic));
        CHECK(info.error_count == 0);
        f.run();
        CHECK(f.scene.errors == 0 && f.scene.batches.size() == 2 && f.instances() == 10);
        if (!dynamic) expected = f.hashes();
        else CHECK(f.hashes() == expected);
    }
    // Unconnected, the child's INPUT gives the cell volume as usual.
    Graph child;
    const uint32_t emit = child.emit(4);
    child.edge(child.input(), "In", emit, "In");
    child.edge(emit, "Out", child.output(), "In");
    Graph parent;
    const uint32_t sub = parent.subgraph(2);
    const uint32_t spawn = parent.spawn();
    parent.edge(sub, "Out", spawn, "In");
    Fixture f;
    f.pcg.asset(2, child.build());
    f.pcg.asset(1, parent.build());
    f.run();
    CHECK(f.scene.errors == 0 && f.instances() == 4);
}

void check_recursion()
{
    Fixture f;
    f.pcg.asset(2, shrinking_child());
    f.pcg.asset(1, caller());
    f.run();
    CHECK(f.scene.errors == 0 && f.instances() == 20);
    // The spawn stub publishes a batch per data item: four in the children, and
    // the four returned items in the caller.
    CHECK(f.scene.batches.size() == 8);
    const std::vector<uint64_t> first = f.hashes();

    // One task per wave, and a rerun from the cache.
    Fixture other;
    other.pcg.asset(2, shrinking_child());
    other.pcg.asset(1, caller());
    other.pcg.host.workers = 4;
    other.run(AGES_PCG_REQUEST_GENERATE, 4, 1);
    CHECK(other.hashes() == first);
    const Run again = other.run(AGES_PCG_REQUEST_REGENERATE);
    CHECK(again.stats.cells_completed == 1);
    CHECK(other.scene.added == 0 && other.scene.removed == 0 && other.scene.changed == 0);
}

void check_endless()
{
    for (const uint32_t calls : {1u, 2u}) {
        Fixture f;
        f.pcg.host.quiet = true;
        f.pcg.asset(2, endless_child(calls));
        f.pcg.asset(1, caller());
        f.run();
        CHECK(f.scene.errors > 0 && f.scene.generated == 1);
        CHECK(f.pcg.info(f.g).error_count > 0);
    }
}

void check_asset_changes()
{
    Fixture f;
    f.pcg.host.quiet = true;
    f.pcg.asset(1, caller());
    f.run();
    CHECK(f.scene.errors == 1 && f.instances() == 0);  // the child is not there yet

    f.pcg.asset(2, passthrough_child());
    CHECK(f.pcg.info(f.g).cells_dirty == 1);
    f.run(AGES_PCG_REQUEST_REFRESH);
    CHECK(f.scene.errors == 0 && f.instances() == 10);

    // A grandchild reached only through dynamic calls.
    Graph middle;
    const uint32_t sub = middle.subgraph(3);
    middle.edge(middle.input(), "In", sub, "In");
    middle.edge(sub, "Out", middle.output(), "In");
    f.pcg.asset(3, passthrough_child(2000));
    f.pcg.asset(2, middle.build());
    f.run(AGES_PCG_REQUEST_REFRESH);
    CHECK(f.instances() == 10);
    f.pcg.asset(3, passthrough_child(3000));
    CHECK(f.pcg.info(f.g).cells_dirty == 1);
    f.run(AGES_PCG_REQUEST_REFRESH);
    CHECK(f.scene.added + f.scene.changed > 0 && f.instances() == 10);

    CHECK(f.pcg.api->asset_unregister(f.pcg.ctx, 3) == AGES_OK);
    CHECK(f.pcg.info(f.g).cells_dirty == 1);
    f.run(AGES_PCG_REQUEST_REFRESH);
    CHECK(f.scene.errors == 1 && f.instances() == 0);
}

// A child that reads sources: a change to them dirties the caller's cells.
void check_child_sources()
{
    Graph child;
    const uint32_t src = child.sources();
    const uint32_t count = child.counter();  // a point per source
    child.edge(src, "Out", count, "In");
    child.edge(count, "Out", child.output(), "In");
    Graph parent;
    const uint32_t sub = parent.subgraph(2);
    const uint32_t spawn = parent.spawn();
    parent.edge(sub, "Out", spawn, "In");
    Fixture f;
    f.pcg.asset(2, child.build());
    f.pcg.asset(1, parent.build());
    f.run();
    CHECK(f.instances() == 1);
    f.pcg.volume(f.w, 6, 1, {20, -20, 0}, {6, 6, 6});
    CHECK(f.pcg.info(f.g).cells_dirty == 1);
    f.run(AGES_PCG_REQUEST_REFRESH);
    CHECK(f.instances() == 2);
}

void check_queries()
{
    Graph child;
    const uint32_t rays = child.rays(2);
    const uint32_t spawn = child.spawn();
    child.edge(child.input(), "In", rays, "In");
    child.edge(rays, "Out", spawn, "In");
    child.edge(rays, "Out", child.output(), "In");
    const std::vector<uint8_t> blob = child.build();
    const Answer hit = [](const ages_pcg_query& q, ages_pcg_query_result& x) {
        x.hit = 1;
        x.position = q.origin;
    };

    Fixture f;
    f.pcg.asset(2, blob);
    f.pcg.asset(1, caller());
    Run r = f.run();
    CHECK(r.status == AGES_PCG_STATUS_WAITING_HOST);
    CHECK(f.pcg.info(f.g).state == AGES_PCG_GEN_STATE_WAITING);
    while (r.status == AGES_PCG_STATUS_WAITING_HOST) {
        CHECK(f.pcg.answer(f.w, hit) == 5);
        r = f.pcg.run(f.w);
    }
    f.scene.follow(f.pcg, f.w);
    CHECK(r.status == AGES_PCG_STATUS_IDLE && f.instances() == 10 && f.scene.errors == 0);

    // Restarted and then dropped while the child waits.
    f.run(AGES_PCG_REQUEST_REGENERATE);
    f.run(AGES_PCG_REQUEST_REGENERATE);
    CHECK(f.pcg.api->generator_destroy(f.pcg.ctx, f.g) == AGES_OK);
    CHECK(f.pcg.run(f.w).status == AGES_PCG_STATUS_IDLE);
}

// Fail each allocation of a generation in turn: no crash, no leak.
void check_out_of_memory()
{
    for (long n = 0;; ++n) {
        Fixture f;
        f.pcg.host.quiet = true;
        f.pcg.asset(2, shrinking_child());
        f.pcg.asset(1, caller(true, 3));
        f.pcg.host.fail_once = true;
        f.pcg.host.fail_after = n;
        f.pcg.api->generator_request(f.pcg.ctx, f.g, AGES_PCG_REQUEST_GENERATE, nullptr);
        int32_t status = AGES_PCG_STATUS_IDLE;
        f.pcg.api->exec_run_blocking(f.pcg.ctx, f.w, 0, &status);
        const bool failed = f.pcg.host.failed.load() != 0;
        f.pcg.host.fail_after = -1;
        if (!failed) {
            CHECK(n > 20);
            break;
        }
    }
}

}  // namespace

int main()
{
    check_like_inlined();
    check_recursion();
    check_endless();
    check_asset_changes();
    check_child_sources();
    check_queries();
    check_out_of_memory();
    printf("AGES-PASS pcg.subgraphs\n");
    return 0;
}
