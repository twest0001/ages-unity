// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The proxy hierarchy: a 3-level example with counts from the rules, shared
// parents, layer sets, non-spatial layers and cycles between proxy grids.
#include "tests/gen_support.hpp"

namespace {

using namespace gentest;

constexpr uint32_t kSpatialLayer = AGES_STREAM_PROXY_LAYER_SPATIAL;
constexpr uint32_t kNone = AGES_STREAM_NONE;

Input scene(uint32_t proxy_grids)
{
    Input in;
    in.grids.push_back(grid("main", AGES_STREAM_GRID_LOOSE, 100.0f, AGES_STREAM_GRID_BLOCK_ON_SLOW));
    const char* names[3] = {"proxy1", "proxy2", "proxy3"};
    for (uint32_t i = 0; i < proxy_grids; ++i) {
        ages_stream_grid_desc g = grid(names[i], AGES_STREAM_GRID_LOOSE, 200.0f * float(1u << i),
                                       AGES_STREAM_GRID_PROXY | AGES_STREAM_GRID_BLOCK_ON_SLOW);
        g.proxy_source_grid = i;
        in.grids.push_back(g);
    }
    return in;
}

void add_small(Input& in, float x, float z, uint32_t proxy_layer, uint32_t flags = AGES_STREAM_OBJ_SPATIAL)
{
    in.objects.push_back(object(box(x - 5, 0, z - 5, x + 5, 8, z + 5), 0, flags, proxy_layer));
}

uint32_t count_cells(const Result& r, uint32_t grid_index)
{
    uint32_t n = 0;
    for (const ages_stream_cell_desc& c : r.cells) n += c.grid == grid_index;
    return n;
}

uint32_t count_proxies(const Result& r, uint32_t layer)
{
    uint32_t n = 0;
    for (const ages_stream_proxy_desc& p : r.proxies) n += p.proxy_layer == layer;
    return n;
}

// 16x16 level-0 cells of 100, one small object at each centre. Proxy grids of 200,
// 400 and 800. From the rules:
//  - level 1: one proxy per source cell = 256; a 10-wide box lands in a level-0
//    cell of the 200 grid, which holds 2x2 of them = 8x8 = 64 proxy cells;
//  - level 2: one proxy per level-1 proxy cell = 64; their content is 110 wide and
//    lies inside one 400 cell, 2x2 per cell = 4x4 = 16 proxy cells;
//  - level 3: one proxy per level-2 proxy cell = 16; content 310 wide inside one
//    800 cell, 2x2 per cell = 2x2 = 4 proxy cells.
void three_levels()
{
    Host host;
    Input in = scene(3);
    in.proxy_layers = {{ages_name_id("l1"), 1, 1, kSpatialLayer},
                       {ages_name_id("l2"), 2, 2, kSpatialLayer},
                       {ages_name_id("l3"), 3, kNone, kSpatialLayer}};
    for (int x = 0; x < 16; ++x)
        for (int z = 0; z < 16; ++z) add_small(in, 100.0f * float(x) + 50, 100.0f * float(z) + 50, 0);

    const Result r = run(host, in);
    REQUIRE(r.code == AGES_OK);
    EXPECT(count_cells(r, 0) == 256 && count_cells(r, 1) == 64 && count_cells(r, 2) == 16 && count_cells(r, 3) == 4);
    EXPECT(count_proxies(r, 0) == 256 && count_proxies(r, 1) == 64 && count_proxies(r, 2) == 16);
    EXPECT(r.cells.size() == 340 && r.proxies.size() == 336);

    std::vector<uint32_t> sources(r.cells.size(), 0), proxies_in(r.cells.size(), 0);
    for (const ages_stream_proxy_desc& p : r.proxies) {
        const ages_stream_cell_desc &s = r.cells[p.source_cell], &c = r.cells[p.proxy_cell];
        EXPECT(s.grid == p.proxy_layer && c.grid == p.proxy_layer + 1);  // one grid up each level
        EXPECT((c.flags & AGES_STREAM_CELL_PROXY) && !(c.flags & AGES_STREAM_CELL_BLOCK_ON_SLOW));
        EXPECT(c.level == 0);
        // The proxy cell's content and bounds cover the source's content.
        EXPECT(c.content.min.x <= s.content.min.x && c.content.max.x >= s.content.max.x);
        EXPECT(c.content.min.z <= s.content.min.z && c.content.max.z >= s.content.max.z);
        EXPECT(c.bounds.min.x <= s.content.min.x && c.bounds.max.x >= s.content.max.x);
        ++sources[p.source_cell];
        ++proxies_in[p.proxy_cell];
    }
    for (uint32_t i = 0; i < r.cells.size(); ++i) {
        const uint32_t g = r.cells[i].grid;
        EXPECT(sources[i] == (g < 3 ? 1u : 0u));      // every cell below the top has one proxy
        EXPECT(proxies_in[i] == (g > 0 ? 4u : 0u));   // every proxy cell holds four
        EXPECT((r.cells[i].flags & AGES_STREAM_CELL_BLOCK_ON_SLOW) ? g == 0 : g > 0);
    }
    report("gen.proxies.three_levels", "16x16 cells -> proxies 256/64/16, proxy cells 64/16/4");
}

// Two layers with the same parent in one cell give one parent proxy; layer sets
// split proxy cells; objects may name an upper layer directly.
void shared_parent_and_layer_sets()
{
    Host host;
    Input in = scene(2);
    in.proxy_layers = {{ages_name_id("rocks"), 1, 2, kSpatialLayer},
                       {ages_name_id("trees"), 1, 2, kSpatialLayer},
                       {ages_name_id("far"), 2, kNone, kSpatialLayer}};
    ages_stream_layer_desc night = {ages_name_id("night"), kNone, AGES_STREAM_ACTIVATED, 0};
    in.layers = {night};
    in.layer_indices = {0};
    add_small(in, 50, 50, 0);
    add_small(in, 60, 60, 1);   // same source cell, another proxy layer
    add_small(in, 150, 50, 2);  // names the upper layer itself
    add_small(in, 40, 40, 0);   // in the layer "night": its own cell and proxies
    in.objects.back().layer_count = 1;

    const Result r = run(host, in);
    REQUIRE(r.code == AGES_OK);
    // Source cells: (0,0) plain, (1,0) plain, (0,0) night.
    EXPECT(count_cells(r, 0) == 3);
    // Level 1: (plain, rocks), (plain, trees), (night, rocks) -> 2 proxy cells (one per layer set).
    EXPECT(count_proxies(r, 0) == 2 && count_proxies(r, 1) == 1 && count_cells(r, 1) == 2);
    // "far": from the object's cell (1,0) and from each level-1 proxy cell, once.
    EXPECT(count_proxies(r, 2) == 3 && count_cells(r, 2) == 2);
    for (const ages_stream_proxy_desc& p : r.proxies)
        EXPECT(r.cells[p.proxy_cell].layer_count == r.cells[p.source_cell].layer_count);
    report("gen.proxies.shared_parent", "one parent proxy per cell, split by layer set, upper layer used directly");
}

void non_spatial()
{
    Host host;
    Input in = scene(2);
    in.proxy_layers = {{ages_name_id("skyline"), 1, 1, 0},  // always loaded: nothing above it
                       {ages_name_id("above"), 2, kNone, kSpatialLayer},
                       {ages_name_id("near"), 1, 0, kSpatialLayer}};
    add_small(in, 50, 50, 0);
    add_small(in, 450, 50, 0);
    add_small(in, 50, 50, 0, 0);  // non-spatial object: no proxy for its cell
    add_small(in, 850, 50, 2);    // spatial proxy whose parent is non-spatial

    const Result r = run(host, in);
    REQUIRE(r.code == AGES_OK);
    // skyline: sources (0,0), (4,0) and the "near" proxy cell; all in one cell.
    EXPECT(count_proxies(r, 0) == 3 && count_proxies(r, 1) == 0 && count_proxies(r, 2) == 1);
    EXPECT(count_cells(r, 1) == 2 && count_cells(r, 2) == 0);
    for (const ages_stream_proxy_desc& p : r.proxies) {
        const ages_stream_cell_desc& c = r.cells[p.proxy_cell];
        if (p.proxy_layer == 0)
            EXPECT(c.level == INT32_MAX && (c.flags & AGES_STREAM_CELL_ALWAYS_LOADED));
    }
    report("gen.proxies.non_spatial", "always-loaded proxy cells, no proxies of always-loaded cells");
}

// A square proxy grid: content that only fits its top cell is always loaded.
void square_proxy_grid()
{
    Host host;
    Input in = scene(0);
    in.grids.push_back(grid("far", AGES_STREAM_GRID_SQUARE, 200.0f, AGES_STREAM_GRID_PROXY));
    in.proxy_layers = {{ages_name_id("far"), 1, kNone, kSpatialLayer}};
    for (float x : {50.0f, 350.0f, -350.0f}) add_small(in, x, 50, 0);
    add_small(in, 200, 50, 0);  // the source cell [200,300] straddles no proxy edge

    const Result r = run(host, in);
    REQUIRE(r.code == AGES_OK);
    EXPECT(r.proxies.size() == 4);
    for (const ages_stream_proxy_desc& p : r.proxies) {
        const ages_stream_cell_desc &s = r.cells[p.source_cell], &c = r.cells[p.proxy_cell];
        if (c.level != INT32_MAX)
            EXPECT(c.bounds.min.x <= s.content.min.x && c.bounds.max.x >= s.content.max.x);
    }
    report("gen.proxies.square_grid", "proxies placed in a square grid cover their sources");
}

void cycles()
{
    Host host;
    Input in = scene(2);
    add_small(in, 50, 50, 0);
    // A parent in the same grid.
    in.proxy_layers = {{ages_name_id("a"), 1, 1, kSpatialLayer}, {ages_name_id("b"), 1, kNone, kSpatialLayer}};
    EXPECT(run(host, in).code == AGES_ERR_INVALID_ARG);
    // Layers that are each other's parent.
    in.proxy_layers = {{ages_name_id("a"), 1, 1, kSpatialLayer}, {ages_name_id("b"), 2, 0, kSpatialLayer}};
    EXPECT(run(host, in).code == AGES_ERR_INVALID_ARG);
    // Its own parent.
    in.proxy_layers = {{ages_name_id("a"), 1, 0, kSpatialLayer}};
    EXPECT(run(host, in).code == AGES_ERR_INVALID_ARG);
    // No layer cycle, but grid 1 feeds grid 2 and grid 2 feeds grid 1.
    in.proxy_layers = {{ages_name_id("a"), 1, 1, kSpatialLayer},
                       {ages_name_id("b"), 2, kNone, kSpatialLayer},
                       {ages_name_id("c"), 2, 3, kSpatialLayer},
                       {ages_name_id("d"), 1, kNone, kSpatialLayer}};
    EXPECT(run(host, in).code == AGES_ERR_INVALID_ARG);
    // Parents may feed a grid with a lower index.
    in.proxy_layers = {{ages_name_id("a"), 2, 1, kSpatialLayer}, {ages_name_id("b"), 1, kNone, kSpatialLayer}};
    const Result r = run(host, in);
    EXPECT(r.code == AGES_OK && r.proxies.size() == 2);
    EXPECT(host.live == 0);
    report("gen.proxies.cycles", "cycles through proxy grids are refused, downward grid order works");
}

}  // namespace

int main()
{
    three_levels();
    shared_parent_and_layer_sets();
    non_spatial();
    square_proxy_grid();
    cycles();
    return finish();
}
