// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the runtime tests: a host, the plugin through its public table, a
// scene builder and a minimal "engine" that executes commands.
#ifndef AGES_STREAM_RT_SUPPORT_HPP
#define AGES_STREAM_RT_SUPPORT_HPP

#include <math.h>
#include <string.h>

#include <vector>

#include "ages/ages_stream.h"
#include "ages/core/rng.hpp"
#include "tests/test_support.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace rt {

using Bytes = std::vector<uint8_t>;

inline ages_vec3 v3(float x, float y, float z) { return ages_vec3{x, y, z}; }

// Ground plane x/y, z up.
struct Host : TestHost {
    Host()
    {
        space.right = v3(1, 0, 0);
        space.forward = v3(0, 1, 0);
        space.up = v3(0, 0, 1);
        space.meters_per_unit = 1.0f;
    }
};

template <class T>
ages_cview cview(const std::vector<T>& v)
{
    ages_cview c = {};
    c.data = v.data();
    c.count = v.size();
    c.stride = sizeof(T);
    return c;
}

template <class T>
ages_view view_of(T* data, size_t count)
{
    ages_view v = {};
    v.data = data;
    v.count = count;
    v.stride = sizeof(T);
    return v;
}

inline ages_result AGES_CALL append_bytes(void* user, const void* data, uint64_t size)
{
    Bytes* out = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out->insert(out->end(), p, p + size);
    return AGES_OK;
}
inline ages_writer writer(Bytes* out) { return ages_writer{out, append_bytes}; }

struct Lib {
    Host& host;
    const ages_plugin_desc* desc;
    const ages_stream_api* api;
    ages_plugin_ctx* ctx = nullptr;
    bool owned = true;

    explicit Lib(Host& h) : host(h), desc(ages_plugin_get(AGES_ABI_MAJOR))
    {
        CHECK(desc);
        api = static_cast<const ages_stream_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    }
    // Adopts a context created elsewhere (the loader): no init, no shutdown.
    Lib(Host& h, const ages_plugin_desc* d, ages_plugin_ctx* c)
        : host(h), desc(d), api(static_cast<const ages_stream_api*>(d->api)), ctx(c), owned(false)
    {
    }
    ~Lib()
    {
        if (owned) desc->shutdown(ctx);
    }
    Lib(const Lib&) = delete;

    Bytes save() const
    {
        Bytes out;
        const ages_writer w = writer(&out);
        CHECK(desc->state_save(ctx, &w) == AGES_OK);
        return out;
    }
    ages_result load(const Bytes& blob) const { return desc->state_load(ctx, blob.data(), blob.size()); }
    ages_result add_layout(uint64_t id, const Bytes& blob) const
    {
        return api->layout_register(ctx, id, blob.data(), blob.size());
    }
};

/* ---- scenes ---------------------------------------------------------------- */

struct Scene {
    std::vector<ages_stream_grid_desc> grids;
    std::vector<ages_stream_layer_desc> layers;
    std::vector<uint32_t> indices;
    std::vector<ages_stream_cell_desc> cells;
    std::vector<ages_stream_proxy_desc> proxies;
    uint32_t flags = 0;

