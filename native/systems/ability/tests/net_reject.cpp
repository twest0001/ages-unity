// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ABL-C-2, rejection: after the server refuses, the client's state is the state
// of a client that never predicted, and each predicted cue got one Removed.
#include <map>

#include "ages/core/blob.hpp"
#include "net_fixture.hpp"

using namespace netfix;

namespace {

// Zeroes `size` bytes starting `from_end` bytes before the end.
void mask(Bytes& payload, size_t from_end, size_t size)
{
    CHECK(payload.size() >= from_end);
    if (payload.size() < from_end) return;
    for (size_t i = 0; i < size; ++i) payload[payload.size() - from_end + i] = 0;
}

// Chunk payloads by tag, ANET left out. What a prediction may leave behind is
// allocator bookkeeping, which cannot be rolled back without handing out an id
// or a sequence number twice, so it is masked: the world's event sequence (the
// last record in AWLD), the actor's application order (AACT, one actor), and
// the effect and activation handle pools (AEFF, AACV: their live contents are
// checked through the lists instead).
std::map<uint32_t, Bytes> chunks(const Bytes& blob)
{
    std::map<uint32_t, Bytes> out;
    ages::BlobReader r;
    CHECK(r.open(blob.data(), blob.size(), "ability") == AGES_OK);
    ages_state_chunk c = {};
    while (r.next_chunk(&c)) {
        Bytes payload(size_t(r.remaining()));
        if (!payload.empty()) CHECK(r.read(payload.data(), payload.size()) == AGES_OK);
        if (c.tag == AGES_FOURCC('A', 'W', 'L', 'D')) mask(payload, 8, 4);
        if (c.tag == AGES_FOURCC('A', 'A', 'C', 'T')) mask(payload, 24, 8);
        if (c.tag != AGES_FOURCC('A', 'N', 'E', 'T') && c.tag != AGES_FOURCC('A', 'E', 'F', 'F') &&
            c.tag != AGES_FOURCC('A', 'A', 'C', 'V'))
            out[c.tag] = payload;
    }
    return out;
}

struct Run {
    Net net{100, 0, 0};
    uint32_t me;
    ages_ab_actor ca, sa;
    explicit Run(bool predict)
    {
        net.link->reject_every = 1;
        me = net.add_actor(true);
        ca = net.on_client(me);
        sa = net.on_server(me);
        net.server.grant(sa, kCast);
        net.run(30);
        net.client.clear_events();
        if (predict) {
            const ages_ab_activate_result r = net.client.activate(net.client.grant_of(ca, kCast));
            CHECK(r.result == AGES_AB_ACT_OK);
            CHECK(net.client.value(ca, name_id("Mana")) == 70.0f);
            CHECK(net.client.value(ca, name_id("MoveSpeed")) == 700.0f);
            net.flush();
        }
        net.run(60);
        net.client.drain();
    }
};

void reject()
{
    Run predicted(true), never(false);
    Side& c = predicted.net.client;
    const ages_ab_actor a = predicted.ca;
    CHECK(predicted.net.link->stats.forced_rejects == 1);
    CHECK(c.value(a, name_id("Mana")) == 100.0f);
    CHECK(c.value(a, name_id("Health")) == 50.0f);
    CHECK(c.value(a, name_id("MoveSpeed")) == 600.0f);
    CHECK(c.tags(a, tag("Status.Casting")) == 0);
    CHECK(c.tags(a, tag("Status.Buffed")) == 0);
    CHECK(c.tags(a, tag("Cooldown.Cast")) == 0);
    CHECK(c.active(a) == 0);
    uint32_t effects = 1;
    CHECK(c.api->effects_list(c.ctx, c.world, a, nullptr, nullptr, 0, &effects) == AGES_OK);
    CHECK(effects == 0);
    CHECK(events_of(c.events, AGES_AB_EV_ABILITY_FAILED, AGES_AB_ACT_FAILED_REJECTED) == 1);
    CHECK(events_of(c.events, AGES_AB_EV_PREDICTION) == 1);
    for (const ages_ab_event& e : c.events)
        if (e.kind == AGES_AB_EV_PREDICTION) CHECK(e.i1 == 0);
    CHECK(cues(c.events, "Cue.Buff", AGES_AB_CUE_ON_ACTIVE) == 1);
    CHECK(cues(c.events, "Cue.Buff", AGES_AB_CUE_REMOVED) == 1);
    CHECK(predicted.net.mismatches() == 0);

    const std::map<uint32_t, Bytes> a_chunks = chunks(c.save()), b_chunks = chunks(never.net.client.save());
    CHECK(a_chunks.size() == b_chunks.size());
    for (const auto& kv : b_chunks) {
        const auto found = a_chunks.find(kv.first);
        const bool same = found != a_chunks.end() && found->second == kv.second;
        if (!same) printf("  chunk %.4s differs\n", reinterpret_cast<const char*>(&kv.first));
        CHECK(same);
    }
    predicted.net.healthy();
}

}  // namespace

int main()
{
    section("ABL-C-2 reject: exact rollback", reject);
    return g_failures ? 1 : 0;
}
