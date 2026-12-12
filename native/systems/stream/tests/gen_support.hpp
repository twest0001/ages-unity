// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the gen_* tests: a host that counts memory, logs and fans out over
// threads, an input builder for `generate`, and AGES-PASS / AGES-FAIL reporting.
#ifndef AGES_STREAM_TESTS_GEN_SUPPORT_HPP
#define AGES_STREAM_TESTS_GEN_SUPPORT_HPP

#include <atomic>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <thread>
#include <vector>

#include "ages/core/rng.hpp"
#include "src/gen.hpp"

namespace gentest {

// ---- reporting: one line per acceptance item ---------------------------------
inline int g_failures = 0;  // in the current item
inline int g_failed_items = 0;

#define EXPECT(cond)                                                                        \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            if (++gentest::g_failures <= 20)                                                \
                fprintf(stderr, "%s:%d: expected: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                                   \
    } while (0)

#define REQUIRE(cond)                                                                       \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            fprintf(stderr, "%s:%d: required: %s\n", __FILE__, __LINE__, #cond);            \
            printf("AGES-FAIL gen stopped at %s:%d\n", __FILE__, __LINE__);                 \
            exit(1);                                                                        \
        }                                                                                   \
    } while (0)

inline void report(const char* id, const char* detail)
{
    printf("%s %s %s\n", g_failures ? "AGES-FAIL" : "AGES-PASS", id, detail);
    if (g_failures) ++g_failed_items;
    g_failures = 0;
}
inline int finish() { return g_failed_items ? 1 : 0; }

// ---- host ---------------------------------------------------------------------
struct Host {
    ages_space space = {};
    ages_host_api api = {};
    long live = 0;
    uint64_t bytes = 0, peak = 0;
    long fail_after = -1;  // allocations left before they start failing
    long warnings = 0, errors = 0;
    uint32_t workers = 1;

    explicit Host(uint32_t worker_count = 1) : workers(worker_count)
    {
        space.size = sizeof space;
        space.version = AGES_SPACE_VERSION;
        space.right = {1, 0, 0};  // u = x, v = z, h = y
        space.up = {0, 1, 0};
        space.forward = {0, 0, 1};
        space.handedness = AGES_HANDED_LEFT;
        space.meters_per_unit = 1.0f;
        api.size = sizeof api;
        api.version = AGES_HOST_API_VERSION;
        api.user = this;
        api.space = &space;
        api.mem_alloc = alloc_fn;
        api.mem_free = free_fn;
        api.log = log_fn;
        api.parallel_for = parallel_fn;
    }
    static void* AGES_CALL alloc_fn(void* user, uint64_t size, uint64_t align, uint32_t)
    {
        Host* h = static_cast<Host*>(user);
        if (h->fail_after == 0 || align > 16) return nullptr;
        if (h->fail_after > 0) --h->fail_after;
        uint64_t* p = static_cast<uint64_t*>(malloc(size_t(size) + 16));
        if (!p) return nullptr;
        p[0] = size;
        ++h->live;
        h->bytes += size;
        if (h->bytes > h->peak) h->peak = h->bytes;
        return p + 2;
    }
    static void AGES_CALL free_fn(void* user, void* ptr)
    {
        if (!ptr) return;
        Host* h = static_cast<Host*>(user);
        uint64_t* p = static_cast<uint64_t*>(ptr) - 2;
        --h->live;
        h->bytes -= p[0];
        free(p);
    }
    static void AGES_CALL log_fn(void* user, int32_t level, const char*, const char* message)
    {
        Host* h = static_cast<Host*>(user);
        if (getenv("GEN_TEST_LOG")) fprintf(stderr, "log %d: %s\n", level, message);
        if (level == AGES_LOG_WARN) ++h->warnings;
        if (level == AGES_LOG_ERROR) ++h->errors;
    }
    static void AGES_CALL parallel_fn(void* user, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user)
    {
        const Host* h = static_cast<const Host*>(user);
        if (h->workers <= 1) {
            fn(fn_user, 0, count, 0);
            return;
        }
        std::atomic<uint32_t> next{0};
        std::vector<std::thread> threads;
        for (uint32_t w = 0; w < h->workers; ++w)
            threads.emplace_back([&, w] {
                for (uint32_t at = next.fetch_add(grain); at < count; at = next.fetch_add(grain))
                    fn(fn_user, at, count - at < grain ? count : at + grain, w);
            });
        for (std::thread& t : threads) t.join();
    }
};

