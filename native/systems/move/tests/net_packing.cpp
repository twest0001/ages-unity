// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The packet format: inputs and owner states come back bit for bit, proxy
// states within the quantization steps, and 100000 damaged packets are refused
// without a crash.
#include "net_common.hpp"

#include "ages/core/blob.hpp"
#include "src/net/packet.hpp"

using namespace netrig;
namespace net = ages::move::net;
namespace np = ages::move::sim::np;

namespace {

struct Random {
    uint64_t s = 0x2545f4914f6cdd1dull;
    uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return uint32_t(s >> 16);
    }
    uint32_t below(uint32_t n) { return next() % n; }
    float real(float scale) { return (float(below(200001)) / 100000.0f - 1.0f) * scale; }
};

ages_quat random_quat(Random& r)
{
    const ages_quat q = {r.real(1.0f), r.real(1.0f), r.real(1.0f), r.real(1.0f) + 0.001f};
    return ages::dmath::quat_normalize(q);
}

void inputs_round_trip()
{
    Random r;
    for (int run = 0; run < 500; ++run) {
        ages_move_input in[AGES_MOVE_NET_MAX_INPUTS], out[AGES_MOVE_NET_MAX_INPUTS];
        const uint32_t n = 1 + r.below(AGES_MOVE_NET_MAX_INPUTS);
        for (uint32_t i = 0; i < n; ++i) {
            in[i] = i && r.below(2) ? in[i - 1] : net::neutral_input();
            if (r.below(2)) in[i].move_input = ages_vec3{r.real(1.0f), r.real(1.0f), r.real(1.0f)};
            if (r.below(2)) in[i].control_rotation = random_quat(r);
            in[i].flags = r.below(32);
            in[i].buttons = r.next();
            in[i].base_body = r.below(3) ? 0 : (uint64_t(r.next()) << 32) | r.next();
        }
        uint8_t bytes[net::kMaxPacketBytes];
        net::Writer w = {bytes, sizeof(bytes), 0};
        net::begin_packet(w, net::kKindInputs, uint16_t(n), 100);
        net::write_inputs(w, in, n);
        net::end_packet(w);
        CHECK(w.fits());
        net::Head head;
        net::Reader payload;
        CHECK(net::open_packet(bytes, w.size, head, payload));
        CHECK(head.kind == net::kKindInputs && head.count == n && head.tick == 100);
        CHECK(net::read_inputs(payload, out, n) && payload.done());
        CHECK(memcmp(in, out, n * sizeof(in[0])) == 0);
    }
}

void owner_round_trip()
{
    Random r;
    for (int run = 0; run < 500; ++run) {
        ages::move::sim::FullState in, out;
        uint8_t* p = reinterpret_cast<uint8_t*>(&in);
        const uint32_t zeros = r.below(101);
        for (size_t i = 0; i < sizeof(in); ++i) p[i] = r.below(100) < zeros ? 0 : uint8_t(r.next());
        uint8_t bytes[net::kMaxPacketBytes];
        net::Writer w = {bytes, sizeof(bytes), 0};
        net::write_owner(w, 7, in);
        CHECK(w.fits());
        net::Reader rd = {bytes, w.size, 0, false};
        int64_t consumed = 0;
        CHECK(net::read_owner(rd, consumed, out) && rd.done());
        CHECK(consumed == 7 && memcmp(&in, &out, sizeof(in)) == 0);
    }
}

void proxy_round_trip()
{
    Random r;
    const float mpu = 0.01f;  // a centimetre host: steps of 0.01 and 0.1 units
    for (int run = 0; run < 2000; ++run) {
        np::ProxySample in, out;
        memset(&in, 0, sizeof(in));
        in.position = ages_vec3{r.real(50000.0f), r.real(50000.0f), r.real(50000.0f)};
        in.velocity = ages_vec3{r.real(3000.0f), r.real(3000.0f), r.real(3000.0f)};
        in.orientation = random_quat(r);
        in.mode = r.next();
        in.flags = r.below(8);
        in.half_height = 88.0f;
        if (r.below(2)) {
            in.base_body = 1 + r.next();
            in.base_position = ages_vec3{r.real(100.0f), r.real(100.0f), r.real(100.0f)};
            in.base_rotation = random_quat(r);
        }
        uint8_t bytes[256];
        net::Writer w = {bytes, sizeof(bytes), 0};
        net::write_proxy(w, in, mpu);
        CHECK(w.fits() && w.size < 100);
        net::Reader rd = {bytes, w.size, 0, false};
        CHECK(net::read_proxy(rd, out, mpu) && rd.done());
        const float position_error = 0.006f + 50000.0f * 1.2e-7f;  // half a step and float rounding
        const float velocity_error = 0.06f;
        CHECK(ages::dmath::length_sq(ages::dmath::sub(in.position, out.position)) < 3 * position_error * position_error);
        CHECK(ages::dmath::length_sq(ages::dmath::sub(in.velocity, out.velocity)) < 3 * velocity_error * velocity_error);
        const ages_quat a = in.orientation, b = out.orientation;
        CHECK(__builtin_fabsf(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w) > 0.999999f);
        CHECK(in.mode == out.mode && in.flags == out.flags && in.base_body == out.base_body);
    }
}

