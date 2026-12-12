// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blobs: a save mid-note with commands waiting continues bit-identically in
// a new context, unknown chunks are skipped, truncated blobs are refused.
#include "ages/core/blob.hpp"
#include "tests/music_fixture.hpp"

using namespace mus_test;

namespace {

struct Out {
    std::vector<float> audio;
    std::vector<ages_mus_event> events;
};

Out run(Fixture& f, ages_mus_player p, uint32_t calls)
{
    Out out;
    float audio[2 * 500];
    ages_mus_event events[64];
    for (uint32_t i = 0; i < calls; ++i) {
        uint32_t n = 0;
        f.render(p, audio, 500, events, 64, &n);
        CHECK(n <= 64);
        out.audio.insert(out.audio.end(), audio, audio + 2 * 500);
        out.events.insert(out.events.end(), events, events + n);
    }
    return out;
}

bool same(const Out& a, const Out& b)
{
    return a.audio.size() == b.audio.size() && a.events.size() == b.events.size() &&
           !memcmp(a.audio.data(), b.audio.data(), a.audio.size() * sizeof(float)) &&
           (a.events.empty() || !memcmp(a.events.data(), b.events.data(), a.events.size() * sizeof a.events[0]));
}

// The blob with one extra chunk the library does not know.
Bytes with_unknown_chunk(Fixture& f, const Bytes& blob)
{
    ages::BlobReader r;
    CHECK(r.open(blob.data(), blob.size(), "music") == AGES_OK);
    ages::BlobWriter w(ages::Host(&f.host.api), "music", AGES_MUS_STATE_SCHEMA);
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        Bytes payload((size_t)r.remaining());
        CHECK(r.read(payload.data(), payload.size()) == AGES_OK);
        w.begin_chunk(chunk.tag, chunk.version, chunk.flags);
        w.write(payload.data(), payload.size());
        w.end_chunk();
    }
    w.begin_chunk(AGES_FOURCC('N', 'E', 'W', '!'), 1);
    w.put((uint64_t)42);
    w.end_chunk();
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

int main()
{
    Fixture a;
    const Bytes midi = test_midi();
    CHECK(a.add_song(1, midi) == AGES_OK);
    const ages_mus_player p = a.player(1);
    run(a, p, 7);
    // One command waiting on a boundary and one still in the queue.
    ages_mus_command c = command(p, AGES_MUS_CMD_TRANSPOSE, AGES_MUS_QUANT_BAR, AGES_MUS_NONE, 0, 12.0f);
    CHECK(a.api->player_post(a.ctx, &c, 1) == AGES_OK);
    run(a, p, 1);
    c = command(p, AGES_MUS_CMD_SET_SPEED, AGES_MUS_QUANT_BEAT, 0, 0, 1.5f);
    CHECK(a.api->player_post(a.ctx, &c, 1) == AGES_OK);
    const Bytes blob = a.save();
    const Out wanted = run(a, p, 400);
    CHECK(!wanted.events.empty());

    {
        Fixture b;
        CHECK(b.add_song(1, midi) == AGES_OK);
        CHECK(b.desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_OK);
        CHECK(same(wanted, run(b, p, 400)));
        b.shutdown();
    }
    {
        Fixture b;
        CHECK(b.add_song(1, midi) == AGES_OK);
        const Bytes more = with_unknown_chunk(a, blob);
        CHECK(b.desc->state_load(b.ctx, more.data(), more.size()) == AGES_OK);
        CHECK(same(wanted, run(b, p, 400)));
        b.shutdown();
    }
    {
        Fixture b;
        CHECK(b.add_song(1, midi) == AGES_OK);
        for (size_t n = 0; n < blob.size(); n += 1 + n / 16)
            CHECK(b.desc->state_load(b.ctx, blob.data(), n) < 0);
        ages_mus_player_state state = {};
        state.size = sizeof state;
        state.version = AGES_MUS_PLAYER_STATE_VERSION;
        CHECK(b.api->player_state(b.ctx, &p, 1, &state) == AGES_ERR_INVALID_HANDLE);
        b.shutdown();
    }
    a.shutdown();
    printf("ages_music state: ok\n");
    return 0;
}
