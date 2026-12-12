// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The query journal, driven by a hostile stand-in simulation: answered requests
// are reused byte for byte, at most 16 queries a round are emitted, and more
// than 128 queries or too few rounds keep the start state and report it.
#include "core_common.hpp"

#include "src/runtime.hpp"

using namespace rig;
namespace sim = ages::move::sim;

namespace {

int g_chain = 1;        // queries that each depend on the one before
int g_independent = 0;  // queries that depend on nothing

ages_move_query line(const sim::Vec3& from, const sim::Vec3& to)
{
    ages_move_query q;
    memset(&q, 0, sizeof(q));
    q.kind = AGES_MOVE_QUERY_LINE;
    q.start = from;
    q.end = to;
    return q;
}

void hostile(const sim::SimTickArgs& args, sim::FullState& state, sim::QueryHook& hook, sim::EventSink&)
{
    ages_move_sync_state s = {};
    sim::to_sync_state(state, s);
    const sim::Vec3 start(s.position);
    sim::Vec3 at = start;
    for (int i = 0; i < g_chain; ++i) {
        const ages_move_query_result& r = hook.query(line(at, at + sim::Vec3(0, 0, -3)));
        const float found = r.hit_count ? r.hits[0].time : 0.5f;
        at = at + sim::Vec3(0.01f * (1.0f + found), 0, 0);
    }
    for (int i = 0; i < g_independent; ++i)
        (void)hook.query(line(start + sim::Vec3(0, float(i) * 0.01f, 0), start + sim::Vec3(0, float(i) * 0.01f, -1)));
    s.position = at + sim::Vec3(1, 0, 0);
    sim::set_sync_state(*args.set, state, s);
}

}  // namespace

int main()
{
    test::section("ages_move_core_journal", [] {
        Options o;
        o.speculation = AGES_MOVE_SPECULATE_CLEAR;
        o.flags = 0;

        // A chain of five: one real answer more per round, nothing asked twice.
        {
            Rig r(o);
            r.ctx->simulate = hostile;
            r.make_world();
            r.add(0, 0, 0);
            g_chain = 5;
            g_independent = 0;
            const float x0 = r.states()[0].position.x;
            std::vector<ages_move_query> asked;
            const uint32_t n = r.begin_tick();
            std::vector<ages_move_query> q(AGES_MOVE_MAX_QUERIES_PER_ROUND);
            std::vector<ages_move_query_result> res(q.size());
            uint32_t rounds = 0;
            for (uint32_t round = 0; round < 32; ++round) {
                const ages_view v = {q.data(), q.size(), sizeof(q[0]), 0};
                const ages_move_step_packet p = {r.world, round, 0, &v};
                uint32_t total = 0;
                CHECK(api()->step_range(r.ctx, &p, 0, n, &total) == AGES_OK);
                if (!total) break;
                ++rounds;
                for (uint32_t i = 0; i < total; ++i) {
                    for (const ages_move_query& before : asked) CHECK(memcmp(&before, &q[i], sizeof(q[i])) != 0);
                    asked.push_back(q[i]);
                    toy_query(&r.toy, &q[i], &res[i]);
                }
                const ages_cview qs = {q.data(), total, sizeof(q[0]), 0};
                const ages_cview rs = {res.data(), total, sizeof(res[0]), 0};
                const ages_move_resolve_packet resolve = {r.world, &qs, &rs};
                CHECK(api()->resolve_range(r.ctx, &resolve, 0, total) == AGES_OK);
                // The same answers again are not pending any more.
                CHECK(api()->resolve_range(r.ctx, &resolve, 0, total) == AGES_ERR_INVALID_ARG);
            }
            r.end_tick(n);
            CHECK(rounds >= 2 && rounds <= 6);
            CHECK(r.stats.budget == 0);
            CHECK(r.states()[0].position.x > x0 + 1.0f);
        }

        // Too few rounds: the start state stays and the budget is reported.
        {
            Options few = o;
            few.rounds = 2;
            Rig r(few);
            r.ctx->simulate = hostile;
            r.make_world();
            r.add(0, 0, 0);
            g_chain = 6;
            const auto before = r.states();
            r.run_tick();
            CHECK(r.stats.batches.back() == 2);
            CHECK(r.stats.budget == 1);
            CHECK(r.events.size() == 1 && r.events[0].kind == AGES_MOVE_EVENT_QUERY_BUDGET);
            CHECK(same_states(before, r.states()));
            ages_move_world_stats stats = {};
            stats.size = sizeof(stats);
            stats.version = AGES_MOVE_WORLD_STATS_VERSION;
            CHECK(api()->world_stats(r.ctx, r.world, &stats) == AGES_OK && stats.budget_exceeded == 1);
        }

        // A cold tick needs more rounds than the budget: with PREVIOUS_TICK the
        // answers carry over, so the character gets past it and stays past it,
        // also when ticks are re-simulated.
        {
            Options tight = o;
            tight.speculation = AGES_MOVE_SPECULATE_PREVIOUS_TICK;
            tight.rounds = 3;
            Rig r(tight);
            r.ctx->simulate = hostile;
            r.make_world();
            r.add(-20, 0, 0);  // open floor: the same answers every tick
            g_chain = 8;
            g_independent = 0;
            for (int i = 0; i < 6; ++i) r.run_tick();
            const uint32_t failed = r.stats.budget;
            CHECK(failed >= 1 && failed <= 3);
            for (int i = 0; i < 4; ++i) r.run_tick();
            CHECK(r.stats.budget == failed);
            const auto after = r.states();
            CHECK(api()->resim_begin(r.ctx, r.world, r.tick_number - 3) == AGES_OK);
            r.tick_number -= 3;
            for (int i = 0; i < 3; ++i) r.run_tick(AGES_MOVE_TICK_RESIM);
            CHECK(r.stats.budget == failed && same_states(after, r.states()));
        }

        // A zero-filled world desc: 16 rounds and previous-tick speculation, so a
        // tick needing more than 16 gets through on the next one.
        {
            Options zero = o;
            zero.rounds = 0;
            zero.speculation = AGES_MOVE_SPECULATE_DEFAULT;
            for (int chain : {16, 20}) {
                Rig r(zero);
                r.ctx->simulate = hostile;
                r.make_world();
                r.add(-20, 0, 0);
                g_chain = chain;
                g_independent = 0;
                r.run_tick();
                CHECK(r.stats.batches.back() == 16 && r.stats.budget == (chain > 16 ? 1u : 0u));
                r.run_tick();
                CHECK(r.stats.budget == (chain > 16 ? 1u : 0u));
            }
        }

        // 128 slots: 113 queries fit, 201 do not.
        for (int independent : {112, 200}) {
            Rig r(o);
            r.ctx->simulate = hostile;
            r.make_world();
            r.add(0, 0, 0);
            g_chain = 1;
            g_independent = independent;
            const auto before = r.states();
            const uint32_t n = r.begin_tick();
            const uint32_t batches = r.rounds(n);
            r.end_tick(n);
            CHECK(batches <= 9);
            if (independent < 128) {
                CHECK(r.stats.budget == 0 && !same_states(before, r.states()));
            } else {
                CHECK(r.stats.budget == 1 && same_states(before, r.states()));
                CHECK(r.stats.queries <= AGES_MOVE_MAX_QUERIES_PER_TICK + 8);
            }
        }
    });
    return test::g_failures ? 1 : 0;
}
