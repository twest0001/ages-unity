// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// 10k mutated layout blobs and 10k mutated state blobs: no crash, and only the
// documented errors. Half of them get a correct hash or checksum so that the
// field validation behind it is reached.
#include <stddef.h>
#include <stdio.h>

#include "ages/core/blob.hpp"
#include "src/layout.hpp"
#include "tests/rt_support.hpp"

using namespace rt;

namespace {

void mutate(ages::Rng& rng, Bytes* blob, size_t keep)
{
    static const uint32_t interesting[] = {0,          1,          2,          3,          5,          255,
                                           65535,      0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0x7FC00000, 0x7F800000,
                                           0xFF7FFFFF, 0x4F000000, 0x01000000, 0x00800001};
    const uint32_t kind = rng.next_below(10);
    if (kind == 0) {  // shorter or longer
        const size_t size = rng.next_below(uint32_t(blob->size() + 64));
        blob->resize(size, uint8_t(rng.next_below(256)));
        return;
    }
    const uint32_t edits = 1 + rng.next_below(kind < 4 ? 1 : 6);
    for (uint32_t i = 0; i < edits; ++i) {
        const size_t at = keep + rng.next_below(uint32_t(blob->size() - keep));
        if (kind % 2) {
            (*blob)[at] ^= uint8_t(1u << rng.next_below(8));
        } else {
            const size_t word = at & ~size_t(3);
            const uint32_t v = interesting[rng.next_below(16)];
            if (word >= keep && word + 4 <= blob->size()) memcpy(blob->data() + word, &v, 4);
        }
    }
}

bool allowed(ages_result r)
{
    return r == AGES_OK || r == AGES_ERR_CORRUPT_DATA || r == AGES_ERR_VERSION || r == AGES_ERR_NOT_FOUND;
}

void layouts(Host& host)
{
    Lib lib(host);
    const Bytes base = grid_scene(8).cook(lib);
    ages::Rng rng(1);
    uint32_t accepted = 0;
    for (int i = 0; i < 10000; ++i) {
        Bytes blob = base;
        mutate(rng, &blob, i % 4 == 0 ? 0 : 32);
        if (i % 2 && blob.size() >= sizeof(ages::stream::LayoutHeader)) {
            const uint64_t hash = ages::stream::layout_hash(blob.data(), blob.size());
            memcpy(blob.data() + offsetof(ages::stream::LayoutHeader, hash), &hash, sizeof hash);
        }
        // An exactly sized copy, so that a read past the end is caught.
        const Bytes exact(blob.begin(), blob.end());
        const ages_result r = lib.add_layout(1, exact);
        CHECK(allowed(r) || (r == AGES_ERR_INVALID_ARG && exact.empty()));
        if (r != AGES_OK) continue;
        ++accepted;
        {
            World w(lib, 1);
            w.sources = {source(1, 150, 150), source(2, 700, 700)};
            w.sources[0].flags = AGES_STREAM_SRC_VELOCITY_SORT;
            w.run(4);
            w.sources[0].position.x = 600;
            w.run(4);
            CHECK(lib.api->world_destroy(lib.ctx, w.handle) == AGES_OK);
        }
        CHECK(lib.api->layout_unregister(lib.ctx, 1) == AGES_OK);
    }
    CHECK(accepted > 200);
    printf("AGES-PASS ws-a.5-layout 10000 mutated layouts, %u accepted and run\n", accepted);
}

void states(Host& host)
{
    Lib lib(host);
    CHECK(lib.add_layout(1, grid_scene(8).cook(lib)) == AGES_OK);
    ages_stream_world handle;
    Bytes base;
    {
        World w(lib, 1);
        handle = w.handle;
        w.sources = {source(1, 150, 150)};
        w.run(30);
        w.sources = {source(1, 700, 700)};
        w.frame();  // leaves pending ops, warming proxies and history behind
        base = lib.save();
    }

    ages::Rng rng(2);
    uint32_t accepted = 0, ran = 0;
    for (int i = 0; i < 10000; ++i) {
        Bytes blob = base;
        mutate(rng, &blob, i % 4 == 0 ? 0 : sizeof(ages_state_header));
        if (i % 2 && blob.size() >= sizeof(ages_state_header)) {
            blob.resize(blob.size() & ~size_t(7));
            const uint64_t size = blob.size();
            const uint32_t crc = ages::crc32(blob.data() + sizeof(ages_state_header), size - sizeof(ages_state_header));
            memcpy(blob.data() + offsetof(ages_state_header, total_size), &size, sizeof size);
            memcpy(blob.data() + offsetof(ages_state_header, crc32), &crc, sizeof crc);
        }
        const Bytes exact(blob.begin(), blob.end());
        const ages_result r = lib.load(exact);
        CHECK(allowed(r) || (r == AGES_ERR_INVALID_ARG && exact.empty()));
        if (r != AGES_OK) continue;
        ++accepted;
        lib.save();
        ages_stream_world_info info = {sizeof info, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        if (lib.api->world_get_info(lib.ctx, handle, &info) != AGES_OK) continue;
        ++ran;
        World w(lib, handle);
        w.time = 1.0;
        w.sources = {source(1, 700, 700)};
        w.run(4);
        w.sources = {source(1, 150, 150)};
        w.run(4);
    }
    CHECK(accepted > 200 && ran > 100);
    printf("AGES-PASS ws-a.5-state 10000 mutated states, %u accepted, %u run\n", accepted, ran);
}

}  // namespace

int main()
{
    Host host;
    layouts(host);
    states(host);
    CHECK(host.live == 0);
    return 0;
}
