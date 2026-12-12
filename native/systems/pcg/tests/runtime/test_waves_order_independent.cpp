// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.waves_order_independent: the same batches and events whatever the worker
// count, the wave size and the order items run in.
#include "harness.hpp"

using namespace pcgtest;

namespace {

struct Result {
    std::map<uint64_t, uint64_t> batches;
    std::vector<uint64_t> events;  // kind, cell and batch of each, in order
};

// Sliced emits, a diamond, dynamic culling, an override and two spawners.
std::vector<uint8_t> busy_graph()
{
    Graph g;
    const uint32_t src = g.sources();
    const uint32_t a = g.emit(200, 7, 11);
    const uint32_t b = g.emit(33, 4, 12);
    const uint32_t copy = g.copy();
    const uint32_t gate = g.gate();
    const uint32_t even = g.spawn(10);
    const uint32_t odd = g.spawn(20);
    const uint32_t all = g.spawn(30);
    // b's count is replaced by the number of sources.
    g.in(b, "Count", AGES_PCG_DATA_ANY, AGES_PCG_PINF_OVERRIDE, 0);
    g.edge(src, "Out", a, "In");
    g.edge(src, "Out", b, "Count");
    g.edge(a, "Out", copy, "In");
    g.edge(b, "Out", copy, "In");
    g.edge(copy, "Out", gate, "In");
    g.edge(gate, "A", even, "In");
    g.edge(gate, "B", odd, "In");
    g.edge(copy, "Out", all, "In");
    return g.build();
}

Result generate(uint32_t workers, uint32_t max_items, uint32_t max_cells)
{
    Pcg pcg;
    pcg.host.workers = workers;
    pcg.asset(1, busy_graph());
    const ages_pcg_world w = pcg.world();
    pcg.volume(w, 5, 1, {8, -8, 0}, {6, 6, 6});
    pcg.volume(w, 6, 1, {32, -32, 0}, {20, 20, 6});
    const ages_pcg_generator g = pcg.generator(w, Pcg::gen_desc(1, AGES_PCG_GEN_PARTITIONED, 16));
    pcg.request(g, AGES_PCG_REQUEST_GENERATE);
    Run r;
    uint32_t guard = 0;
    while (pcg.wave(w, r, workers, max_items, max_cells)) CHECK(++guard < 100000);
    CHECK(r.status == AGES_PCG_STATUS_IDLE);
    CHECK(r.stats.cells_completed == 16);
    CHECK(r.stats.tasks_culled == 16);  // one of the gate's two spawners per cell

    Result out;
    for (const ages_pcg_event& e : pcg.events(w)) {
        CHECK(e.kind != AGES_PCG_EVENT_NODE_ERROR);
        out.events.push_back(uint64_t(e.kind));
        out.events.push_back((uint64_t(uint32_t(e.cell.x)) << 32) | uint32_t(e.cell.y));
        out.events.push_back(e.batch_id);
        if (e.kind == AGES_PCG_EVENT_BATCH_ADDED) out.batches[e.batch_id] = pcg.batch(w, e.batch_id).content_hash;
    }
    CHECK(out.batches.size() == 32);
    // The override took effect: two sources, or one, make b emit that many.
    uint64_t total = 0;
    for (const auto& b : out.batches) {
        const ages_pcg_batch_info info = pcg.batch(w, b.first);
        if (info.asset_id == 30 || info.asset_id == 31) total += info.instance_count;
    }
    CHECK(total >= 16u * 200 && total <= 16u * 202);
    return out;
}

}  // namespace

int main()
{
    const Result base = generate(1, 0, 0);
    const uint32_t cases[][3] = {{8, 0, 0}, {1, 1, 0}, {8, 1, 0}, {8, 3, 0}, {1, 4096, 1}, {4, 5, 3}};
    for (const auto& c : cases) {
        const Result other = generate(c[0], c[1], c[2]);
        CHECK(other.batches == base.batches);
        if (!c[2]) CHECK(other.events == base.events);
    }
    printf("AGES-PASS pcg.waves_order_independent\n");
    return 0;
}
