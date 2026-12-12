// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Mutates valid state blobs and feeds them to BlobReader, TagTable::load and the
// counter plugin's state_load. Meant to run under ASan + UBSan (linux-debug).
// Usage: ages_fuzz_blob [iterations] [seed]
#include <stddef.h>
#include <string.h>

#include "../test_support.hpp"
#include "ages/core/core.hpp"
#include "ages_counter.h"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

struct Blob {
    uint8_t data[1 << 14];
    uint64_t size;
};
ages_result AGES_CALL blob_write(void* user, const void* data, uint64_t size)
{
    Blob* b = static_cast<Blob*>(user);
    if (size > sizeof b->data) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(b->data, data, size_t(size));
    b->size = size;
    return AGES_OK;
}

void mutate(ages::Rng& rng, Blob& b)
{
    const uint32_t edits = 1 + rng.next_below(8);
    for (uint32_t e = 0; e < edits; ++e) {
        const uint32_t kind = rng.next_below(10);
        if (b.size == 0) b.size = 8;
        const uint32_t at = rng.next_below(uint32_t(b.size));
        if (kind < 4) {
            b.data[at] ^= uint8_t(1u << rng.next_below(8));
        } else if (kind < 5) {
            b.data[at] = uint8_t(rng.next());
        } else if (kind < 8) {  // overwrite a 32-bit field with an edge value
            const uint32_t values[] = {0u, 1u, 2u, 3u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu, 0xFFFFFFF8u,
                                       uint32_t(b.size), rng.next_below(4096), rng.next()};
            const uint32_t v = values[rng.next_below(sizeof values / sizeof values[0])];
            const uint32_t off = at & ~3u;
            if (off + 4 <= b.size) memcpy(b.data + off, &v, 4);
        } else if (kind < 9) {  // truncate
            b.size = rng.next_below(uint32_t(b.size) + 1);
        } else {  // extend with noise
            const uint32_t extra = 8 * (1 + rng.next_below(16));
            for (uint32_t i = 0; i < extra && b.size < sizeof b.data; ++i) b.data[b.size++] = uint8_t(rng.next());
        }
    }
}

// Repair the outer header so the mutation reaches the parsers behind the CRC.
void reseal(Blob& b)
{
    if (b.size < sizeof(ages_state_header)) return;
    b.size &= ~uint64_t(7);
    const uint64_t total = b.size;
    const uint32_t crc = ages::crc32(b.data + sizeof(ages_state_header), b.size - sizeof(ages_state_header));
    memcpy(b.data + offsetof(ages_state_header, total_size), &total, 8);
    memcpy(b.data + offsetof(ages_state_header, crc32), &crc, 4);
}

}  // namespace

