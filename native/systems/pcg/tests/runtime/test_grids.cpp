// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.grids: hierarchical grids. Coarse cells run first and finer cells read
// them; an incremental refresh matches a fresh generation.
#include "harness.hpp"

using namespace pcgtest;

namespace {

ages_result AGES_CALL collect(void* user, const void* data, uint64_t size)
{
    auto* out = static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out->insert(out->end(), p, p + size);
    return AGES_OK;
}

// Right and forward 1..63: one 64 m cell, 16 cells of 16 m, 64 of 8 m.
constexpr uint32_t kFlags = AGES_PCG_GEN_PARTITIONED;

// sources -> emit(12) on the default grid -> GRID_SIZE(16) -> copy -> spawn.
std::vector<uint8_t> two_levels(bool content_crc_coarse = false, uint32_t default_grid = 64)
{
    Graph g;
    g.default_grid_m = default_grid;
    const uint32_t src = g.sources();
    const uint32_t coarse = content_crc_coarse ? g.counter() : g.emit(12);
    const uint32_t size = g.grid(16);
    const uint32_t copy = g.copy();
    const uint32_t spawn = g.spawn();
    g.edge(src, "Out", coarse, "In");
    g.edge(coarse, "Out", size, "In");
    g.edge(size, "Out", copy, "In");
    g.edge(copy, "Out", spawn, "In");
    return g.build();
}

// 64 -> 32 -> 8, with the 8 m node also reading the 64 m one directly.
std::vector<uint8_t> three_levels()
{
    Graph g;
    g.default_grid_m = 64;
    const uint32_t src = g.sources();
    const uint32_t coarse = g.emit(12);
    const uint32_t mid_size = g.grid(32);
    const uint32_t mid = g.copy();
    const uint32_t fine_size = g.grid(8);
    const uint32_t fine = g.copy();
    const uint32_t spawn = g.spawn();
    g.edge(src, "Out", coarse, "In");
    g.edge(coarse, "Out", mid_size, "In");
    g.edge(mid_size, "Out", mid, "In");
    g.edge(mid, "Out", fine_size, "In");
    g.edge(fine_size, "Out", fine, "In");
    g.edge(coarse, "Out", fine, "In");
    g.edge(fine, "Out", spawn, "In");
    return g.build();
}

struct Fixture {
    Pcg pcg;
    ages_pcg_world w;
    ages_pcg_generator g;
    Scene scene;

