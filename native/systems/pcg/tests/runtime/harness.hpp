// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A host and helpers for the runtime tests. The library is linked in directly
// and driven only through its plugin descriptor and function table; the stub
// kinds are added to the context's registries.
#ifndef AGES_PCG_TEST_HARNESS_HPP
#define AGES_PCG_TEST_HARNESS_HPP

#include <string.h>
#include <time.h>

#include <atomic>
#include <functional>
#include <map>
#include <vector>
#ifndef _WIN32
#include <thread>
#endif

#include "graph_builder.hpp"
#include "src/internal.hpp"
#include "stub_nodes.hpp"
#include "test_support.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace pcgtest {

using ages::pcg::stub_id;

struct Host : TestHost {
    std::atomic<long> blocks{0};
    std::atomic<long> errors{0};
    // Error lines since clear_errors(), joined by '\n' (truncated to the buffer).
    std::atomic_flag error_lock = ATOMIC_FLAG_INIT;
    char error_text[2048] = {};
    uint32_t workers = 1;
    bool quiet = false;
    std::atomic<long> failed{0};  // allocations refused because of fail_after
    bool fail_once = false;       // refuse only that one allocation

    Host()
    {
        space.up = ages_vec3{0, 0, 1};
        space.forward = ages_vec3{1, 0, 0};
        space.right = ages_vec3{0, -1, 0};
        space.handedness = AGES_HANDED_RIGHT;
        space.meters_per_unit = 1.0f;
        api.mem_alloc = allocate;
        api.mem_free = release;
        api.log = log_line;
        api.time_ns = now;
        api.parallel_for = parallel_for;
        api.worker_count = worker_count;
    }
    static Host* of(void* user) { return static_cast<Host*>(static_cast<TestHost*>(user)); }
    static void* AGES_CALL allocate(void* user, uint64_t size, uint64_t align, uint32_t)
    {
        Host* h = of(user);
        if (h->fail_after == 0) {
            ++h->failed;
            if (h->fail_once) h->fail_after = -1;
            return nullptr;
        }
        if (h->fail_after > 0) --h->fail_after;  // only single-threaded tests set it
        if (align < sizeof(void*)) align = sizeof(void*);
        if (size > (1ull << 32)) return nullptr;
        void* raw = malloc(size_t(size + align + sizeof(void*)));
        if (!raw) return nullptr;
        const uintptr_t at = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
        reinterpret_cast<void**>(at)[-1] = raw;
        h->blocks.fetch_add(1);
        return reinterpret_cast<void*>(at);
    }
    static void AGES_CALL release(void* user, void* ptr)
    {
        if (!ptr) return;
        of(user)->blocks.fetch_sub(1);
        free(static_cast<void**>(ptr)[-1]);
    }
    static void AGES_CALL log_line(void* user, int32_t level, const char* system, const char* message)
    {
        Host* h = of(user);
        if (level >= AGES_LOG_ERROR) {
            h->errors.fetch_add(1);
            while (h->error_lock.test_and_set(std::memory_order_acquire)) {
            }
            const size_t used = strlen(h->error_text);
            snprintf(h->error_text + used, sizeof h->error_text - used, "%s\n", message);
            h->error_lock.clear(std::memory_order_release);
        }
        if (level >= AGES_LOG_WARN && !h->quiet) fprintf(stderr, "[%s] %s\n", system, message);
    }
    static uint64_t AGES_CALL now(void*)
    {
        timespec t = {};
        clock_gettime(CLOCK_MONOTONIC, &t);
        return uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_nsec);
    }
    static void AGES_CALL parallel_for(void* user, uint32_t count, uint32_t, ages_range_fn fn, void* fn_user)
    {
        Host* h = of(user);
        for (uint32_t i = count; i-- > 0;) fn(fn_user, i, i + 1, i % h->workers);
    }
    static uint32_t AGES_CALL worker_count(void* user) { return of(user)->workers; }
};

