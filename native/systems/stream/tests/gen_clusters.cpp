// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Reference clusters against a depth-first walk on 1000 random graphs: the same
// partition, numbered by first appearance in object order.
#include "ages/core/host.hpp"
#include "epic/gen_clusters.hpp"
#include "tests/gen_support.hpp"

int main()
{
    gentest::Host host;
    const ages::Host core(&host.api);
    ages::Rng rng(0x636c7573ull);
    uint64_t total_objects = 0, total_clusters = 0;

    for (int graph = 0; graph < 1000; ++graph) {
        const uint32_t n = graph == 0 ? 0 : 1 + rng.next_below(200);
        const uint32_t m = n ? rng.next_below(2 * n) : 0;
        std::vector<ages_stream_gen_ref> refs;
        std::vector<std::vector<uint32_t>> edges(n);
        for (uint32_t i = 0; i < m; ++i) {
            const uint32_t a = rng.next_below(n), b = rng.next_below(n);
            refs.push_back({a, b});
            edges[a].push_back(b);
            edges[b].push_back(a);  // direction doesn't matter
        }

        std::vector<uint32_t> expected(n, UINT32_MAX), stack;
        uint32_t expected_count = 0;
        for (uint32_t i = 0; i < n; ++i) {
            if (expected[i] != UINT32_MAX) continue;
            stack.assign(1, i);
            expected[i] = expected_count;
            while (!stack.empty()) {
                const uint32_t at = stack.back();
                stack.pop_back();
                for (uint32_t next : edges[at])
                    if (expected[next] == UINT32_MAX) expected[next] = expected_count, stack.push_back(next);
            }
            ++expected_count;
        }

        std::vector<uint32_t> got(n, UINT32_MAX);
        uint32_t count = 0;
        REQUIRE(ages::stream::build_reference_clusters(core, n, refs.data(), refs.size(), sizeof(ages_stream_gen_ref),
                                                       got.data(), &count));
        EXPECT(count == expected_count);
        EXPECT(got == expected);
        total_objects += n;
        total_clusters += count;
    }
    EXPECT(host.live == 0);

    char detail[96];
    snprintf(detail, sizeof detail, "1000 graphs, %llu objects, %llu clusters match the reference DFS",
             static_cast<unsigned long long>(total_objects), static_cast<unsigned long long>(total_clusters));
    gentest::report("gen.clusters", detail);
    return gentest::finish();
}
