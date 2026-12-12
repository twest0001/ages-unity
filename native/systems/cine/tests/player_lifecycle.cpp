// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Player behaviour through the table: capture, restore and release, stop,
// finish, loops, ping-pong, reverse, jumps, scrubs, nesting and spawning.
#include "cine_test.hpp"

using test::count_of;
using test::key;
using test::kStep;
using test::Seq;

namespace {

// One float property held at 5 over [0, section_end), with an event at tick 50.
Seq held(int32_t end, int32_t section_end, int32_t completion)
{
    Seq s;
    s.end = end;
    const int32_t a = s.binding("a");
    s.track(AGES_CINE_TRACK_FLOAT, a, "x");
    s.add(0, section_end, s.constant(5.0), 1).completion = completion;
    s.track(AGES_CINE_TRACK_EVENT);
    s.add(0, end, s.event_channel({{50, 1u, 0, 0.0f}}), 1);
    return s;
}

std::vector<ages_cine_record> run(test::Fixture& fx, int steps)
{
    std::vector<ages_cine_record> all;
    for (int i = 0; i < steps; ++i) {
        const std::vector<ages_cine_record> r = fx.advance(kStep);
        all.insert(all.end(), r.begin(), r.end());
    }
    return all;
}

} // namespace

int main()
{
    test::section("capture once, then restore or release", [] {
        for (int32_t completion : {AGES_CINE_COMPLETION_RESTORE, AGES_CINE_COMPLETION_KEEP}) {
            test::Fixture fx;
            fx.load(1, fx.cook(held(1000, 500, completion)));
            fx.play(fx.create(1));
            std::vector<ages_cine_record> r = run(fx, 4);
            CHECK(count_of(r, AGES_CINE_RECORD_CAPTURE) == 1);
            CHECK(count_of(r, AGES_CINE_RECORD_RESTORE) + count_of(r, AGES_CINE_RECORD_RELEASE) == 0);
            r = run(fx, 2);
            CHECK(count_of(r, AGES_CINE_RECORD_RESTORE) == (completion == AGES_CINE_COMPLETION_RESTORE ? 1 : 0));
            CHECK(count_of(r, AGES_CINE_RECORD_RELEASE) == (completion == AGES_CINE_COMPLETION_KEEP ? 1 : 0));
        }
    });

    test::section("stop restores", [] {
        test::Fixture fx;
        fx.load(1, fx.cook(held(1000, 1000, AGES_CINE_COMPLETION_RESTORE)));
        const ages_cine_player p = fx.create(1);
        fx.play(p);
        run(fx, 2);
        CHECK(fx.api->player_stop(fx.ctx, p) == AGES_OK);
        const std::vector<ages_cine_record> r = fx.advance(kStep);
        CHECK(count_of(r, AGES_CINE_RECORD_RESTORE) == 1);
        CHECK(count_of(r, AGES_CINE_RECORD_EVENT) == 0);
        CHECK(fx.player(p).status == AGES_CINE_STATUS_STOPPED);
    });

    test::section("finish restores or holds", [] {
        for (int32_t finish : {AGES_CINE_FINISH_RESTORE, AGES_CINE_FINISH_HOLD}) {
            test::Fixture fx;
            fx.load(1, fx.cook(held(400, 400, AGES_CINE_COMPLETION_RESTORE)));
            const ages_cine_player p = fx.create(1, finish);
            fx.play(p);
            run(fx, 3);
            const std::vector<ages_cine_record> r = fx.advance(kStep);
            CHECK(count_of(r, AGES_CINE_RECORD_FINISHED) == 1);
            CHECK(count_of(r, AGES_CINE_RECORD_RESTORE) == (finish == AGES_CINE_FINISH_RESTORE ? 1 : 0));
            CHECK(fx.player(p).status == AGES_CINE_STATUS_STOPPED);
            CHECK(fx.player(p).time.tick == 399);
            if (finish == AGES_CINE_FINISH_HOLD) CHECK_NEAR(fx.value(p, "x"), 5.0, 1e-9);
        }
    });

    test::section("repeat loops and fires events each pass", [] {
        test::Fixture fx;
        fx.load(1, fx.cook(held(400, 400, AGES_CINE_COMPLETION_KEEP)));
        fx.play(fx.create(1), 1.0f, AGES_CINE_LOOP_REPEAT);
        const std::vector<ages_cine_record> r = run(fx, 5);
        CHECK(count_of(r, AGES_CINE_RECORD_EVENT) == 2);
        CHECK(count_of(r, AGES_CINE_RECORD_LOOPED) == 1);
        CHECK(count_of(r, AGES_CINE_RECORD_FINISHED) == 0);
    });

    test::section("loop count", [] {
        test::Fixture fx;
        fx.load(1, fx.cook(held(400, 400, AGES_CINE_COMPLETION_KEEP)));
        fx.play(fx.create(1), 1.0f, AGES_CINE_LOOP_REPEAT, 1);
        std::vector<ages_cine_record> r = run(fx, 7);
        CHECK(count_of(r, AGES_CINE_RECORD_FINISHED) == 0);
        r = run(fx, 1);
        CHECK(count_of(r, AGES_CINE_RECORD_FINISHED) == 1);
    });

    test::section("ping-pong crosses the event both ways", [] {
        test::Fixture fx;
        fx.load(1, fx.cook(held(400, 400, AGES_CINE_COMPLETION_KEEP)));
        fx.play(fx.create(1), 1.0f, AGES_CINE_LOOP_PINGPONG);
        CHECK(count_of(run(fx, 8), AGES_CINE_RECORD_EVENT) == 2);
    });

    test::section("reverse starts at the end", [] {
        test::Fixture fx;
        fx.load(1, fx.cook(held(400, 400, AGES_CINE_COMPLETION_KEEP)));
        const ages_cine_player p = fx.create(1);
        fx.play(p, -1.0f);
        fx.advance(kStep);
        CHECK(fx.player(p).time.tick == 299);
    });

    test::section("jumps are silent, scrubs fire only when asked", [] {
        test::Fixture fx;
        fx.load(1, fx.cook(held(1000, 1000, AGES_CINE_COMPLETION_RESTORE)));
        const ages_cine_player quiet = fx.create(1);
        fx.jump(quiet, 200);
        std::vector<ages_cine_record> r = fx.advance(0.0);
        CHECK(count_of(r, AGES_CINE_RECORD_CAPTURE) == 1);
        CHECK(count_of(r, AGES_CINE_RECORD_EVENT) == 0);
        const ages_cine_player loud = fx.create(1, AGES_CINE_FINISH_RESTORE, AGES_CINE_PLAYER_EVENTS_ON_SCRUB);
        fx.jump(loud, 100, AGES_CINE_SET_SCRUB);
        r = fx.advance(0.0);
        CHECK(count_of(r, AGES_CINE_RECORD_EVENT) == 1);
    });

    test::section("a short record buffer changes nothing", [] {
        test::Fixture fx;
        fx.load(1, fx.cook(held(1000, 1000, AGES_CINE_COMPLETION_RESTORE)));
        const ages_cine_player p = fx.create(1);
        fx.play(p);
        uint32_t need = 0;
        CHECK(fx.api->advance(fx.ctx, kStep, nullptr, 0, &need) == AGES_ERR_BUFFER_TOO_SMALL);
        CHECK(need > 0);
        CHECK(fx.player(p).time.tick == 0);
        CHECK(fx.advance(kStep).size() == need);
        CHECK(fx.player(p).time.tick == 100);
    });

    test::section("initial values are kept per active slot", [] {
        test::Fixture fx;
        fx.load(1, fx.cook(held(1000, 1000, AGES_CINE_COMPLETION_RESTORE)));
        const ages_cine_player p = fx.create(1);
        double v = 0.0;
        const uint32_t slot = uint32_t(fx.slot(1, "x"));
        CHECK(fx.api->player_get_initial(fx.ctx, p, slot, &v, 1) == AGES_ERR_NOT_FOUND);
        fx.play(p);
        fx.advance(kStep, 3.5);
        CHECK(fx.api->player_get_initial(fx.ctx, p, slot, &v, 1) == AGES_OK);
        CHECK_NEAR(v, 3.5, 0.0);
    });

    test::section("nested loop, events and spawning", [] {
        test::Fixture fx;
        test::load_sample(fx, 1, 2);
        const ages_cine_player p = fx.create(2);
        fx.play(p);
        std::vector<ages_cine_record> r = run(fx, 2);
        CHECK(count_of(r, AGES_CINE_RECORD_SPAWN) == 1);
        CHECK_NEAR(fx.value(p, "glow"), 4.0, 1e-9); // inner tick 200
        r = run(fx, 3);
        CHECK(count_of(r, AGES_CINE_RECORD_EVENT) >= 1);
        fx.jump(p, 600); // second inner pass, inner tick 200 again
        fx.advance(0.0);
        CHECK_NEAR(fx.value(p, "glow"), 4.0, 1e-9);
        fx.jump(p, 700);
        r = fx.advance(0.0);
        CHECK(count_of(r, AGES_CINE_RECORD_DESPAWN) == 1);
    });

    CHECK(test::g_live == 0);
    return test::done();
}