struct Run {
    int32_t status = AGES_PCG_STATUS_IDLE;
    uint32_t waves = 0;
    ages_pcg_exec_stats stats = {};
};

typedef std::function<void(const ages_pcg_query&, ages_pcg_query_result&)> Answer;

struct Pcg {
    Host host;
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_pcg_api* api = nullptr;

    Pcg()
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        api = static_cast<const ages_pcg_api*>(desc->api);
        ages::pcg::register_stubs(ctx->nodes, ctx->data);
    }
    // A context some loader owns: set desc, ctx and api with use().
    struct External {};
    explicit Pcg(External) : external(true) {}
    void use(const ages_plugin_desc* d, ages_plugin_ctx* c)
    {
        desc = d;
        ctx = c;
        api = static_cast<const ages_pcg_api*>(d->api);
    }
    bool external = false;
    ~Pcg()
    {
        if (external) return;
        desc->shutdown(ctx);
        if (host.blocks.load()) {
            fprintf(stderr, "leaked %ld blocks\n", host.blocks.load());
            exit(1);
        }
    }

    ages_pcg_asset_info asset(uint64_t id, const std::vector<uint8_t>& blob)
    {
        ages_pcg_asset_info info = {};
        info.size = sizeof info;
        CHECK(api->asset_register(ctx, id, ages_cview{blob.data(), blob.size(), 1, 0}, &info) == AGES_OK);
        return info;
    }
    std::vector<ages_pcg_diag> diagnostics(uint64_t id)
    {
        uint32_t n = 0;
        api->asset_diagnostics(ctx, id, nullptr, 0, &n);
        std::vector<ages_pcg_diag> out(n);
        CHECK(api->asset_diagnostics(ctx, id, out.data(), n, &n) == AGES_OK);
        return out;
    }
    ages_pcg_world world(uint32_t flags = 0)
    {
        ages_pcg_world_desc d = {};
        d.size = sizeof d;
        d.version = AGES_PCG_WORLD_DESC_VERSION;
        d.flags = flags;
        ages_pcg_world w = {};
        CHECK(api->world_create(ctx, &d, &w) == AGES_OK);
        return w;
    }
    // A box volume source tagged "area".
    void volume(ages_pcg_world w, uint64_t id, uint64_t revision, ages_pcg_dvec3 center, ages_pcg_dvec3 half,
                const ages_pcg_dbox* hint = nullptr)
    {
        ages_pcg_volume_desc v = {};
        v.size = sizeof v;
        v.version = AGES_PCG_VOLUME_DESC_VERSION;
        v.half_extents = half;
        v.steepness = 1.0f;
        ages_pcg_source_desc s = {};
        s.size = sizeof s;
        s.version = AGES_PCG_SOURCE_DESC_VERSION;
        s.source_id = id;
        s.revision = revision;
        s.kind = AGES_PCG_SOURCE_VOLUME;
        s.tag_count = 1;
        s.tags[0] = stub_id("area");
        s.transform.rot = ages_pcg_dquat{0, 0, 0, 1};
        s.transform.pos = center;
        s.transform.scale = ages_pcg_dvec3{1, 1, 1};
        s.kind_desc = &v;
        s.dirty_hint = hint;
        CHECK(api->source_set(ctx, w, &s) == AGES_OK);
    }
    // The default generator covers x (right) 0..64 and y (forward) 0..64 less a
    // margin, so a 16 m grid gives 4 x 4 cells.
    static ages_pcg_generator_desc gen_desc(uint64_t asset_id, uint32_t flags = 0, uint32_t grid = 0)
    {
        ages_pcg_generator_desc d = {};
        d.size = sizeof d;
        d.version = AGES_PCG_GENERATOR_DESC_VERSION;
        d.graph_asset_id = asset_id;
        d.user = 77;
        d.transform.rot = ages_pcg_dquat{0, 0, 0, 1};
        d.transform.pos = ages_pcg_dvec3{32, -32, 0};  // right = -y, forward = x
        d.transform.scale = ages_pcg_dvec3{1, 1, 1};
        d.half_extents = ages_pcg_dvec3{31, 31, 8};
        d.seed = 1234;
        d.flags = flags;
        d.default_grid_m = grid;
        return d;
    }
    ages_pcg_generator generator(ages_pcg_world w, const ages_pcg_generator_desc& d)
    {
        ages_pcg_generator g = {};
        CHECK(api->generator_create(ctx, w, &d, &g) == AGES_OK);
        return g;
    }
    void request(ages_pcg_generator g, int32_t what, const ages_pcg_dbox* bounds = nullptr)
    {
        CHECK(api->generator_request(ctx, g, what, bounds) == AGES_OK);
    }
    ages_pcg_generator_info info(ages_pcg_generator g)
    {
        ages_pcg_generator_info i = {};
        i.size = sizeof i;
        CHECK(api->generator_info(ctx, g, &i) == AGES_OK);
        return i;
    }
    std::vector<ages_pcg_node_stat> stats(ages_pcg_generator g)
    {
        uint32_t n = 0;
        api->node_stats(ctx, g, nullptr, 0, &n);
        std::vector<ages_pcg_node_stat> out(n);
        CHECK(api->node_stats(ctx, g, out.data(), n, &n) == AGES_OK);
        return out;
    }
    ages_pcg_node_stat stat(ages_pcg_generator g, uint32_t node)
    {
        for (const ages_pcg_node_stat& s : stats(g))
            if (s.node_index == node) return s;
        return ages_pcg_node_stat{};
    }

    // Answer every pending query, in reverse order and in two submits.
    uint32_t answer(ages_pcg_world w, const Answer& fn)
    {
        std::vector<ages_pcg_query> queries(4096);
        uint32_t n = 0;
        CHECK(api->queries_fetch(ctx, w, queries.data(), uint32_t(queries.size()), &n) == AGES_OK);
        std::vector<ages_pcg_query_result> results;
        for (uint32_t i = n; i-- > 0;) {
            ages_pcg_query_result r = {};
            r.query_id = queries[i].query_id;
            fn(queries[i], r);
            results.push_back(r);
        }
        const uint32_t half = n / 2;
        CHECK(api->queries_submit(ctx, w, results.data(), half) == AGES_OK);
        CHECK(api->queries_submit(ctx, w, results.data() + half, n - half) == AGES_OK);
        return n;
    }

    // One wave. False when there was nothing to run.
    bool wave(ages_pcg_world w, Run& run, uint32_t workers = 1, uint32_t max_items = 0, uint32_t max_cells = 0)
    {
        ages_pcg_exec_params p = {};
        p.size = sizeof p;
        p.version = AGES_PCG_EXEC_PARAMS_VERSION;
        p.worker_count = workers;
        p.max_work_items = max_items;
        p.max_new_cells = max_cells;
        ages_pcg_exec_plan plan = {};
        plan.size = sizeof plan;
        CHECK(api->exec_begin(ctx, w, &p, &plan) == AGES_OK);
        run.status = plan.status;
        if (plan.status != AGES_PCG_STATUS_WORK) return false;
        if (max_items) CHECK(plan.work_count <= max_items);
        run_items(w, plan.work_count, workers);
        ages_pcg_exec_stats s = {};
        s.size = sizeof s;
        CHECK(api->exec_end(ctx, w, &s) == AGES_OK);
        ++run.waves;
        run.stats.tasks_run += s.tasks_run;
        run.stats.tasks_cached += s.tasks_cached;
        run.stats.tasks_culled += s.tasks_culled;
        run.stats.cells_completed += s.cells_completed;
        run.stats.cells_cleaned += s.cells_cleaned;
        run.stats.points_produced += s.points_produced;
        return true;
    }
    void run_items(ages_pcg_world w, uint32_t count, uint32_t workers)
    {
#ifndef _WIN32
        if (workers > 1) {
            std::atomic<uint32_t> next{0};
            std::vector<std::thread> threads;
            for (uint32_t t = 0; t < workers; ++t)
                threads.emplace_back([&, t] {
                    for (uint32_t i = next.fetch_add(1); i < count; i = next.fetch_add(1))
                        CHECK(api->exec_run_range(ctx, w, count - 1 - i, count - i, t) == AGES_OK);
                });
            for (std::thread& t : threads) t.join();
            return;
        }
#else
        (void)workers;  // MinGW test builds run serially
#endif
        for (uint32_t i = count; i-- > 0;) CHECK(api->exec_run_range(ctx, w, i, i + 1, 0) == AGES_OK);
    }
    Run run(ages_pcg_world w, uint32_t workers = 1, uint32_t max_items = 0)
    {
        Run r;
        uint32_t guard = 0;
        while (wave(w, r, workers, max_items)) CHECK(++guard < 100000);
        return r;
    }
    std::vector<ages_pcg_event> events(ages_pcg_world w)
    {
        std::vector<ages_pcg_event> out;
        ages_pcg_event chunk[7];  // small, so partial drains are exercised
        uint32_t n = 0;
        do {
            CHECK(api->events_drain(ctx, w, chunk, 7, &n) == AGES_OK);
            out.insert(out.end(), chunk, chunk + n);
        } while (n);
        return out;
    }
    ages_pcg_batch_info batch(ages_pcg_world w, uint64_t id)
    {
        ages_pcg_batch_info i = {};
        i.size = sizeof i;
        CHECK(api->batch_info(ctx, w, id, &i) == AGES_OK);
        return i;
    }
    std::vector<ages_transform> read_batch(ages_pcg_world w, uint64_t id)
    {
        std::vector<ages_transform> out(batch(w, id).instance_count);
        uint32_t n = 0;
        CHECK(api->batch_read(ctx, w, id, 0, nullptr, ages_view{out.data(), out.size(), sizeof(ages_transform), 0},
                              ages_view{}, ages_view{}, &n) == AGES_OK);
        CHECK(n == out.size());
        return out;
    }
};

