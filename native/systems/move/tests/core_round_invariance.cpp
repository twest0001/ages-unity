// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The result of a tick depends only on the start state, input, commands and real
// query answers: speculation policy, provider, range splits and resolve order
// never change it. Re-simulation from history reproduces it bit for bit.
#include "core_common.hpp"

using namespace rig;

namespace {

constexpr int kTicks = 400;

struct Run {
    std::vector<std::vector<ages_move_sync_state>> trace;
    Bytes characters, history;
    uint64_t queries = 0;
};

Run play(const Options& o)
{
    Rig r(o);
    r.make_world();
    r.populate();
    Run out;
    for (int t = 0; t < kTicks; ++t) {
        if (t == 150) {
            ages_move_command c = {};
            c.character = r.characters[0];
            c.tick = AGES_MOVE_NO_TICK;
            c.type = AGES_MOVE_CMD_SET_MODE;
            c.mode = ages_name_id("flying");
            CHECK(api()->commands_queue(r.ctx, &c, 1, nullptr) == AGES_OK);
        }
        r.step();
        out.trace.push_back(r.states());
    }
    CHECK(r.stats.budget == 0);
    const Bytes blob = r.save();
    out.characters = chunk_of(blob, AGES_FOURCC('M', 'V', 'C', 'H'));
    out.history = chunk_of(blob, AGES_FOURCC('M', 'V', 'H', 'I'));
    out.queries = r.stats.queries;
    return out;
}

void same(const Run& a, const Run& b)
{
    CHECK(a.trace.size() == b.trace.size());
    int first = -1;
    for (size_t t = 0; t < a.trace.size() && first < 0; ++t)
        if (!same_states(a.trace[t], b.trace[t])) first = int(t);
    CHECK(first == -1);
    CHECK(!a.characters.empty() && a.characters == b.characters);
    CHECK(!a.history.empty() && a.history == b.history);
}

}  // namespace

int main()
{
    Options base;
    const Run reference = play(base);

    test::section("ages_move_core_round_invariance", [&] {
        Options o = base;
        o.speculation = AGES_MOVE_SPECULATE_CLEAR;
        const Run clear = play(o);
        same(reference, clear);
        CHECK(clear.queries > 0 && reference.queries > 0);
        for (uint32_t split : {1u, 7u}) {
            o = base;
            o.split = split;
            same(reference, play(o));
        }
        o = base;
        o.provider = true;
        const Run provided = play(o);
        same(reference, provided);
        CHECK(provided.queries == 0);  // the host sees none
    });

    test::section("ages_move_core_resim", [&] {
        Rig r(base);
        r.make_world();
        r.populate();
        std::vector<std::vector<ages_move_sync_state>> trace;
        for (int t = 0; t < 120; ++t) {
            r.step();
            trace.push_back(r.states());
        }
        const int64_t from = 120 - 12;
        int64_t resim = 0;
        CHECK(api()->resim_begin(r.ctx, r.world, from) == AGES_OK);
        r.tick_number = from;
        for (int64_t t = from; t < 120; ++t, ++resim) {
            // The colliders go back to where the platform was.
            ages_move_body_pose p = {};
            CHECK(api()->body_pose_at(r.ctx, r.world, kPlatform, t, &p) == AGES_OK);
            r.toy.boxes[r.platform].center = toy_from(p.position);
            r.run_tick(AGES_MOVE_TICK_RESIM);
            CHECK(same_states(r.states(), trace[size_t(t)]));
            for (const ages_move_event& e : r.events) CHECK(e.flags & AGES_MOVE_EVENTF_RESIM);
        }
        CHECK(resim == 12);
        r.step();  // and carries on as a normal tick
    });
    return test::g_failures ? 1 : 0;
}
