// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The frame through the public table: loading, hysteresis, layers, failures,
// proxies, budgets, ordering and misuse.
#include <math.h>
#include <stdio.h>

#include "ages/core/blob.hpp"
#include "tests/rt_support.hpp"

using namespace rt;

namespace {

constexpr uint32_t kLoad = AGES_STREAM_OP_LOAD, kActivate = AGES_STREAM_OP_ACTIVATE,
                   kDeactivate = AGES_STREAM_OP_DEACTIVATE, kUnload = AGES_STREAM_OP_UNLOAD,
                   kWarmup = AGES_STREAM_OP_PROXY_WARMUP, kShow = AGES_STREAM_OP_PROXY_SHOW,
                   kHide = AGES_STREAM_OP_PROXY_HIDE;

// Ten cells of 100 along x, loading range 150.
Scene line(std::vector<uint32_t> set_of_cell1 = {})
{
    Scene s;
    s.add_grid(100, 150);
    if (!set_of_cell1.empty()) s.add_layer(AGES_STREAM_UNLOADED);
    for (int x = 0; x < 10; ++x) s.add_cell(0, x, 0, x == 1 ? set_of_cell1 : std::vector<uint32_t>());
    return s;
}

ages_stream_config defaults(const Lib& lib)
{
    ages_stream_config c;
    CHECK(lib.api->config_default(lib.ctx, &c) == AGES_OK);
    return c;
}

void loading(const Lib& lib)
{
    CHECK(lib.add_layout(1, line().cook(lib)) == AGES_OK);
    World w(lib, 1);
    CHECK(w.info.cell_count == 10 && w.info.max_commands == 10);
    w.sources = {source(1, 50, 50)};

    w.frame();
    CHECK(w.commands.size() == 3 && w.count(kLoad) == 3);
    CHECK(w.commands[0].index == 0 && w.commands[1].index == 1 && w.commands[2].index == 2);
    CHECK(w.commands[0].payload == (w.commands[0].key ^ 0xABCDull));
    CHECK((w.result.flags & AGES_STREAM_RESULT_QUERIED) && w.result.loads_in_flight == 3);
    CHECK(w.result.cells_wanted == 3 && w.result.performance == AGES_STREAM_PERF_IMMEDIATE);
    CHECK(w.cell(0).pending_op == kLoad && w.cell(0).wanted == 2 && w.cell(0).current == 0);
    CHECK(isinf(w.cell(9).distance) && isinf(w.cell(9).priority));

    w.obey();
    w.frame();  // at most two activations
    CHECK(w.commands.size() == 2 && w.count(kActivate, 0) == 1 && w.count(kActivate, 1) == 1);
    w.obey();
    w.frame();
    CHECK(w.commands.size() == 1 && w.count(kActivate, 2) == 1);
    w.obey();
    w.frame();
    CHECK(w.commands.empty() && w.result.cells_activated == 3 && w.result.performance == AGES_STREAM_PERF_GOOD);
    CHECK(w.result.slow_ratio == 1.0f);
    w.frame();  // nothing changed: no query
    CHECK(w.commands.empty() && !(w.result.flags & AGES_STREAM_RESULT_QUERIED));
    w.frame(AGES_STREAM_FRAME_FORCE_UPDATE);
    CHECK(w.result.flags & AGES_STREAM_RESULT_QUERIED);

    w.sources = {source(1, 450, 50)};
    w.frame();  // out go first, then at most four loads
    CHECK(w.count(kUnload, 0) == 1 && w.count(kUnload, 1) == 1 && w.count(kLoad) == 4);
    CHECK(w.commands[0].op == kUnload && w.commands[1].op == kUnload);
    CHECK(isinf(w.commands[0].priority) && w.commands[2].priority >= 0);
    w.obey();
    w.run(10);
    for (uint32_t c = 0; c < 10; ++c) CHECK(w.cell(c).current == (c >= 2 && c <= 6 ? 2 : 0));

    // Turned off again: everything goes.
    w.sources.clear();
    w.run(5);
    for (uint32_t c = 0; c < 10; ++c) CHECK(w.cell(c).current == 0);
    CHECK(lib.api->world_destroy(lib.ctx, w.handle) == AGES_OK);
}

void hysteresis(const Lib& lib)
{
    ages_stream_config config = defaults(lib);
    config.unload_range_scale = 1.5f;  // keep within 225
    World w(lib, 1, &config);
    w.sources = {source(1, 50, 50)};
    w.run(5);
    w.sources = {source(1, 320, 50)};  // cell 0 is 220 away
    w.run(5);
    CHECK(w.cell(0).current == 2 && w.cell(0).wanted == 2);
    CHECK(w.cell(5).wanted == 0);  // hysteresis never loads: 180 away
    w.sources = {source(1, 340, 50)};
    w.run(5);
    CHECK(w.cell(0).current == 0);
    CHECK(lib.api->world_destroy(lib.ctx, w.handle) == AGES_OK);
}

void layers(const Lib& lib)
{
    CHECK(lib.add_layout(2, line({0}).cook(lib)) == AGES_OK);
    World w(lib, 2);
    w.sources = {source(1, 50, 50)};
    w.run(6);
    CHECK(w.cell(0).current == 2 && w.cell(1).current == 0 && w.cell(1).wanted == 0);
    CHECK(w.set_layer(0, AGES_STREAM_ACTIVATED) == AGES_OK);
    w.frame();
    CHECK(w.count(kLoad, 1) == 1 && w.commands.size() == 1);
    w.obey();
    w.run(3);
    CHECK(w.cell(1).current == 2);
    int32_t state = -5;
    CHECK(lib.api->layers_get_state(lib.ctx, w.handle, 0, view_of(&state, 1)) == AGES_OK && state == 2);
    CHECK(w.set_layer(0, AGES_STREAM_LOADED) == AGES_OK);
    w.frame();
    CHECK(w.count(kDeactivate, 1) == 1 && w.commands.size() == 1);
    w.obey();
    w.run(2);
    CHECK(w.cell(1).current == 1);
    CHECK(w.set_layer(0, AGES_STREAM_UNLOADED) == AGES_OK);
    w.frame();
    CHECK(w.count(kUnload, 1) == 1);
    CHECK(w.set_layer(7, 0) == AGES_ERR_INVALID_ARG && w.set_layer(0, 3) == AGES_ERR_INVALID_ARG);
    CHECK(lib.api->world_destroy(lib.ctx, w.handle) == AGES_OK);
}

void failures(const Lib& lib)
{
    World w(lib, 1);
    w.sources = {source(1, 50, 50)};
    w.frame();
    w.obey();
    for (ages_stream_cell_report& r : w.reports)
        if (r.cell == 0) r.state = AGES_STREAM_FAILED;
    for (int i = 0; i < 30; ++i) {
        w.frame();
        w.obey();
        CHECK(w.count(kLoad, 0) == 0);
    }
    CHECK(w.cell(0).flags & AGES_STREAM_CELLRT_RETRYING);
    w.frame();
    CHECK(w.count(kLoad, 0) == 1 && (w.commands[0].flags & AGES_STREAM_CMD_RETRY));
    w.obey();
    w.run(3);
    CHECK(w.cell(0).current == 2 && !(w.cell(0).flags & AGES_STREAM_CELLRT_RETRYING));

    // A failed cell that is no longer wanted is forgotten.
    w.sources = {source(1, 850, 50)};
    w.frame();
    w.obey();
    for (ages_stream_cell_report& r : w.reports)
        if (r.cell == 8) r.state = AGES_STREAM_FAILED;
    w.sources.clear();
    w.run(40);
    CHECK(!(w.cell(8).flags & AGES_STREAM_CELLRT_RETRYING) && w.cell(8).current == 0);
    CHECK(lib.api->world_destroy(lib.ctx, w.handle) == AGES_OK);
}

void proxies(const Lib& lib)
{
    Scene s;
    s.add_grid(100, 150);
    const uint32_t coarse = s.add_grid(1000, 2000, AGES_STREAM_GRID_PROXY);
    const uint32_t host_cell = s.add_cell(coarse, 0, 0, {}, AGES_STREAM_CELL_SPATIAL | AGES_STREAM_CELL_2D |
                                          AGES_STREAM_CELL_PROXY);
    const uint32_t fine = s.add_cell(0, 0, 0);
    s.add_proxy(host_cell, fine);
    CHECK(lib.add_layout(3, s.cook(lib)) == AGES_OK);
    World w(lib, 3);
    w.sources = {source(1, 2900, 50)};

    // The holder loads and activates, then the proxy warms up and shows.
    int warmed = -1, shown = -1;
    for (int f = 0; f < 20; ++f) {
        w.frame();
        if (w.count(kWarmup, 0)) {
            CHECK(warmed < 0);
            warmed = f;
        }
        if (w.count(kShow, 0)) {
            CHECK(shown < 0);
            shown = f;
        }
        w.obey();
    }
    CHECK(warmed >= 0 && shown >= warmed + 4 && shown <= warmed + 6);
    CHECK(w.result.proxies_visible == 1 && (w.cell(fine).flags & AGES_STREAM_CELLRT_PROXY_SHOWN));

    // The real cell arrives: the proxy goes once it is active.
    w.sources = {source(1, 50, 50)};
    for (int f = 0; f < 10; ++f) {
        w.frame();
        if (w.count(kHide, 0)) {
            CHECK(w.cell(fine).current == 2);
            break;
        }
        CHECK(w.result.proxies_visible == 1);
        w.obey();
    }
    CHECK(w.result.proxies_visible == 0);
    w.obey();
    w.run(5);

    // Leaving: the unload waits until the proxy is warm, then both happen.
    w.sources = {source(1, 2900, 50)};
    warmed = shown = -1;
    int unloaded = -1;
    for (int f = 0; f < 20; ++f) {
        w.frame();
        if (w.count(kWarmup, 0)) warmed = f;
        if (w.count(kShow, 0)) shown = f;
        if (w.count(kUnload, fine)) unloaded = f;
        w.obey();
    }
    CHECK(warmed == 0 && unloaded >= 4 && shown == unloaded);

    // Blocking: no warmup.
    w.sources = {source(1, 50, 50)};
    w.run(10);
    w.sources = {source(1, 2900, 50)};
    w.frame(AGES_STREAM_FRAME_BLOCKING);
    CHECK(w.count(kUnload, fine) == 1 && w.count(kShow, 0) == 1 && w.count(kWarmup) == 0);
    w.obey();

    // Proxies switched off: the shown one is hidden.
    w.run(3);
    ages_stream_config config = defaults(lib);
    config.flags &= ~AGES_STREAM_CFG_PROXIES;
    CHECK(lib.api->world_set_config(lib.ctx, w.handle, &config) == AGES_OK);
    w.frame();
    CHECK(w.count(kHide, 0) == 1 && w.result.proxies_visible == 0);
    CHECK(lib.api->world_destroy(lib.ctx, w.handle) == AGES_OK);
}

void budgets_and_order(const Lib& lib)
{
    ages_stream_config config = defaults(lib);
    config.max_loads_in_flight = 1;
    config.min_resident_frames = 20;
    World w(lib, 1, &config);
    // The second source matters more: its cells load first.
    w.sources = {source(1, 50, 50), source(2, 850, 50)};
    w.sources[1].priority = 0;
    w.frame();
    CHECK(w.commands.size() == 1 && w.commands[0].index >= 7);
    w.obey();
    w.run(20);
    CHECK(w.cell(0).current == 2 && w.cell(9).current == 2);

    // Resident long enough before leaving.
    w.sources = {source(1, 450, 50)};
    w.run(40);
    w.sources = {source(1, 50, 50)};
    w.run(8);
    w.sources.clear();
    w.frame();
    CHECK(w.count(kUnload, 0) == 0);
    w.obey();
    w.run(40);
    CHECK(w.cell(0).current == 0);

    // A full command view defers.
    w.sources = {source(1, 450, 50)};
    config.max_loads_in_flight = 0;
    CHECK(lib.api->world_set_config(lib.ctx, w.handle, &config) == AGES_OK);
    w.capacity = 2;
    w.frame();
    CHECK(w.commands.size() == 2 && w.result.deferred_count == 3 && (w.result.flags & AGES_STREAM_RESULT_DEFERRED));
    w.obey();
    w.capacity = SIZE_MAX;
    w.frame();
    CHECK(w.count(kLoad) == 3);
    CHECK(lib.api->world_destroy(lib.ctx, w.handle) == AGES_OK);

    // A Loaded-only source never activates; low performance holds activations.
    World quiet(lib, 1);
    quiet.sources = {source(1, 50, 50)};
    quiet.sources[0].target_state = AGES_STREAM_LOADED;
    quiet.run(5);
    CHECK(quiet.cell(0).current == 1 && quiet.cell(0).wanted == 1);
    quiet.sources[0].target_state = AGES_STREAM_ACTIVATED;
    quiet.frame(AGES_STREAM_FRAME_LOW_PERF);
    CHECK(quiet.count(kActivate) == 0);
    quiet.frame();
    CHECK(quiet.count(kActivate) == 2);

    // Blocking source: the library asks the host to block.
    ages_stream_world other = {};
    const ages_stream_world_desc desc = {sizeof desc, 1, 1, nullptr};
    CHECK(lib.api->world_create(lib.ctx, &desc, &other) == AGES_OK);
    CHECK(lib.api->world_destroy(lib.ctx, quiet.handle) == AGES_OK);
    CHECK(lib.api->world_destroy(lib.ctx, other) == AGES_OK);

    Scene s = line();
    s.grids[0].flags = AGES_STREAM_GRID_BLOCK_ON_SLOW;
    CHECK(lib.add_layout(4, s.cook(lib)) == AGES_OK);
    World urgent(lib, 4);
    urgent.sources = {source(1, 50, 50)};
    urgent.sources[0].flags = AGES_STREAM_SRC_BLOCK_ON_SLOW;
    urgent.frame();
    CHECK((urgent.result.flags & AGES_STREAM_RESULT_BLOCK) && (urgent.commands[0].flags & AGES_STREAM_CMD_BLOCKING));
    CHECK(lib.api->world_destroy(lib.ctx, urgent.handle) == AGES_OK);
}

// Heights, 3D cells, grid masks, explicit shapes, sectors and ALL-layers cells.
void shapes_and_heights(const Lib& lib)
{
    Scene s;
    s.add_grid(100, 150, AGES_STREAM_GRID_Z_CULLING);  // columns, culled by content height
    s.add_grid(100, 150, AGES_STREAM_GRID_3D);         // cubes
    const uint32_t column = s.add_cell(0, 0, 0);
    const uint32_t cube = s.add_cell(1, 0, 0, {}, AGES_STREAM_CELL_SPATIAL);
    s.cells[cube].bounds.max.z = 100;
    s.cells[cube].content = s.cells[cube].bounds;
    CHECK(lib.add_layout(10, s.cook(lib)) == AGES_OK);
    World w(lib, 10);
    const auto wanted = [&w](const ages_stream_source& src) {
        w.sources = {src};
        w.frame();
        return std::vector<int>{w.cell(0).wanted, w.cell(1).wanted};
    };
    ages_stream_source high = source(1, 50, 50);
    high.position.z = 500;
    CHECK((wanted(high) == std::vector<int>{0, 0}));
    high.position.z = 200;  // 190 above the column's content, 100 above the cube
    CHECK((wanted(high) == std::vector<int>{0, 2}));
    high.position.z = 150;
    CHECK((wanted(high) == std::vector<int>{2, 2}));
    high.position.z = 500;
    high.flags = AGES_STREAM_SRC_FORCE_2D;
    CHECK((wanted(high) == std::vector<int>{2, 2}));
    high.grid_mask = 1u << column;  // grid 0 only
    CHECK((wanted(high) == std::vector<int>{2, 0}));
    high.flags |= AGES_STREAM_SRC_EXCLUDE_GRIDS;
    CHECK((wanted(high) == std::vector<int>{0, 2}));
    CHECK(lib.api->world_destroy(lib.ctx, w.handle) == AGES_OK);

    CHECK(lib.add_layout(11, line().cook(lib)) == AGES_OK);
    World shaped(lib, 11);
    ages_stream_shape shape = {};
    shape.local_rotation = ages_quat{0, 0, 0, 1};
    shape.local_offset = v3(500, 0, 0);
    shape.radius = 20;
    shaped.shapes = {shape};
    shaped.sources = {source(1, 50, 50)};
    shaped.sources[0].shape_count = 1;
    shaped.frame();
    CHECK(shaped.commands.size() == 1 && shaped.commands[0].index == 5);
    shaped.sources[0].extra_radius = 60;  // reaches 80 either side of x = 550
    shaped.frame();
    CHECK(shaped.cell(4).wanted == 2 && shaped.cell(6).wanted == 2 && shaped.cell(3).wanted == 0);
    // A narrow sector turned to face +x (forward is +y).
    shaped.shapes[0] = shape;
    shaped.shapes[0].local_offset = v3(0, 0, 0);
    shaped.shapes[0].flags = AGES_STREAM_SHAPE_SECTOR;
    shaped.shapes[0].sector_angle = 1.0f;
    shaped.shapes[0].radius = 150;
    const float half = sqrtf(0.5f);
    shaped.sources = {source(1, 450, 50)};
    shaped.sources[0].shape_count = 1;
    shaped.sources[0].rotation = ages_quat{0, 0, -half, half};
    shaped.frame();
    CHECK(shaped.cell(4).wanted == 2 && shaped.cell(6).wanted == 2 && shaped.cell(2).wanted == 0);
    CHECK(lib.api->world_destroy(lib.ctx, shaped.handle) == AGES_OK);

    for (const uint32_t flags : {0u, AGES_STREAM_LAYOUT_LAYER_AND}) {
        Scene two;
        two.flags = flags;
        two.add_grid(100, 150);
        two.add_layer(AGES_STREAM_ACTIVATED);
        two.add_layer(AGES_STREAM_UNLOADED);
        two.add_cell(0, 0, 0, {0, 1});
        CHECK(lib.add_layout(12 + flags, two.cook(lib)) == AGES_OK);
        World both(lib, 12 + flags);
        both.sources = {source(1, 50, 50)};
        both.frame();
        CHECK(both.cell(0).wanted == (flags ? 0 : 2));
        CHECK(lib.api->world_destroy(lib.ctx, both.handle) == AGES_OK);
    }
}

void misuse(const Lib& lib)
{
    int64_t value = 0;
    CHECK(lib.desc->query(lib.ctx, "max_worlds", &value) == AGES_OK && value == 64);
    CHECK(lib.desc->query(lib.ctx, "max_sources", &value) == AGES_OK && value == 64);
    CHECK(lib.desc->query(lib.ctx, "layout_version", &value) == AGES_OK && value == 1);
    CHECK(lib.desc->query(lib.ctx, "nope", &value) == AGES_ERR_NOT_FOUND);

    ages_stream_world handle = {};
    ages_stream_world_desc desc = {sizeof desc, 1, 999, nullptr};
    CHECK(lib.api->world_create(lib.ctx, &desc, &handle) == AGES_ERR_NOT_FOUND);
    CHECK(lib.api->layout_unregister(lib.ctx, 999) == AGES_ERR_NOT_FOUND);
    desc.layout_asset_id = 1;
    CHECK(lib.api->world_create(lib.ctx, &desc, &handle) == AGES_OK);
    CHECK(lib.api->layout_unregister(lib.ctx, 1) == AGES_ERR_STATE);
    CHECK(lib.add_layout(1, line().cook(lib)) == AGES_OK);  // the same layout again
    Scene other = line();
    other.cells.pop_back();
    CHECK(lib.add_layout(1, other.cook(lib)) == AGES_ERR_STATE);

    const ages_stream_frame frame = {sizeof frame, 1, 1.0, 0.016f, 0};
    std::vector<ages_stream_source> sources = {source(1, 50, 50)};
    const std::vector<ages_stream_shape> shapes;
    std::vector<ages_stream_command> commands(16);
    ages_stream_frame_result result = {};
    result.size = sizeof result;
    result.version = 1;
    const auto end = [&] { return lib.api->update_end(lib.ctx, handle, view_of(commands.data(), 16), &result); };
    uint32_t jobs = 0;
    const auto begin = [&] {
        return lib.api->update_begin(lib.ctx, handle, &frame, cview(sources), cview(shapes), &jobs);
    };
    CHECK(end() == AGES_ERR_STATE);
    CHECK(lib.api->update_range(lib.ctx, handle, 0, 0, 0) == AGES_ERR_STATE);
    sources[0].position.x = NAN;
    CHECK(begin() == AGES_ERR_INVALID_ARG);
    sources = {source(1, 0, 0), source(1, 9, 9)};
    CHECK(begin() == AGES_ERR_INVALID_ARG);
    sources = {source(1, 50, 50)};
    sources[0].shape_count = 1;  // no such shape
    CHECK(begin() == AGES_ERR_INVALID_ARG);
    sources[0].shape_count = 0;
    CHECK(begin() == AGES_OK && jobs > 0);
    const uint32_t job_count = jobs;
    CHECK(begin() == AGES_ERR_STATE && jobs == 0);  // a failed call reports no work
    jobs = job_count;
    CHECK(end() == AGES_ERR_STATE);  // the range work is missing
    CHECK(lib.api->cells_report(lib.ctx, handle, cview(std::vector<ages_stream_cell_report>())) == AGES_ERR_STATE);
    const ages_stream_config config = defaults(lib);
    CHECK(lib.api->world_set_config(lib.ctx, handle, &config) == AGES_ERR_STATE);
    Bytes blob;
    const ages_writer w = writer(&blob);
    CHECK(lib.desc->state_save(lib.ctx, &w) == AGES_ERR_STATE);
    CHECK(lib.api->update_range(lib.ctx, handle, 0, jobs + 1, 0) == AGES_ERR_INVALID_ARG);
    CHECK(lib.api->update_range(lib.ctx, handle, 0, jobs, 0) == AGES_OK);
    CHECK(end() == AGES_OK);
    const std::vector<ages_stream_cell_report> bad = {{99, 1}};
    CHECK(lib.api->cells_report(lib.ctx, handle, cview(bad)) == AGES_ERR_INVALID_ARG);

    CHECK(lib.api->world_destroy(lib.ctx, handle) == AGES_OK);
    CHECK(lib.api->world_destroy(lib.ctx, handle) == AGES_ERR_INVALID_HANDLE);
    CHECK(end() == AGES_ERR_INVALID_HANDLE);
    CHECK(lib.api->layout_unregister(lib.ctx, 1) == AGES_OK);

    ages_stream_world many[64], one_more;
    desc.layout_asset_id = 2;
    for (ages_stream_world& h : many) CHECK(lib.api->world_create(lib.ctx, &desc, &h) == AGES_OK);
    CHECK(lib.api->world_create(lib.ctx, &desc, &one_more) == AGES_ERR_OUT_OF_MEMORY);
    for (ages_stream_world& h : many) CHECK(lib.api->world_destroy(lib.ctx, h) == AGES_OK);
}

// Every allocation may fail: an error comes back and nothing leaks.
void out_of_memory()
{
    Host host;
    Bytes layout, state;
    {
        Lib lib(host);
        layout = grid_scene(8).cook(lib);
        CHECK(lib.add_layout(1, layout) == AGES_OK);
        World w(lib, 1);
        w.sources = {source(1, 200, 200)};
        w.run(10);
        state = lib.save();
    }
    CHECK(host.live == 0);
    for (long fail = 0;; ++fail) {
        bool done = false;
        {
            Lib lib(host);
            host.fail_after = fail;
            ages_result r = lib.add_layout(1, layout);
            if (r == AGES_OK) r = lib.load(state);
            host.fail_after = -1;
            CHECK(r == AGES_OK || r == AGES_ERR_OUT_OF_MEMORY);
            done = r == AGES_OK;
        }
        CHECK(host.live == 0);
        if (done) break;
        CHECK(fail < 2000);
    }
}

}  // namespace

int main()
{
    Host host;
    {
        Lib lib(host);
        loading(lib);
        hysteresis(lib);
        layers(lib);
        failures(lib);
        proxies(lib);
        budgets_and_order(lib);
        shapes_and_heights(lib);
        misuse(lib);
    }
    CHECK(host.live == 0);
    out_of_memory();
    printf("AGES-PASS ws-a.2-runtime load, hysteresis, layers, retry, proxies, budgets, shapes, heights, misuse, OOM\n");
    return 0;
}
