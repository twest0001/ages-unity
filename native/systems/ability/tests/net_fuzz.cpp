// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ABL-C-6: random and damaged messages and snapshots never crash either side,
// damaged snapshots are refused, and the next full snapshot puts the client
// right. Run under ASan + UBSan for the acceptance run (100k inputs).
#include <stddef.h>

#include "ages/core/blob.hpp"
#include "net_fixture.hpp"

using namespace netfix;

namespace {

uint64_t g_rng = 0x2545F4914F6CDD1Dull;
uint32_t rnd(uint32_t below)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return below ? uint32_t((g_rng >> 16) % below) : 0u;
}

Bytes snapshot(Net& net, uint32_t actor, int32_t audience)
{
    Bytes out;
    const ages_writer w = {&out, append_bytes};
    CHECK(net.server.api->net_write_actor(net.server.ctx, net.server.world, net.on_server(actor), audience, &w) ==
          AGES_OK);
    return out;
}

void damage(Bytes& b)
{
    if (b.empty()) return;
    switch (rnd(4)) {
    case 0: b.resize(rnd(uint32_t(b.size()))); break;
    case 1:
        for (uint32_t i = 1 + rnd(8); i > 0; --i) b[rnd(uint32_t(b.size()))] ^= uint8_t(1u << rnd(8));
        break;
    case 2: {
        const uint32_t at = rnd(uint32_t(b.size()));
        const uint32_t value = rnd(2) ? 0xFFFFFFFFu : rnd(0x10000u);
        for (uint32_t i = 0; i < 4 && at + i < b.size(); ++i) b[at + i] = uint8_t(value >> (8 * i));
        break;
    }
    default:
        for (uint32_t i = rnd(64); i > 0; --i) b.push_back(uint8_t(rnd(256)));
        break;
    }
}

// Make the damage pass the header check, so the parsers behind it see it.
void reseal(Bytes& b)
{
    if (b.size() < sizeof(ages_state_header)) return;
    const uint32_t crc = ages::crc32(b.data() + sizeof(ages_state_header), b.size() - sizeof(ages_state_header));
    memcpy(b.data() + offsetof(ages_state_header, crc32), &crc, sizeof crc);
}

ages_ab_net_msg random_message(Net& net, uint32_t me)
{
    ages_ab_net_msg m = {};
    m.kind = int32_t(rnd(12));
    m.actor_net_id = rnd(8) ? net.link->actors[me].net_id : rnd(5);
    m.grant_net_id = rnd(40) | (rnd(2) ? 0x100000000ull : 0);
    m.pkey.current = int16_t(rnd(rnd(8) ? 60 : 65536));
    m.pkey.base = int16_t(rnd(60));
    m.pkey.flags = uint16_t(rnd(6) ? 0 : rnd(4));
    m.pkey2.current = int16_t(rnd(60));
    m.pkey2.flags = uint16_t(rnd(3) ? 1 : 0);
    m.tag = rnd(3) ? 0 : tag("Ability.Cast");
    m.i0 = int32_t(rnd(8)) - 1;
    m.f0 = float(rnd(1000));
    m.user = g_rng;
    return m;
}

void fuzz()
{
    Net net(60, 0, 0);
    const uint32_t me = net.add_actor(true);
    const uint32_t other = net.add_actor(false);
    net.server.grant(net.on_server(me), kCast);
    for (int i = 0; i < 16; ++i) net.server.grant(net.on_server(me), kMatrix + uint64_t(i));
    net.run(20);
    net.server.host.api.log = [](void*, int32_t, const char*, const char*) {};
    net.client.host.api.log = net.server.host.api.log;
    // A scratch client takes the resealed snapshots: damaged content that passes
    // the CRC may legitimately mislead it.
    Net scratch(60, 0, 0);
    scratch.add_actor(true);
    scratch.add_actor(false);
    scratch.client.host.api.log = net.server.host.api.log;

    const char* env = getenv("AGES_FUZZ_COUNT");
    const uint32_t count = env ? uint32_t(atoi(env)) : 100000u;
    uint32_t refused = 0, accepted = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t kind = rnd(10);
        if (kind < 6) {
            const ages_ab_net_msg m = random_message(net, me);
            if (rnd(2)) CHECK(net.server.api->net_receive(net.server.ctx, net.server.world,
                                                          rnd(8) ? NETLB_PEER : rnd(3), &m, 1) == AGES_OK);
            else CHECK(net.client.api->net_receive(net.client.ctx, net.client.world, 0, &m, 1) == AGES_OK);
        } else {
            const uint32_t actor = rnd(2) ? me : other;
            Bytes b = snapshot(net, actor, actor == me ? AGES_AB_AUDIENCE_OWNER : AGES_AB_AUDIENCE_PROXY);
            const Bytes good = b;
            damage(b);
            if (kind < 9) {
                if (b == good) continue;
                const ages_result res = net.client.api->net_read_actor(net.client.ctx, net.client.world,
                                                                       net.on_client(actor), b.data(), b.size());
                (res < 0 ? refused : accepted) += 1;
            } else {
                reseal(b);
                scratch.client.api->net_read_actor(scratch.client.ctx, scratch.client.world, scratch.on_client(actor),
                                                   b.data(), b.size());
                scratch.client.drain();
                scratch.client.events.clear();
            }
        }
        if (rnd(16) == 0) {
            net.tick();
            net.server.events.clear();
            net.client.events.clear();
        }
    }
    // Truncated and bit-flipped blobs fail the size or CRC check. Appended
    // bytes lie outside the blob and may be accepted unchanged.
    CHECK(refused > accepted);
    // The next full snapshot repairs whatever the random messages did.
    net.run(200);
    net.link->watermark = 0;
    net.run(40);
    CHECK(net.mismatches() == 0);
    printf("  %u inputs, %u damaged snapshots refused, %u harmless\n", count, refused, accepted);
}

}  // namespace

int main()
{
    section("ABL-C-6 net fuzz", fuzz);
    return g_failures ? 1 : 0;
}