int main(int argc, char** argv)
{
    const long iterations = argc > 1 ? strtol(argv[1], nullptr, 10) : 100000;
    ages::Rng rng(argc > 2 ? uint64_t(strtoull(argv[2], nullptr, 10)) : 1ull);
    TestHost th;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(desc);
    const ages_counter_api* api = static_cast<const ages_counter_api*>(desc->api);
    ages_plugin_ctx* ctx = nullptr;
    CHECK(desc->init(&th.api, &ctx) == AGES_OK);
    const ages::Host host(&th.api);

    // Seeds: a v2 blob, a hand-written v1 blob and a tag table.
    static Blob v2, v1, tags, work;
    ages_counter_id ids[96];
    for (ages_counter_id& id : ids) CHECK(api->create(ctx, &id) == AGES_OK);
    for (int i = 0; i < 96; i += 3) CHECK(api->destroy(ctx, ids[i]) == AGES_OK);
    CHECK(api->tick(ctx) == AGES_OK);
    ages_writer out = {&v2, blob_write};
    CHECK(desc->state_save(ctx, &out) == AGES_OK);
    {
        ages::HandlePool pool(host);
        for (int i = 0; i < 40; ++i) pool.alloc();
        pool.free(pool.id_at(5));
        ages::BlobWriter w(host, "counter", 1);
        w.begin_chunk(AGES_FOURCC('P', 'O', 'O', 'L'), 1, AGES_CHUNK_REQUIRED);
        pool.save(w);
        w.end_chunk();
        w.begin_chunk(AGES_FOURCC('C', 'N', 'T', 'R'), 1, AGES_CHUNK_REQUIRED);
        w.put(uint32_t(40));
        for (uint64_t i = 0; i < 40; ++i) w.put(i);
        w.end_chunk();
        w.begin_chunk(AGES_FOURCC('x', 't', 'r', 'a'), 1, 0);  // unknown optional chunk
        w.put(uint64_t(1));
        w.end_chunk();
        out.user = &v1;
        CHECK(w.finish(&out) == AGES_OK);

        ages::TagTable table(host);
        for (uint32_t i = 1; i <= 64; ++i) {
            const ages::TagDef def = {i, i / 2};
            CHECK(table.define(&def, 1) == AGES_OK);
        }
        ages::BlobWriter tw(host, "tags", 1);
        tw.begin_chunk(1, 1);
        table.save(tw);
        tw.end_chunk();
        out.user = &tags;
        CHECK(tw.finish(&out) == AGES_OK);
    }
    CHECK(desc->state_load(ctx, v1.data, v1.size) == AGES_OK);
    CHECK(desc->state_load(ctx, v2.data, v2.size) == AGES_OK);

    long loaded = 0, rejected = 0, tag_loaded = 0;
    ages::TagTable table(host);
    for (long it = 0; it < iterations; ++it) {
        const uint32_t which = rng.next_below(3);
        const Blob& seed = which == 0 ? v1 : which == 1 ? v2 : tags;
        const char* name = which == 2 ? "tags" : "counter";
        memcpy(work.data, seed.data, size_t(seed.size));
        work.size = seed.size;
        mutate(rng, work);
        if (rng.next_below(10) < 8) reseal(work);

        // An exact-size heap copy, so any over-read is a sanitizer report.
        uint8_t* exact = static_cast<uint8_t*>(malloc(work.size ? size_t(work.size) : 1));
        CHECK(exact);
        memcpy(exact, work.data, size_t(work.size));

        ages::BlobReader r;
        ages_state_chunk chunk;
        if (r.open(exact, work.size, name) == AGES_OK) {
            while (r.next_chunk(&chunk)) {
                uint8_t piece[64];
                while (r.remaining()) {
                    const uint64_t n = 1 + rng.next_below(sizeof piece);
                    if (r.read(piece, n < r.remaining() ? n : r.remaining()) != AGES_OK) break;
                }
                CHECK(r.read(piece, 1) == AGES_ERR_CORRUPT_DATA);
            }
        }
        if (which == 2) {
            ages::BlobReader tr;
            if (tr.open(exact, work.size, "tags") == AGES_OK && tr.next_chunk(&chunk)) {
                if (table.load(tr) == AGES_OK) {
                    ++tag_loaded;
                    for (uint32_t i = 0; i < table.size(); ++i) table.matches(table.at(i).id, 1);
                } else {
                    CHECK(table.size() == 0);
                }
            }
        } else {
            const ages_result res = desc->state_load(ctx, exact, work.size);
            uint32_t count = 0;
            CHECK(api->count(ctx, &count) == AGES_OK);
            if (res == AGES_OK) {
                // Whatever was accepted must be usable.
                ++loaded;
                ages_counter_id id;
                CHECK(api->tick(ctx) == AGES_OK && api->create(ctx, &id) == AGES_OK);
                uint64_t value = 1;
                CHECK(api->get(ctx, id, &value) == AGES_OK && value == 0);
                CHECK(api->destroy(ctx, id) == AGES_OK);
            } else {
                ++rejected;
                CHECK(count == 0);
            }
        }
        free(exact);
    }
    table.clear();
    desc->shutdown(ctx);
    printf("fuzz: %ld iterations, counter blobs %ld accepted %ld rejected, %ld tag tables accepted\n", iterations,
           loaded, rejected, tag_loaded);
    CHECK(rejected > iterations / 4 && loaded > 0);
    return 0;
}