    uint32_t add_grid(float cell_size, float loading_range, uint32_t grid_flags = 0, int32_t priority = 0)
    {
        ages_stream_grid_desc g = {};
        g.name_id = uint32_t(grids.size()) + 1;
        g.kind = AGES_STREAM_GRID_LOOSE;
        g.cell_size = cell_size;
        g.loading_range = loading_range;
        g.priority = priority;
        g.flags = grid_flags;
        g.proxy_source_grid = AGES_STREAM_NONE;
        grids.push_back(g);
        return uint32_t(grids.size()) - 1;
    }
    uint32_t add_layer(int32_t initial, uint32_t parent = AGES_STREAM_NONE, int32_t priority = 0)
    {
        layers.push_back({uint32_t(layers.size()) + 100, parent, initial, priority});
        return uint32_t(layers.size()) - 1;
    }
    // A square cell at grid coordinate (x, y) with the grid's cell size.
    uint32_t add_cell(uint32_t grid, int32_t x, int32_t y, std::vector<uint32_t> set = {},
                      uint32_t cell_flags = AGES_STREAM_CELL_SPATIAL | AGES_STREAM_CELL_2D)
    {
        const float s = grids[grid].cell_size;
        ages_stream_cell_desc c = {};
        c.key = (uint64_t(grid + 1) << 56) | (uint64_t(set.empty() ? 0 : set[0] + 1) << 44) |
                (uint64_t(uint32_t(x + 4096)) << 22) | uint64_t(uint32_t(y + 4096));
        if (cell_flags & AGES_STREAM_CELL_ALWAYS_LOADED) c.key |= 1ull << 55;
        c.payload = c.key ^ 0xABCDull;
        c.bounds.min = v3(float(x) * s, float(y) * s, 0);
        c.bounds.max = v3(float(x + 1) * s, float(y + 1) * s, 10);
        c.content = c.bounds;
        c.grid = grid;
        c.level = (cell_flags & AGES_STREAM_CELL_ALWAYS_LOADED) ? INT32_MAX : 0;
        c.coord[0] = x;
        c.coord[1] = y;
        c.layer_first = uint32_t(indices.size());
        c.layer_count = uint32_t(set.size());
        for (uint32_t layer : set) indices.push_back(layer);
        c.flags = cell_flags;
        cells.push_back(c);
        return uint32_t(cells.size()) - 1;
    }
    void add_proxy(uint32_t proxy_cell, uint32_t source_cell)
    {
        ages_stream_proxy_desc p = {};
        p.payload = 0x5000000ull + proxies.size();
        p.proxy_cell = proxy_cell;
        p.source_cell = source_cell;
        proxies.push_back(p);
    }

    ages_stream_layout_desc desc() const
    {
        ages_stream_layout_desc d = {};
        d.size = sizeof d;
        d.version = 1;
        d.grids = cview(grids);
        d.layers = cview(layers);
        d.layer_indices = cview(indices);
        d.cells = cview(cells);
        d.proxies = cview(proxies);
        d.flags = flags;
        return d;
    }
    Bytes cook(const Lib& lib) const
    {
        Bytes out;
        const ages_writer w = writer(&out);
        const ages_stream_layout_desc d = desc();
        CHECK(lib.api->layout_cook(lib.ctx, &d, &w) == AGES_OK);
        return out;
    }
};

// n x n cells of 100 (range 250), a proxy grid of 400 cells (range 900) with one
// proxy per fine cell, two layers and one always-loaded cell. `skip` leaves out
// every skip-th fine cell (0 = none), as a re-cook after deletions would.
inline Scene grid_scene(int n, uint32_t skip = 0, float range = 250, float proxy_range = 900)
{
    Scene s;
    s.add_grid(100, range);
    const uint32_t coarse = s.add_grid(400, proxy_range, AGES_STREAM_GRID_PROXY);
    s.grids[coarse].proxy_source_grid = 0;
    const uint32_t event = s.add_layer(AGES_STREAM_UNLOADED);
    const uint32_t night = s.add_layer(AGES_STREAM_ACTIVATED);
    const int m = (n + 3) / 4;
    std::vector<uint32_t> hosts;
    for (int y = 0; y < m; ++y)
        for (int x = 0; x < m; ++x) hosts.push_back(s.add_cell(coarse, x, y, {}, AGES_STREAM_CELL_SPATIAL |
                                                               AGES_STREAM_CELL_2D | AGES_STREAM_CELL_PROXY));
    s.add_cell(0, -1, -1, {}, AGES_STREAM_CELL_ALWAYS_LOADED);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const uint32_t i = uint32_t(y * n + x);
            if (skip && i % skip == 3) continue;
            std::vector<uint32_t> set;
            if (i % 7 == 1) set = {event};
            else if (i % 11 == 2) set = {night};
            const uint32_t c = s.add_cell(0, x, y, set);
            s.add_proxy(hosts[uint32_t((y / 4) * m + x / 4)], c);
        }
    return s;
}

/* ---- the engine ------------------------------------------------------------ */

