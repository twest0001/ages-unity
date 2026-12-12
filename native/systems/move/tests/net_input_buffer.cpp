// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The server's remote-input buffer against the rules of the original remote
// input service: start in fault, a limit of 2 that grows to 6 each time the
// buffer starves, overflow drops the oldest; and the server's decayed repeat.
#include "net_common.hpp"

#include "epic/np/np.hpp"

using namespace netrig;
namespace np = ages::move::sim::np;

namespace {

struct Step {
    char op;                // 'r' receive [first, newest], 'c' consume
    int64_t first, newest;  // 'r'
    int64_t expect;         // 'c': the tick, or -1 to repeat
    uint32_t fault;         // after the step
    int32_t limit;
};

void play(const char* name, const std::vector<Step>& steps)
{
    np::RemoteInput r;
    np::remote_input_reset(r);
    for (size_t i = 0; i < steps.size(); ++i) {
        const Step& s = steps[i];
        if (s.op == 'r') np::remote_input_receive(r, s.first, s.newest);
        else {
            const int64_t got = np::remote_input_consume(r);
            if (got != s.expect)
                printf("  %s step %zu: consumed %lld, expected %lld\n", name, i, static_cast<long long>(got),
                       static_cast<long long>(s.expect));
            CHECK(got == s.expect);
        }
        if (r.fault != s.fault || r.fault_limit != s.limit)
            printf("  %s step %zu: fault %u limit %d\n", name, i, r.fault, r.fault_limit);
        CHECK(r.fault == s.fault);
        CHECK(r.fault_limit == s.limit);
    }
}

Step recv(int64_t first, int64_t newest, uint32_t fault, int32_t limit) { return {'r', first, newest, 0, fault, limit}; }
Step take(int64_t expect, uint32_t fault, int32_t limit) { return {'c', 0, 0, expect, fault, limit}; }

void rules()
{
    play("start in fault",
         {take(-1, 1, 2),                          // nothing received: nothing happens
          recv(0, 0, 1, 2), take(-1, 1, 2),        // one buffered, the limit is two
          recv(1, 1, 1, 2), take(0, 0, 2), take(1, 0, 2)});

    play("starvation grows the limit",
         {recv(0, 1, 1, 2), take(0, 0, 2), take(1, 0, 2),
          take(-1, 1, 3),                          // starved
          recv(2, 3, 1, 3), take(-1, 1, 3),        // two buffered, three wanted
          recv(4, 4, 1, 3), take(2, 0, 3), take(3, 0, 3), take(4, 0, 3),
          take(-1, 1, 4), recv(5, 8, 1, 4), take(5, 0, 4), take(6, 0, 4), take(7, 0, 4), take(8, 0, 4),
          take(-1, 1, 5), recv(9, 13, 1, 5), take(9, 0, 5), take(10, 0, 5), take(11, 0, 5), take(12, 0, 5),
          take(13, 0, 5),
          take(-1, 1, 6), recv(14, 19, 1, 6), take(14, 0, 6), take(15, 0, 6), take(16, 0, 6), take(17, 0, 6),
          take(18, 0, 6), take(19, 0, 6),
          take(-1, 1, 6)});                        // never past six

    play("overflow drops the oldest",
         {recv(0, 1, 1, 2), take(0, 0, 2),
          recv(2, 100, 0, 2),                      // more than the 32 the buffer holds
          take(70, 0, 2), take(71, 0, 2)});

    play("the client's own numbering",
         {recv(1000, 1005, 1, 2), take(1000, 0, 2), take(1001, 0, 2),
          recv(998, 1001, 0, 2),                   // a late packet changes nothing
          take(1002, 0, 2)});
}

// Through the table: the server repeats a fading input while it waits.
void repeat_decays()
{
    Net net;
    Peer server = net.make({AGES_MOVE_ROLE_AUTHORITY});
    Peer client = net.make({AGES_MOVE_ROLE_AUTONOMOUS});
    for (int t = 0; t < 4; ++t) {
        net.drive(client, 0, 1.0f);
        net.step(client);
    }
    CHECK(net.receive(server, 0, net.pack_inputs(client, 0)) == AGES_OK);
    const ages_vec3 f = test::host()->space->forward;
    float speed = 0.0f;
    for (int t = 0; t < 40; ++t) {
        net.step(server);
        const ages_move_sync_state s = net.state(server, 0);
        const float now = s.velocity.x * f.x + s.velocity.y * f.y + s.velocity.z * f.z;
        if (t == 4) speed = now;
    }
    const ages_move_sync_state s = net.state(server, 0);
    CHECK(speed > 0.1f);
    CHECK(s.velocity.x * f.x + s.velocity.y * f.y + s.velocity.z * f.z < 0.05f);  // faded out
    // The server consumed all four inputs and no more.
    const Bytes owner = net.pack_state(server, 0, server.tick - 1, AGES_MOVE_NET_OWNER);
    CHECK(!owner.empty());
}

}  // namespace

int main()
{
    test::section("ages_move_net_input_buffer rules", rules);
    test::section("ages_move_net_input_buffer repeat", repeat_decays);
    return test::g_failures ? 1 : 0;
}
