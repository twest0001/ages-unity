// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// 100 000 damaged graph blobs through graph_register; those that pass are created,
// rendered and destroyed. Meant to run under ASan and UBSan. Argument: iterations.
#include <stdlib.h>
#include <string.h>

#include "src/graph_blob.hpp"
#include "tests/control_graph.hpp"
#include "tests/fx_graph.hpp"

using namespace ages::ag;
using namespace ages::ag::test;

namespace {

constexpr uint64_t kLargest = 16u << 20; // a damaged graph may ask for anything

void* AGES_CALL capped_alloc(void* user, uint64_t size, uint64_t align, uint32_t tag)
{
    return size > kLargest ? nullptr : TestHost::alloc_fn(user, size, align, tag);
}

struct Rand {
    uint64_t s = 0x9E3779B97F4A7C15ull;
    uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return (uint32_t)(s >> 16);
    }
    uint32_t below(uint32_t n) { return next() % n; }
};

void damage(std::vector<uint8_t>& blob, Rand& rand)
{
    static const uint32_t kValues[] = {0, 1, 2, 3, 4, 7, 8, 16, 31, 64, 255, 65535, 0x7FFFFFFFu, 0xFFFFFFFFu,
                                       0x7F800000u, 0xFFC00000u, 0x3F800000u};
    // Most damage goes behind the header and is re-hashed, to get past the front door.
    const bool header = rand.below(20) == 0;
    const uint32_t first = header ? 0 : (uint32_t)sizeof(ages_ag_graph_header);
    const uint32_t edits = 1 + rand.below(rand.below(8) ? 3 : 12);
    for (uint32_t e = 0; e < edits; ++e) {
        if (blob.size() <= first + 8) break;
        const uint32_t room = (uint32_t)blob.size() - first;
        const uint32_t at = first + rand.below(room);
        const uint32_t word = first + (rand.below(room - 4) & ~3u);
        switch (rand.below(7)) {
        case 0: blob[at] ^= (uint8_t)(1u << rand.below(8)); break;
        case 1: blob[at] = (uint8_t)rand.next(); break;
        case 2:
        case 3: {
            const uint32_t v = kValues[rand.below((uint32_t)(sizeof kValues / sizeof *kValues))];
            memcpy(&blob[word], &v, 4);
            break;
        }
        case 4: {
            uint32_t v;
            memcpy(&v, &blob[word], 4);
            v += rand.below(5) - 2;
            memcpy(&blob[word], &v, 4);
            break;
        }
        case 5: { // one part of the blob over another
            const uint32_t from = first + (rand.below(room - 4) & ~3u);
            memcpy(&blob[word], &blob[from], 4);
            break;
        }
        default:
            if (rand.below(8) == 0) blob.resize(first + rand.below(room));
            break;
        }
    }
    if (blob.size() < sizeof(ages_ag_graph_header) || rand.below(30) == 0) return;
    ages_ag_graph_header h;
    memcpy(&h, blob.data(), sizeof h);
    if (!header) h.total_size = (uint32_t)blob.size();
    h.content_hash = graph_content_hash(blob.data() + sizeof h, blob.size() - sizeof h);
    memcpy(blob.data(), &h, sizeof h);
}

} // namespace

int main(int argc, char** argv)
{
    const uint32_t iterations = argc > 1 ? (uint32_t)strtoul(argv[1], nullptr, 10) : 100000u;
    Plugin p;
    p.host.api.mem_alloc = capped_alloc;
    const std::vector<uint8_t> bases[] = {control_graph(1.5f), fx_graph(4000.0f, false), fx_graph()};
    Rand rand;
    uint32_t accepted = 0, created = 0;
    float out[2 * 96];
    ages_ag_event events[32];
    for (uint32_t i = 0; i < iterations; ++i) {
        // The reverb is large; most rounds use the small graphs.
        std::vector<uint8_t> blob = bases[rand.below(10) == 0 ? 2 : rand.below(2)];
        damage(blob, rand);
        const std::vector<uint8_t> exact(blob.begin(), blob.end()); // no spare room behind it
        if (p.register_graph(1, exact.empty() ? std::vector<uint8_t>(1, 0) : exact) != AGES_OK) continue;
        ++accepted;
        ages_ag_instance_desc d = {};
        d.size = sizeof d;
        d.version = AGES_AG_INSTANCE_DESC_VERSION;
        d.graph_id = 1;
        d.sample_rate = 8000;
        d.block_frames = 32;
        d.flags = AGES_AG_INSTANCE_PLAY;
        ages_ag_instance instance = {};
        if (p.api->instance_create(p.ctx, &d, &instance) == AGES_OK) {
            ++created;
            p.render(instance, out, 96, 2, events, 32, AGES_AG_RENDER_VALUES);
            CHECK(p.api->instance_destroy(p.ctx, instance) == AGES_OK);
        }
        CHECK(p.api->graph_unregister(p.ctx, 1) == AGES_OK);
    }
    printf("fuzz_blob: %u blobs, %u accepted, %u instances rendered\n", iterations, accepted, created);
    CHECK(iterations < 1000 || (accepted > iterations / 100 && created > 0));
    return 0;
}