// The batches a host would hold after following the events.
struct Scene {
    std::map<uint64_t, uint64_t> batches;  // id -> content hash
    uint32_t added = 0, changed = 0, removed = 0, generated = 0, cleaned = 0, errors = 0, idle = 0;

    void follow(Pcg& pcg, ages_pcg_world w)
    {
        added = changed = removed = generated = cleaned = errors = idle = 0;
        for (const ages_pcg_event& e : pcg.events(w)) {
            CHECK(e.user == 77);
            switch (e.kind) {
            case AGES_PCG_EVENT_BATCH_ADDED:
                CHECK(!batches.count(e.batch_id));
                batches[e.batch_id] = pcg.batch(w, e.batch_id).content_hash;
                ++added;
                break;
            case AGES_PCG_EVENT_BATCH_CHANGED:
                CHECK(batches.count(e.batch_id));
                batches[e.batch_id] = pcg.batch(w, e.batch_id).content_hash;
                ++changed;
                break;
            case AGES_PCG_EVENT_BATCH_REMOVED:
                CHECK(batches.erase(e.batch_id) == 1);
                ++removed;
                break;
            case AGES_PCG_EVENT_CELL_GENERATED: ++generated; break;
            case AGES_PCG_EVENT_CELL_CLEANED: ++cleaned; break;
            case AGES_PCG_EVENT_NODE_ERROR: ++errors; break;
            case AGES_PCG_EVENT_GENERATOR_IDLE: ++idle; break;
            default: CHECK(false);
            }
        }
    }
};