    Fixture(const std::vector<uint8_t>& blob, uint32_t flags = kFlags, uint32_t grid = 0)
    {
        pcg.asset(1, blob);
        w = pcg.world();
        place(1, 8, 8);
        g = pcg.generator(w, Pcg::gen_desc(1, flags, grid));
    }
    void place(uint64_t revision, double right, double forward)
    {
        pcg.volume(w, 5, revision, {forward, -right, 0}, {3, 3, 2});
    }
    Run generate(uint32_t workers = 1, uint32_t max_items = 0)
    {
        pcg.request(g, AGES_PCG_REQUEST_GENERATE);
        const Run r = pcg.run(w, workers, max_items);
        scene.follow(pcg, w);
        return r;
    }
    Run refresh()
    {
        pcg.request(g, AGES_PCG_REQUEST_REFRESH);
        const Run r = pcg.run(w);
        scene.follow(pcg, w);
        return r;
    }
};

void check_two_levels()
{
    Fixture f(two_levels());
    CHECK(f.pcg.diagnostics(1).empty());
    const Run r = f.generate();
    CHECK(r.stats.cells_completed == 17);
    CHECK(f.pcg.info(f.g).cells_generated == 17);
    CHECK(f.scene.generated == 17 && f.scene.added == 16 && f.scene.errors == 0);
    // Every 16 m cell spawned the 12 points of the one 64 m cell.
    CHECK(f.pcg.info(f.g).instance_count == 16 * 12);
    CHECK(f.pcg.stat(f.g, 3).executions == 1);   // emit, once
    CHECK(f.pcg.stat(f.g, 5).executions == 16);  // copy, per fine cell

    // Same result with one task per wave and with several workers.
    for (const uint32_t workers : {1u, 4u}) {
        Fixture other(two_levels());
        other.pcg.host.workers = workers;
        other.generate(workers, workers == 1 ? 1 : 0);
        CHECK(other.scene.batches == f.scene.batches);
    }

    // A source change reaches the coarse cell, so every fine cell follows, also
    // those the change itself does not touch.
    f.place(2, 12, 8);
    CHECK(f.pcg.info(f.g).cells_dirty < 17);
    const Run again = f.refresh();
    CHECK(again.stats.cells_completed == 17);
    Fixture fresh(two_levels());
    fresh.place(2, 12, 8);
    fresh.generate();
    CHECK(f.scene.batches == fresh.scene.batches);

    // Cleaning up one fine cell and its coarse cell, then generating again.
    const ages_pcg_dbox one = {{2, -6, -1}, {6, -2, 1}};
    f.pcg.request(f.g, AGES_PCG_REQUEST_CLEANUP, &one);
    f.scene.follow(f.pcg, f.w);
    CHECK(f.pcg.info(f.g).cells_generated == 15 && f.scene.cleaned == 2);
    f.pcg.request(f.g, AGES_PCG_REQUEST_GENERATE, &one);
    f.pcg.run(f.w);
    f.scene.follow(f.pcg, f.w);
    CHECK(f.pcg.info(f.g).cells_generated == 17 && f.scene.batches == fresh.scene.batches);
}

// With no default grid, one unbounded cell feeds the 16 m ones.
void check_unbounded_parent()
{
    Fixture f(two_levels(false, AGES_PCG_GRID_UNBOUNDED));
    CHECK(f.generate().stats.cells_completed == 17);
    CHECK(f.pcg.info(f.g).instance_count == 16 * 12);
}

// The coarse output does not change (content CRC): only dirty cells run.
void check_unchanged_coarse_output()
{
    Fixture f(two_levels(true));
    CHECK(f.generate().stats.cells_completed == 17);
    f.place(2, 12, 8);
    const uint32_t dirty = f.pcg.info(f.g).cells_dirty;
    CHECK(dirty > 1 && dirty < 17);
    CHECK(f.refresh().stats.cells_completed == dirty);
    CHECK(f.scene.added == 0 && f.scene.changed == 0 && f.scene.removed == 0);
}

void check_three_levels()
{
    Fixture f(three_levels());
    CHECK(f.generate().stats.cells_completed == 1 + 4 + 64);
    CHECK(f.scene.errors == 0);
    CHECK(f.pcg.info(f.g).instance_count == 64 * 24);
    ages_pcg_asset_info info = f.pcg.asset(1, three_levels());
    CHECK(info.grid_count == 3 && info.error_count == 0);
}

void check_runtime()
{
    for (const bool wide_fine : {false, true}) {
        Graph g;
        g.default_grid_m = 64;
        const uint32_t coarse = g.emit(12);
        const uint32_t size = g.grid(16);
        const uint32_t copy = g.copy();
        const uint32_t spawn = g.spawn();
        g.edge(g.input(), "In", coarse, "In");
        g.edge(coarse, "Out", size, "In");
        g.edge(size, "Out", copy, "In");
        g.edge(copy, "Out", spawn, "In");
        // Fine cells reaching further than the coarse one must still keep it.
        g.radius(64, wide_fine ? 1 : 100, wide_fine ? 1 : 110);
        g.radius(16, wide_fine ? 40 : 10, wide_fine ? 44 : 11);

        Pcg pcg;
        pcg.asset(1, g.build());
        const ages_pcg_world w = pcg.world();
        const ages_pcg_generator gen = pcg.generator(w, Pcg::gen_desc(1, kFlags | AGES_PCG_GEN_RUNTIME));
        ages_pcg_gen_source source = {};
        source.position = ages_pcg_dvec3{8, -8, 0};
        source.radius_scale = 1;
        CHECK(pcg.api->gen_sources_set(pcg.ctx, w, &source, 1) == AGES_OK);
        Scene scene;
        pcg.run(w);
        scene.follow(pcg, w);
        const uint32_t cells = pcg.info(gen).cells_generated;
        CHECK(cells > 1 && cells <= 17 && scene.batches.size() == cells - 1 && scene.errors == 0);
        if (!wide_fine) CHECK(cells < 17);

        // Where the source is beyond the coarse cell's own radius, the fine cells
        // in reach still hold it.
        source.position = ages_pcg_dvec3{90, -8, 0};
        CHECK(pcg.api->gen_sources_set(pcg.ctx, w, &source, 1) == AGES_OK);
        pcg.run(w);
        scene.follow(pcg, w);
        const uint32_t left = pcg.info(gen).cells_generated;
        if (wide_fine) CHECK(left > 1 && scene.batches.size() == left - 1);

        source.position = ages_pcg_dvec3{5000, 0, 0};
        CHECK(pcg.api->gen_sources_set(pcg.ctx, w, &source, 1) == AGES_OK);
        pcg.run(w);
        scene.follow(pcg, w);
        CHECK(pcg.info(gen).cells_generated == 0 && scene.batches.empty());
    }
}

// A chain 64 -> 32 -> 8 where only 8 m cells are in reach: the 64 m cell is held
// through the 32 m ones, although no 8 m cell reads it.
void check_runtime_chain()
{
    Graph g;
    g.default_grid_m = 64;
    const uint32_t coarse = g.emit(12);
    const uint32_t mid_size = g.grid(32);
    const uint32_t mid = g.copy();
    const uint32_t fine_size = g.grid(8);
    const uint32_t fine = g.copy();
    const uint32_t spawn = g.spawn();
    g.edge(g.input(), "In", coarse, "In");
    g.edge(coarse, "Out", mid_size, "In");
    g.edge(mid_size, "Out", mid, "In");
    g.edge(mid, "Out", fine_size, "In");
    g.edge(fine_size, "Out", fine, "In");
    g.edge(fine, "Out", spawn, "In");
    g.radius(64, 1, 1);
    g.radius(32, 1, 1);
    g.radius(8, 40, 44);

    Pcg pcg;
    pcg.asset(1, g.build());
    const ages_pcg_world w = pcg.world();
    const ages_pcg_generator gen = pcg.generator(w, Pcg::gen_desc(1, kFlags | AGES_PCG_GEN_RUNTIME));
    ages_pcg_gen_source source = {};
    source.position = ages_pcg_dvec3{90, -32, 0};
    source.radius_scale = 1;
    CHECK(pcg.api->gen_sources_set(pcg.ctx, w, &source, 1) == AGES_OK);
    Run r;
    for (uint32_t waves = 0; pcg.wave(w, r, 1, 1);) CHECK(++waves < 2000);
    Scene scene;
    scene.follow(pcg, w);
    const uint32_t cells = pcg.info(gen).cells_generated;
    CHECK(cells > 3 && scene.errors == 0 && scene.batches.size() > 0);
    CHECK(scene.generated == cells && scene.cleaned == 0);
}

// Exports are not saved: a refresh after a load regenerates the coarse cell, and
// only the cells asked for when its output is as before.
void check_state()
{
    Fixture f(two_levels());
    f.generate();
    std::vector<uint8_t> state;
    const ages_writer writer = {&state, collect};
    CHECK(f.pcg.desc->state_save(f.pcg.ctx, &writer) == AGES_OK);

    Pcg b;
    CHECK(b.desc->state_load(b.ctx, state.data(), state.size()) == AGES_OK);
    b.asset(1, two_levels());
    b.volume(f.w, 5, 1, {8, -8, 0}, {3, 3, 2});
    const ages_pcg_dbox one = {{2, -6, -1}, {6, -2, 1}};
    b.request(f.g, AGES_PCG_REQUEST_REFRESH, &one);
    const Run r = b.run(f.w);
    CHECK(r.stats.cells_completed == 2);
    Scene scene;
    scene.batches = f.scene.batches;
    scene.follow(b, f.w);
    CHECK(scene.added == 0 && scene.changed == 0 && scene.removed == 0);
}

// A grid stored on the node does what a GRID_SIZE node in front of it does.
void check_node_grid()
{
    Graph g;
    g.default_grid_m = 64;
    const uint32_t coarse = g.emit(12);
    const uint32_t copy = g.copy();
    const uint32_t spawn = g.spawn();
    g.edge(g.input(), "In", coarse, "In");
    g.edge(coarse, "Out", copy, "In");
    g.edge(copy, "Out", spawn, "In");
    g.nodes[copy].grid_m = 16;
    Fixture f(g.build());
    CHECK(f.generate().stats.cells_completed == 17);
    CHECK(f.pcg.info(f.g).instance_count == 16 * 12);
    g.nodes[copy].grid_m = 24;
    CHECK(f.pcg.asset(2, g.build()).error_count == 1);
}

void check_order_and_unpartitioned()
{
    Graph g;
    g.default_grid_m = 64;
    const uint32_t coarse = g.emit(12);
    const uint32_t size = g.grid(128);
    const uint32_t spawn = g.spawn();
    g.edge(g.input(), "In", coarse, "In");
    g.edge(coarse, "Out", size, "In");
    g.edge(size, "Out", spawn, "In");
    Pcg pcg;
    const ages_pcg_asset_info info = pcg.asset(1, g.build());
    CHECK(info.error_count == 1);
    CHECK(pcg.diagnostics(1)[0].code == AGES_PCG_DIAG_GRID_ORDER);
    const ages_pcg_world w = pcg.world();
    const ages_pcg_generator gen = pcg.generator(w, Pcg::gen_desc(1, kFlags));
    pcg.request(gen, AGES_PCG_REQUEST_GENERATE);
    pcg.run(w);
    CHECK(pcg.info(gen).cells_generated == 1 && pcg.info(gen).batch_count == 1);  // runs on the finer grid

    Fixture f(three_levels(), 0);
    CHECK(f.generate().stats.cells_completed == 1);
    CHECK(f.pcg.info(f.g).instance_count == 24);
}

}  // namespace

int main()
{
    check_two_levels();
    check_unbounded_parent();
    check_unchanged_coarse_output();
    check_three_levels();
    check_runtime();
    check_runtime_chain();
    check_state();
    check_node_grid();
    check_order_and_unpartitioned();
    printf("AGES-PASS pcg.grids\n");
    return 0;
}