inline ages_stream_source source(uint64_t id, float x, float y)
{
    ages_stream_source s = {};
    s.id = id;
    s.position = v3(x, y, 0);
    s.rotation = ages_quat{0, 0, 0, 1};
    s.target_state = AGES_STREAM_ACTIVATED;
    s.priority = 128;
    return s;
}

struct World {
    const Lib& lib;
    ages_stream_world handle = {};
    ages_stream_world_info info = {};
    std::vector<ages_stream_source> sources;
    std::vector<ages_stream_shape> shapes;
    std::vector<ages_stream_command> commands;
    std::vector<ages_stream_cell_report> reports;  // for the next frame
    ages_stream_frame_result result = {};
    double time = 0;
    size_t capacity = SIZE_MAX;  // of the command view

    World(const Lib& l, uint64_t asset, const ages_stream_config* config = nullptr) : lib(l)
    {
        const ages_stream_world_desc d = {sizeof d, 1, asset, config};
        CHECK(lib.api->world_create(lib.ctx, &d, &handle) == AGES_OK);
        refresh_info();
    }
    // Attach to a world restored by state_load.
    World(const Lib& l, ages_stream_world existing) : lib(l), handle(existing) { refresh_info(); }

    void refresh_info()
    {
        info.size = sizeof info;
        info.version = 1;
        CHECK(lib.api->world_get_info(lib.ctx, handle, &info) == AGES_OK);
    }
    ages_result report(const std::vector<ages_stream_cell_report>& r) const
    {
        return lib.api->cells_report(lib.ctx, handle, cview(r));
    }
    ages_result set_layer(uint32_t layer, int32_t state) const
    {
        const std::vector<ages_stream_layer_state> s = {{layer, state}};
        return lib.api->layers_set_state(lib.ctx, handle, cview(s));
    }
    ages_stream_cell_runtime cell(uint32_t c) const
    {
        ages_stream_cell_runtime out = {};
        CHECK(lib.api->cells_read(lib.ctx, handle, c, view_of(&out, 1)) == AGES_OK);
        return out;
    }

    // One frame: pending reports, then update. `jobs` splits the range work.
    void frame(uint32_t flags = 0, uint32_t jobs = 3)
    {
        CHECK(report(reports) == AGES_OK);
        reports.clear();
        time += 1.0 / 60.0;
        const ages_stream_frame f = {sizeof f, 1, time, 1.0f / 60.0f, flags};
        uint32_t count = 0;
        CHECK(lib.api->update_begin(lib.ctx, handle, &f, cview(sources), cview(shapes), &count) == AGES_OK);
        for (uint32_t j = jobs; j-- > 0;)  // any order
            CHECK(lib.api->update_range(lib.ctx, handle, uint32_t(uint64_t(count) * j / jobs),
                                        uint32_t(uint64_t(count) * (j + 1) / jobs), 0) == AGES_OK);
        commands.resize(capacity == SIZE_MAX ? info.max_commands : capacity);
        const ages_view view = view_of(commands.data(), commands.size());
        result.size = sizeof result;
        result.version = 1;
        CHECK(lib.api->update_end(lib.ctx, handle, view, &result) == AGES_OK);
        commands.resize(size_t(result.command_count));
    }
    // Every cell op of the last frame finishes before the next one.
    void obey()
    {
        for (const ages_stream_command& c : commands) {
            if (c.op == AGES_STREAM_OP_LOAD || c.op == AGES_STREAM_OP_DEACTIVATE)
                reports.push_back({c.index, AGES_STREAM_LOADED});
            else if (c.op == AGES_STREAM_OP_ACTIVATE) reports.push_back({c.index, AGES_STREAM_ACTIVATED});
            else if (c.op == AGES_STREAM_OP_UNLOAD) reports.push_back({c.index, AGES_STREAM_UNLOADED});
        }
    }
    void run(int frames)
    {
        for (int i = 0; i < frames; ++i) {
            frame();
            obey();
        }
    }
    // Commands of the last frame with this op and index.
    int count(uint32_t op, uint32_t index = AGES_STREAM_NONE) const
    {
        int n = 0;
        for (const ages_stream_command& c : commands)
            n += c.op == op && (index == AGES_STREAM_NONE || c.index == index);
        return n;
    }
};

}  // namespace rt

#endif
