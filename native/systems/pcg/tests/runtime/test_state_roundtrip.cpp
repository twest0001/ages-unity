// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.state_roundtrip: save, load into a fresh context, save again: identical
// bytes. Batches are readable after the load, and once the host sets assets and
// sources again nothing changes.
#include "harness.hpp"

#include "ages/core/blob.hpp"

using namespace pcgtest;

namespace {

ages_result AGES_CALL collect(void* user, const void* data, uint64_t size)
{
    auto* out = static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out->insert(out->end(), p, p + size);
    return AGES_OK;
}

std::vector<uint8_t> save(Pcg& pcg)
{
    std::vector<uint8_t> out;
    const ages_writer writer = {&out, collect};
    CHECK(pcg.desc->state_save(pcg.ctx, &writer) == AGES_OK);
    return out;
}

std::vector<uint8_t> ray_graph()
{
    Graph g;
    const uint32_t emit = g.emit(4);
    const uint32_t rays = g.rays();
    const uint32_t spawn = g.spawn(7000);
    g.edge(emit, "Out", rays, "In");
    g.edge(rays, "Out", spawn, "In");
    return g.build();
}

}  // namespace

int main()
{
    {
        Pcg a;
        a.asset(1, scatter_graph());
        a.asset(2, ray_graph());
        uint32_t name = 0;
        CHECK(a.api->name_register(a.ctx, "a name", &name) == AGES_OK);
        const ages_pcg_world w = a.world();
        const ages_pcg_world gone = a.world();
        const ages_pcg_world w2 = a.world();
        CHECK(a.api->world_destroy(a.ctx, gone) == AGES_OK);  // a hole in the handles
        a.volume(w, 5, 3, {8, -8, 0}, {6, 6, 6});
        a.volume(w, 9, 1, {40, -40, 0}, {6, 6, 6});
        const ages_pcg_generator g = a.generator(w, Pcg::gen_desc(1, AGES_PCG_GEN_PARTITIONED, 16));
        const ages_pcg_generator rays = a.generator(w2, Pcg::gen_desc(2, AGES_PCG_GEN_ON_CREATE));
        const ages_pcg_generator runtime =
            a.generator(w2, Pcg::gen_desc(1, AGES_PCG_GEN_PARTITIONED | AGES_PCG_GEN_RUNTIME, 32));
        ages_pcg_gen_source eye = {};
        eye.id = 1;
        eye.position = ages_pcg_dvec3{10, -10, 0};
        CHECK(a.api->gen_sources_set(a.ctx, w2, &eye, 1) == AGES_OK);
        a.request(g, AGES_PCG_REQUEST_GENERATE);
        a.run(w);
        a.run(w2);  // leaves the ray cells waiting for the host
        Scene scene;
        scene.follow(a, w);
        CHECK(scene.batches.size() == 16);
        // Events still pending at save time travel with the state.
        a.request(g, AGES_PCG_REQUEST_REGENERATE);
        a.run(w);
        CHECK(a.info(rays).cells_queued == 1);

        const std::vector<uint8_t> blob = save(a);

        Pcg b;
        CHECK(b.desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_OK);
        CHECK(save(b) == blob);
        // Batches are readable at once.
        for (const auto& batch : scene.batches) {
            CHECK(b.batch(w, batch.first).content_hash == batch.second);
            CHECK(b.read_batch(w, batch.first).size() == b.batch(w, batch.first).instance_count);
        }
        char text[32];
        uint32_t length = 0;
        CHECK(b.api->strings_get(b.ctx, ages_pcg_world{0}, name, 0, text, sizeof text, &length) == AGES_OK);
        CHECK(strcmp(text, "a name") == 0 && length == 6);
        CHECK(b.info(g).cells_generated == 16 && b.info(g).cells_dirty == 16 && b.info(g).batch_count == 16);
        CHECK(b.info(rays).cells_queued == 1);
        CHECK(b.info(runtime).batch_count > 0);

        // The host sets assets and sources again, with the same revisions.
        b.asset(1, scatter_graph());
        b.asset(2, ray_graph());
        // Generation waits for the sources.
        Run r = b.run(w);
        CHECK(r.stats.cells_completed == 0);
        b.volume(w, 5, 3, {8, -8, 0}, {6, 6, 6});
        b.volume(w, 9, 1, {40, -40, 0}, {6, 6, 6});
        b.request(g, AGES_PCG_REQUEST_REFRESH);
        r = b.run(w);
        CHECK(r.stats.cells_completed == 16);
        Scene after;
        after.batches = scene.batches;
        after.follow(b, w);
        CHECK(after.added == 0 && after.changed == 0 && after.removed == 0);
        CHECK(after.batches == scene.batches);
        // The runtime and on-create generators refresh by themselves.
        r = b.run(w2);
        CHECK(r.status == AGES_PCG_STATUS_WAITING_HOST);
        b.answer(w2, [](const ages_pcg_query& q, ages_pcg_query_result& x) {
            x.hit = 1;
            x.position = q.origin;
        });
        r = b.run(w2);
        CHECK(r.status == AGES_PCG_STATUS_IDLE);
        CHECK(b.info(rays).batch_count == 1 && b.info(runtime).cells_dirty == 0);

        // The blob is untrusted: damage it, mostly keeping the checksum right.
        b.host.quiet = true;
        const ages_state_header* header = reinterpret_cast<const ages_state_header*>(blob.data());
        CHECK(header->total_size == blob.size());
        uint32_t state = 12345, loaded = 0, refused = 0;
        const auto next = [&state] { return state = state * 1664525u + 1013904223u, state >> 8; };
        for (int round = 0; round < 4000; ++round) {
            std::vector<uint8_t> bad = blob;
            for (uint32_t i = next() % 4 + 1; i; --i) {
                const size_t at = sizeof(ages_state_header) + next() % (bad.size() - sizeof(ages_state_header) - 4);
                if (next() & 1) {
                    bad[at] ^= uint8_t(1u << (next() % 8));
                } else {
                    const uint32_t v = (next() & 1) ? 0xFFFFFFFFu : next() % 100;
                    memcpy(&bad[at & ~size_t(3)], &v, 4);
                }
            }
            if (round % 16) {
                const uint32_t crc = ages::crc32(bad.data() + sizeof(ages_state_header),
                                                 bad.size() - sizeof(ages_state_header));
                memcpy(&bad[offsetof(ages_state_header, crc32)], &crc, 4);
            }
            const ages_result result = b.desc->state_load(b.ctx, bad.data(), bad.size());
            if (result == AGES_OK) {
                ++loaded;
                save(b);
            } else {
                ++refused;
                CHECK(result == AGES_ERR_CORRUPT_DATA || result == AGES_ERR_VERSION ||
                      result == AGES_ERR_OUT_OF_MEMORY);
            }
        }
        CHECK(loaded > 0 && refused > 0);
        // Truncated and empty blobs.
        for (size_t n = 0; n < blob.size(); n += 13) CHECK(b.desc->state_load(b.ctx, blob.data(), n) < 0);
        CHECK(b.desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_OK);
        CHECK(save(b) == blob);
    }
    printf("AGES-PASS pcg.state_roundtrip\n");
    return 0;
}