// Twelve long linear-velocity moves, more than a character keeps active. Other
// move kinds and modifiers carry more data, up to the size of the whole state, so
// hosts should not count on AGES_MOVE_NET_MAX_STATE_BYTES in every case.
void full_owner_packet()
{
    Net n;
    Peer server = n.make({AGES_MOVE_ROLE_AUTHORITY});
    for (int t = 0; t < 12; ++t) {
        ages_move_linear_velocity_params p = {};
        p.size = sizeof(p);
        p.version = 1;
        p.common.duration = 10.0f;
        p.common.mix_mode = AGES_MOVE_MIX_ADDITIVE_VELOCITY;
        p.velocity = ages_vec3{0.11f, 0.07f, 0.13f};
        ages_move_command c = {};
        c.character = server.characters[0];
        c.tick = AGES_MOVE_NO_TICK;
        c.type = AGES_MOVE_CMD_LAYERED_MOVE;
        c.kind = AGES_MOVE_LAYERED_LINEAR_VELOCITY;
        c.params = &p;
        CHECK(api()->commands_queue(n.ctx, &c, 1, nullptr) == AGES_OK);
        n.step(server);
    }
    uint8_t bytes[4096];
    const ages_view v = {bytes, sizeof(bytes), 1, 0};
    uint32_t size = 0;
    CHECK(api()->net_pack_state(n.ctx, server.characters[0], server.tick - 1, AGES_MOVE_NET_OWNER, &v, &size) == AGES_OK);
    printf("  owner packet with the move slots full: %u bytes\n", size);
    CHECK(size <= AGES_MOVE_NET_MAX_STATE_BYTES);
}

void fix_crc(Bytes& b)
{
    if (b.size() < 4) return;
    const uint32_t crc = ages::crc32(b.data(), b.size() - 4);
    memcpy(b.data() + b.size() - 4, &crc, 4);
}

void fuzz()
{
    Net n;
    Peer server = n.make({AGES_MOVE_ROLE_AUTHORITY});
    Peer client = n.make({AGES_MOVE_ROLE_AUTONOMOUS, AGES_MOVE_ROLE_SIMULATED});
    for (int t = 0; t < 12; ++t) {
        n.drive(client, 0, 1.0f);
        n.step(client);
        CHECK(n.receive(server, 0, n.pack_inputs(client, 0)) == AGES_OK);
        n.step(server);
    }
    struct Target {
        Peer* peer;
        size_t character;
        Bytes packet;
    };
    const Target targets[3] = {
        {&server, 0, n.pack_inputs(client, 0, 16)},
        {&client, 0, n.pack_state(server, 0, server.tick - 1, AGES_MOVE_NET_OWNER)},
        {&client, 1, n.pack_state(server, 0, server.tick - 1, AGES_MOVE_NET_PROXY)},
    };
    CHECK(targets[1].packet.size() <= AGES_MOVE_NET_MAX_STATE_BYTES);

    Random r;
    uint32_t accepted = 0;
    for (int i = 0; i < 100000; ++i) {
        // Mostly each packet to its own receiver, sometimes to another's.
        const Target& source = targets[r.below(3)];
        const Target& target = r.below(10) ? source : targets[r.below(3)];
        Bytes b = source.packet;
        const uint32_t how = r.below(5);
        if (how == 0) b.resize(r.below(uint32_t(b.size())));
        else if (how == 1) b.resize(b.size() + 1 + r.below(64), uint8_t(r.next()));
        if (how == 4) {
            b.resize(1 + r.below(300));
            for (uint8_t& v : b) v = uint8_t(r.next());
        } else {
            for (uint32_t k = 0, flips = 1 + r.below(6); k < flips && !b.empty(); ++k)
                b[r.below(uint32_t(b.size()))] ^= uint8_t(1 + r.below(255));
        }
        const bool sealed = r.below(2) != 0;  // half get a valid CRC, to reach the parsers
        if (sealed) fix_crc(b);
        int64_t resim = 0;
        const ages_result res = n.receive(*target.peer, target.character, b, &resim);
        CHECK(res == AGES_OK || res == AGES_ERR_CORRUPT_DATA);
        if (!sealed) CHECK(res == AGES_ERR_CORRUPT_DATA);
        accepted += res == AGES_OK;
        if (resim != AGES_MOVE_NO_TICK) n.resimulate(*target.peer, resim);
        if (i % 5000 == 4999) {
            n.step(client);
            n.step(server);
        }
    }
    printf("  fuzz: %u of 100000 sealed packets were still valid\n", accepted);
}

}  // namespace

int main()
{
    test::section("ages_move_net_packing inputs", inputs_round_trip);
    test::section("ages_move_net_packing owner", owner_round_trip);
    test::section("ages_move_net_packing proxy", proxy_round_trip);
    test::section("ages_move_net_packing full owner", full_owner_packet);
    test::section("ages_move_net_packing fuzz", fuzz);
    return test::g_failures ? 1 : 0;
}