// ---- graphs of stub nodes ----------------------------------------------------------
struct Graph : GraphBuilder {
    template <size_t N>
    uint32_t add(int32_t kind, const void* settings, uint32_t size, const ages::pcg::PinSpec (&table)[N],
                 int32_t seed = 0, uint32_t node_flags = 0)
    {
        const uint32_t n = node(uint32_t(kind), settings, size, node_flags, seed);
        pins(n, table, uint32_t(N));
        return n;
    }
    uint32_t sources()
    {
        const ages_pcg_get_sources_settings s = {AGES_PCG_DATA_SPATIAL, AGES_PCG_TAGS_ALL, 1, {stub_id("area")}, 0};
        return add(AGES_PCG_NODE_GET_SOURCES, &s, sizeof s, ages::pcg::kSourcesPins);
    }
    uint32_t emit(uint32_t count, uint32_t slice = 0, int32_t seed = 7, const char* selector = nullptr,
                  float margin = 0)
    {
        const ages::pcg::StubEmit s = {count, slice, selector ? string(selector) : AGES_PCG_NONE, margin};
        return add(ages::pcg::STUB_EMIT, &s, sizeof s, ages::pcg::kEmitPins, seed);
    }
    uint32_t copy() { return add(ages::pcg::STUB_COPY, nullptr, 0, ages::pcg::kCopyPins); }
    uint32_t gate() { return add(ages::pcg::STUB_GATE, nullptr, 0, ages::pcg::kGatePins); }
    uint32_t counter() { return add(ages::pcg::STUB_COUNT, nullptr, 0, ages::pcg::kCopyPins); }
    uint32_t spawn(uint64_t asset = 1000)
    {
        const ages::pcg::StubSpawn s = {asset};
        return add(ages::pcg::STUB_SPAWN, &s, sizeof s, ages::pcg::kSpawnPins);
    }
    uint32_t rays(uint32_t rounds = 1)
    {
        const ages::pcg::StubRays s = {rounds};
        return add(ages::pcg::STUB_RAYS, &s, sizeof s, ages::pcg::kCopyPins);
    }
    uint32_t fail() { return add(ages::pcg::STUB_FAIL, nullptr, 0, ages::pcg::kCopyPins); }
    uint32_t grid(uint32_t grid_m)
    {
        const ages_pcg_grid_size_settings s = {grid_m, 0};
        const uint32_t n = node(AGES_PCG_NODE_GRID_SIZE, &s, sizeof s);
        in(n, "In", AGES_PCG_DATA_ANY);
        out(n, "Out", AGES_PCG_DATA_ANY);
        return n;
    }
    uint32_t shrink() { return add(ages::pcg::STUB_SHRINK, nullptr, 0, ages::pcg::kCopyPins); }
    uint32_t subgraph(uint64_t asset_id, bool dynamic = true)
    {
        const ages_pcg_subgraph_settings s = {asset_id, dynamic ? AGES_PCG_SUBGRAPH_DYNAMIC : 0u, 0};
        const uint32_t n = node(AGES_PCG_NODE_SUBGRAPH, &s, sizeof s);
        in(n, "In", AGES_PCG_DATA_ANY);
        out(n, "Out", AGES_PCG_DATA_ANY);
        return n;
    }
    uint32_t branch(bool to_b)
    {
        const ages_pcg_branch_settings s = {to_b ? 1u : 0u, 0};
        return add(AGES_PCG_NODE_BRANCH, &s, sizeof s, ages::pcg::kBranchPins);
    }
};

// sources -> emit -> spawn: the usual scatter.
inline std::vector<uint8_t> scatter_graph(uint32_t count = 24)
{
    Graph g;
    const uint32_t src = g.sources();
    const uint32_t emit = g.emit(count);
    const uint32_t spawn = g.spawn();
    g.edge(src, "Out", emit, "In");
    g.edge(emit, "Out", spawn, "In");
    return g.build();
}

}  // namespace pcgtest

#endif
