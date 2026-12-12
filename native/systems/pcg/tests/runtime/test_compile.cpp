// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.compile: each graph mistake gives its diagnostic on the right node and pin.
#include "harness.hpp"

using namespace pcgtest;

namespace {

struct Expected {
    int32_t code;
    uint32_t node;
    uint32_t pin;
};

// Registration succeeds; exactly these errors are reported.
void check_errors(Pcg& pcg, uint64_t id, const Graph& graph, std::vector<Expected> expected)
{
    pcg.host.quiet = true;
    const ages_pcg_asset_info info = pcg.asset(id, graph.build());
    pcg.host.quiet = false;
    uint32_t errors = 0;
    for (const ages_pcg_diag& d : pcg.diagnostics(id)) {
        if (d.severity != AGES_LOG_ERROR) continue;
        ++errors;
        bool found = false;
        for (Expected& e : expected) {
            if (found || e.code != d.code || e.node != d.node_index || e.pin != d.pin_index) continue;
            e.code = 0;
            found = true;
        }
        if (!found) fprintf(stderr, "unexpected: code %d node %u pin %u: %s\n", d.code, d.node_index, d.pin_index, d.message);
        CHECK(found);
        CHECK(d.message[0]);
    }
    for (const Expected& e : expected) CHECK(!e.code);
    CHECK(info.error_count == errors);
}

}  // namespace

int main()
{
    {
        Pcg pcg;
        {  // a cycle: both nodes in it, nothing else
            Graph g;
            const uint32_t emit = g.emit(1);
            const uint32_t a = g.copy(), b = g.copy();
            g.edge(emit, "Out", a, "In");
            g.edge(a, "Out", b, "In");
            g.edge(b, "Out", a, "In");
            check_errors(pcg, 1, g, {{AGES_PCG_DIAG_CYCLE, a, AGES_PCG_NONE}, {AGES_PCG_DIAG_CYCLE, b, AGES_PCG_NONE}});
        }
        {  // a required input left open
            Graph g;
            const uint32_t spawn = g.spawn();
            check_errors(pcg, 2, g, {{AGES_PCG_DIAG_MISSING_INPUT, spawn, 0}});
            CHECK(pcg.diagnostics(2).size() == 1);
        }
        {  // volume data into a points pin
            Graph g;
            const uint32_t gate = g.gate();
            g.edge(g.input(), "In", gate, "In");
            check_errors(pcg, 3, g, {{AGES_PCG_DIAG_TYPE_MISMATCH, gate, 0}});
        }
        {  // a selector that does not parse
            Graph g;
            const uint32_t emit = g.emit(1, 0, 1, ".Density");
            check_errors(pcg, 4, g, {{AGES_PCG_DIAG_BAD_SELECTOR, emit, AGES_PCG_NONE}});
        }
        {  // a coarser grid reading from a finer one
            Graph g;
            const uint32_t emit = g.emit(1);
            const ages_pcg_grid_size_settings fine = {64, 0}, coarse = {256, 0};
            const uint32_t a = g.node(AGES_PCG_NODE_GRID_SIZE, &fine, sizeof fine);
            const uint32_t b = g.node(AGES_PCG_NODE_GRID_SIZE, &coarse, sizeof coarse);
            for (const uint32_t n : {a, b}) {
                g.in(n, "In", AGES_PCG_DATA_ANY);
                g.out(n, "Out", AGES_PCG_DATA_ANY);
            }
            g.edge(emit, "Out", a, "In");
            g.edge(a, "Out", b, "In");
            check_errors(pcg, 5, g, {{AGES_PCG_DIAG_GRID_ORDER, b, 0}});
        }
        {  // an unknown kind
            Graph g;
            const uint32_t odd = g.node(4242, nullptr, 0);
            check_errors(pcg, 6, g, {{AGES_PCG_DIAG_UNKNOWN_NODE_KIND, odd, AGES_PCG_NONE}});
        }

        // A subgraph that arrives after the graph using it.
        Graph parent;
        const uint32_t emit = parent.emit(5);
        const ages_pcg_subgraph_settings use = {100, 0, 0};
        const uint32_t sub = parent.node(AGES_PCG_NODE_SUBGRAPH, &use, sizeof use);
        parent.in(sub, "In", AGES_PCG_DATA_ANY);
        parent.out(sub, "Out", AGES_PCG_DATA_ANY);
        const uint32_t spawn = parent.spawn();
        parent.edge(emit, "Out", sub, "In");
        parent.edge(sub, "Out", spawn, "In");
        check_errors(pcg, 7, parent, {{AGES_PCG_DIAG_MISSING_SUBGRAPH, sub, AGES_PCG_NONE}});

        const ages_pcg_world w = pcg.world();
        const ages_pcg_generator gen = pcg.generator(w, Pcg::gen_desc(7));
        pcg.request(gen, AGES_PCG_REQUEST_GENERATE);
        pcg.run(w);
        Scene scene;
        scene.follow(pcg, w);
        CHECK(scene.added == 0 && scene.generated == 1);

        Graph child;
        const uint32_t copy = child.copy();
        child.edge(child.input(), "In", copy, "In");
        child.edge(copy, "Out", child.output(), "In");
        CHECK(pcg.asset(100, child.build()).error_count == 0);
        CHECK(pcg.diagnostics(7).empty());
        CHECK(pcg.info(gen).cells_dirty == 1);
        pcg.request(gen, AGES_PCG_REQUEST_REFRESH);
        pcg.run(w);
        scene.follow(pcg, w);
        CHECK(scene.added == 1);
        CHECK(pcg.read_batch(w, scene.batches.begin()->first).size() == 5);

        // A subgraph containing itself.
        Graph loop;
        const ages_pcg_subgraph_settings self = {8, 0, 0};
        const uint32_t inner = loop.node(AGES_PCG_NODE_SUBGRAPH, &self, sizeof self);
        check_errors(pcg, 8, loop, {{AGES_PCG_DIAG_CYCLE, inner, AGES_PCG_NONE}});

        // A constant branch drops the unused side at compile time.
        Graph branched;
        const uint32_t source = branched.emit(3);
        const uint32_t branch = branched.branch(true);
        const uint32_t unused = branched.spawn(1), used = branched.spawn(2);
        branched.edge(source, "Out", branch, "In");
        branched.edge(branch, "Output A", unused, "In");
        branched.edge(branch, "Output B", used, "In");
        const ages_pcg_asset_info info = pcg.asset(9, branched.build());
        CHECK(info.error_count == 0 && info.node_count == 6 && info.task_count == 4);
    }
    printf("AGES-PASS pcg.compile\n");
    return 0;
}
