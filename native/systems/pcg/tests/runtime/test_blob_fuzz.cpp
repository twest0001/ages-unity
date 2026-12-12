// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.blob_fuzz: 100k mutated graph blobs are either rejected as corrupt or
// compile with diagnostics. No crash and no leak (ASan/UBSan in linux-debug).
#include "harness.hpp"

#include "ages/core/rng.hpp"

using namespace pcgtest;

namespace {

std::vector<std::vector<uint8_t>> seeds()
{
    std::vector<std::vector<uint8_t>> out;
    out.push_back(scatter_graph(6));
    {  // branches, gates, overrides, parameters, radii, strings, subgraphs
        Graph g;
        const uint32_t src = g.sources();
        const uint32_t a = g.emit(5, 2, 3, "$Density");
        const uint32_t branch = g.branch(false);
        const uint32_t gate = g.gate();
        const uint32_t spawn = g.spawn();
        const ages_pcg_subgraph_settings use = {2, 0, 0};
        const uint32_t sub = g.node(AGES_PCG_NODE_SUBGRAPH, &use, sizeof use);
        g.in(sub, "In", AGES_PCG_DATA_ANY);
        g.out(sub, "Out", AGES_PCG_DATA_ANY);
        g.in(a, "Count", AGES_PCG_DATA_ANY, AGES_PCG_PINF_OVERRIDE, 0);
        g.edge(src, "Out", a, "In");
        g.edge(src, "Out", a, "Count");
        g.edge(a, "Out", branch, "In");
        g.edge(branch, "Output A", sub, "In");
        g.edge(sub, "Out", gate, "In");
        g.edge(gate, "A", spawn, "In");
        const int32_t seven = 7;
        g.param("count", AGES_PCG_ATTR_I32, &seven, 4);
        const uint32_t text = g.string("hello");
        g.param("label", AGES_PCG_ATTR_STRING, &text, 4);
        g.radius(16, 20, 30);
        g.default_grid_m = 16;
        out.push_back(g.build());
    }
    {
        Graph g;
        const uint32_t emit = g.emit(4);
        const uint32_t rays = g.rays(1);
        const uint32_t counter = g.counter();
        const uint32_t fail = g.fail();
        g.edge(emit, "Out", rays, "In");
        g.edge(rays, "Out", counter, "In");
        g.edge(counter, "Out", fail, "In");
        g.edge(fail, "Out", g.output(), "In");
        out.push_back(g.build());
    }
    return out;
}

void mutate(std::vector<uint8_t>& blob, ages::Rng& rng)
{
    const uint32_t kind = rng.next() % 16;
    if (kind == 0) {
        blob.resize(rng.next() % (blob.size() + 1));
        return;
    }
    if (kind == 1) {
        for (uint32_t i = rng.next() % 64 + 1; i; --i) blob.push_back(uint8_t(rng.next()));
        return;
    }
    const uint32_t edits = 1 + rng.next() % (kind < 8 ? 2 : 12);
    for (uint32_t e = 0; e < edits && blob.size() >= 8; ++e) {
        // Past the header more often than not, so mutations reach the sections.
        const uint32_t from = (rng.next() & 7) ? uint32_t(sizeof(ages_pcg_graph_header)) : 0;
        if (blob.size() <= from + 4) continue;
        const size_t at = from + rng.next() % (blob.size() - from - 4);
        switch (rng.next() % 4) {
        case 0: blob[at] ^= uint8_t(1u << (rng.next() % 8)); break;
        case 1: blob[at] = uint8_t(rng.next()); break;
        case 2: {
            const uint32_t values[] = {0, 1, 2, 3, 7, 0xFFFF, 0x7FFFFFFF, 0xFFFFFFFF, rng.next() % 64};
            const uint32_t v = values[rng.next() % 9];
            memcpy(&blob[at & ~size_t(3)], &v, 4);
            break;
        }
        default: {
            const size_t other = from + rng.next() % (blob.size() - from - 4);
            uint32_t v;
            memcpy(&v, &blob[other & ~size_t(3)], 4);
            memcpy(&blob[at & ~size_t(3)], &v, 4);
            break;
        }
        }
    }
}

}  // namespace

int main()
{
    {
        Pcg pcg;
        pcg.host.quiet = true;
        const std::vector<std::vector<uint8_t>> base = seeds();
        Graph child;
        const uint32_t copy = child.copy();
        child.edge(child.input(), "In", copy, "In");
        child.edge(copy, "Out", child.output(), "In");
        pcg.asset(2, child.build());
        for (size_t i = 0; i < base.size(); ++i) pcg.asset(10 + i, base[i]);

        const ages_pcg_world w = pcg.world();
        pcg.volume(w, 5, 1, {8, -8, 0}, {6, 6, 6});
        const ages_pcg_generator g = pcg.generator(w, Pcg::gen_desc(1));

        ages::Rng rng(20260728);
        uint32_t accepted = 0, rejected = 0, diagnosed = 0, ran = 0;
        std::vector<uint8_t> blob;
        for (uint32_t round = 0; round < 100000; ++round) {
            blob = base[round % base.size()];
            mutate(blob, rng);
            if (rng.next() % 3 == 0) mutate(blob, rng);
            ages_pcg_asset_info info = {};
            info.size = sizeof info;
            // Exactly sized, so ASan sees any read past the end.
            const std::vector<uint8_t> exact(blob.begin(), blob.end());
            const ages_result r =
                pcg.api->asset_register(pcg.ctx, 1, ages_cview{exact.data(), exact.size(), 1, 0}, &info);
            if (exact.empty()) {
                CHECK(r == AGES_ERR_INVALID_ARG || r == AGES_ERR_CORRUPT_DATA);
                ++rejected;
                continue;
            }
            CHECK(r == AGES_OK || r == AGES_ERR_CORRUPT_DATA);
            if (r != AGES_OK) {
                ++rejected;
                continue;
            }
            ++accepted;
            diagnosed += info.error_count + info.warning_count > 0;
            // Run a sample of what compiled.
            if (accepted % 20) continue;
            ++ran;
            pcg.request(g, AGES_PCG_REQUEST_REGENERATE);
            Run run;
            uint32_t guard = 0;
            while (guard++ < 200) {
                while (pcg.wave(w, run)) CHECK(++guard < 10000);
                if (run.status != AGES_PCG_STATUS_WAITING_HOST) break;
                pcg.answer(w, [](const ages_pcg_query& q, ages_pcg_query_result& a) {
                    a.hit = 1;
                    a.position = q.origin;
                });
            }
            CHECK(run.status == AGES_PCG_STATUS_IDLE);
            pcg.events(w);
            pcg.request(g, AGES_PCG_REQUEST_CLEANUP);
        }
        printf("accepted %u (%u with diagnostics, %u run), rejected %u\n", accepted, diagnosed, ran, rejected);
        CHECK(accepted > 1000 && rejected > 1000 && diagnosed > 100 && ran > 50);
    }
    printf("AGES-PASS pcg.blob_fuzz\n");
    return 0;
}
