// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Damaged state blobs (rewritten, so the checksum matches) through state_load;
// those that load are rendered. Seeded. Meant for ASan and UBSan. Argument:
// iterations.
#include <stdlib.h>

#include "ages/core/blob.hpp"
#include "ages/core/rng.hpp"
#include "tests/music_fixture.hpp"

using namespace mus_test;

namespace {

Bytes damaged(Fixture& f, const Bytes& blob, ages::Rng& rng)
{
    ages::BlobReader r;
    CHECK(r.open(blob.data(), blob.size(), "music") == AGES_OK);
    ages::BlobWriter w(ages::Host(&f.host.api), "music", AGES_MUS_STATE_SCHEMA);
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        Bytes payload((size_t)r.remaining());
        CHECK(r.read(payload.data(), payload.size()) == AGES_OK);
        // Mostly near the front of a chunk, where the fixed fields are.
        if (!payload.empty() && rng.next_below(2)) {
            const uint32_t span = rng.next_below(2) && payload.size() > 512 ? 512u : (uint32_t)payload.size();
            for (uint32_t n = 1 + rng.next_below(4); n; --n) payload[rng.next_below(span)] = (uint8_t)rng.next();
        }
        w.begin_chunk(chunk.tag, chunk.version, chunk.flags);
        w.write(payload.data(), payload.size());
        w.end_chunk();
    }
    Bytes out;
    const ages_writer writer = {&out, [](void* user, const void* data, uint64_t size) -> ages_result {
                                    auto* bytes = static_cast<const uint8_t*>(data);
                                    static_cast<Bytes*>(user)->insert(static_cast<Bytes*>(user)->end(), bytes,
                                                                      bytes + size);
                                    return AGES_OK;
                                }};
    CHECK(w.finish(&writer) == AGES_OK);
    return out;
}

}  // namespace

int main(int argc, char** argv)
{
    const long iterations = argc > 1 ? atol(argv[1]) : 3000;
    Fixture f;
    CHECK(f.add_song(1, test_midi()) == AGES_OK);
    const ages_mus_player p = f.player(1);
    float audio[2 * 512];
    f.render(p, audio, 500, nullptr, 0, nullptr);
    const ages_mus_command c = command(p, AGES_MUS_CMD_STOP, AGES_MUS_QUANT_BAR);
    CHECK(f.api->player_post(f.ctx, &c, 1) == AGES_OK);
    const Bytes good = f.save();
    ages::Rng rng(1);
    long loaded = 0;
    for (long i = 0; i < iterations; ++i) {
        const Bytes blob = damaged(f, good, rng);
        if (f.desc->state_load(f.ctx, blob.data(), blob.size()) != AGES_OK) continue;
        ++loaded;
        ages_mus_event events[64];
        for (int k = 0; k < 2; ++k) f.render(p, audio, 512, events, 64, nullptr);
    }
    f.shutdown();
    printf("ages_music fuzz_state: ok (%ld of %ld loaded)\n", loaded, iterations);
    return 0;
}