// ---- input --------------------------------------------------------------------
inline ages_stream_aabb box(float x0, float y0, float z0, float x1, float y1, float z1)
{
    return ages_stream_aabb{{x0, y0, z0}, {x1, y1, z1}};
}

inline ages_stream_grid_desc grid(const char* name, int32_t kind, float cell_size, uint32_t flags = 0)
{
    ages_stream_grid_desc g = {};
    g.name_id = ages_name_id(name);
    g.kind = kind;
    g.cell_size = cell_size;
    g.loading_range = cell_size * 2;
    g.flags = flags;
    g.proxy_source_grid = AGES_STREAM_NONE;
    return g;
}

inline ages_stream_gen_object object(const ages_stream_aabb& bounds, uint32_t grid_index = 0,
                                     uint32_t flags = AGES_STREAM_OBJ_SPATIAL,
                                     uint32_t proxy_layer = AGES_STREAM_NONE)
{
    ages_stream_gen_object o = {};
    o.bounds = bounds;
    o.grid = grid_index;
    o.proxy_layer = proxy_layer;
    o.flags = flags;
    return o;
}

struct Input {
    std::vector<ages_stream_grid_desc> grids;
    std::vector<ages_stream_layer_desc> layers;
    std::vector<uint32_t> layer_indices;
    std::vector<ages_stream_gen_object> objects;
    std::vector<ages_stream_gen_ref> refs;
    std::vector<ages_stream_gen_proxy_layer> proxy_layers;
    uint32_t flags = 0;
    uint32_t bounds_mode = AGES_STREAM_BOUNDS_CELL;

    template <class T>
    static ages_cview view(const std::vector<T>& v)
    {
        return ages_cview{v.data(), v.size(), sizeof(T), 0};
    }
    ages_stream_gen_input desc() const
    {
        ages_stream_gen_input d = {};
        d.size = sizeof d;
        d.version = 1;
        d.grids = view(grids);
        d.layers = view(layers);
        d.layer_indices = view(layer_indices);
        d.objects = view(objects);
        d.references = view(refs);
        d.proxy_layers = view(proxy_layers);
        d.flags = flags;
        d.bounds_mode = bounds_mode;
        return d;
    }
};

struct Result {
    ages_result code = AGES_OK;
    std::vector<ages_stream_cell_desc> cells;
    std::vector<uint32_t> layer_indices, object_cells, object_clusters;
    std::vector<ages_stream_proxy_desc> proxies;
    uint64_t cluster_count = 0;
};

inline ages_stream_gen_output empty_output()
{
    ages_stream_gen_output o = {};
    o.size = sizeof o;
    o.version = 1;
    return o;
}

template <class T>
ages_view mut_view(std::vector<T>& v)
{
    return ages_view{v.data(), v.size(), sizeof(T), 0};
}

// The two calls a host makes: sizes, then data.
inline Result run(Host& host, const Input& in)
{
    Result r;
    const ages_stream_gen_input desc = in.desc();
    ages_stream_gen_output out = empty_output();
    r.code = ages::stream::generate(&host.api, &desc, &out);
    if (r.code != AGES_ERR_BUFFER_TOO_SMALL) return r;
    r.cells.resize(out.cell_count);
    r.layer_indices.resize(out.layer_index_count);
    r.proxies.resize(out.proxy_count);
    r.object_cells.resize(in.objects.size());
    r.object_clusters.resize(in.objects.size());
    out.cells = mut_view(r.cells);
    out.layer_indices = mut_view(r.layer_indices);
    out.proxies = mut_view(r.proxies);
    out.object_cells = mut_view(r.object_cells);
    out.object_clusters = mut_view(r.object_clusters);
    r.code = ages::stream::generate(&host.api, &desc, &out);
    r.cluster_count = out.cluster_count;
    return r;
}

template <class T>
bool same_bytes(const std::vector<T>& a, const std::vector<T>& b)
{
    return a.size() == b.size() && (a.empty() || memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

inline float uniform(ages::Rng& rng, float lo, float hi) { return lo + (hi - lo) * rng.next_float(); }

}  // namespace gentest

#endif
