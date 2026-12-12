// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// effects_arena: one range and eight threads give byte-identical events and
// state, and a save and load in the middle of a run changes nothing.
#include <thread>

#include "systems/ability/tests/arena_support.hpp"

using namespace abt;

namespace {

constexpr uint32_t kActors = 10000, kFrames = 240, kWorkers = 8;

struct Result {
    uint64_t trace;
    Bytes state;
};

// workers 0 = frame_step; 1 = begin, one range, end; else that many threads.
Result run(uint32_t workers)
{
    Arena a;
    a.setup(kActors);
    for (uint32_t f = 0; f < kFrames; ++f) {
        if (!workers) {
            a.frame();
            continue;
        }
        a.script();
        uint32_t count = 0;
        CHECK(a.api->frame_begin(a.ctx, a.world, ARENA_DT, &count) == AGES_OK);
        if (workers == 1) {
            CHECK(a.api->frame_advance_range(a.ctx, a.world, 0, count, 0) == AGES_OK);
        } else {
            std::vector<std::thread> threads;
            for (uint32_t w = 0; w < workers; ++w)
                threads.emplace_back([&, w] {
                    const uint32_t begin = uint32_t(uint64_t(count) * w / workers);
                    const uint32_t end = uint32_t(uint64_t(count) * (w + 1) / workers);
                    CHECK(a.api->frame_advance_range(a.ctx, a.world, begin, end, w) == AGES_OK);
                });
            for (std::thread& t : threads) t.join();
        }
        CHECK(a.api->frame_end(a.ctx, a.world) == AGES_OK);
        a.drain_arena();
    }
    // The scenario reaches the behaviour it is meant to cover.
    for (int kind : {AGES_AB_EV_ATTRIBUTE_CHANGED, AGES_AB_EV_TAG_CHANGED, AGES_AB_EV_EFFECT_APPLIED,
                     AGES_AB_EV_EFFECT_REMOVED, AGES_AB_EV_EFFECT_STACK_CHANGED, AGES_AB_EV_EFFECT_INHIBITION,
                     AGES_AB_EV_EFFECT_EXECUTED, AGES_AB_EV_CUE}) {
        CHECK(a.kinds[kind] > 0);
        if (!a.kinds[kind]) printf("  no events of kind %d\n", kind);
    }
    return {a.trace, a.save()};
}

void ranges()
{
    const Result step = run(0), one = run(1), eight = run(kWorkers);
    CHECK(one.trace == step.trace && eight.trace == step.trace);
    CHECK(one.state == step.state && eight.state == step.state);
    printf("  %u actors, %u frames: state %zu bytes, trace %016llx\n", kActors, kFrames, step.state.size(),
           static_cast<unsigned long long>(step.trace));
}

void save_and_load()
{
    constexpr uint32_t kHalf = 1000;
    Arena straight;
    straight.setup(ARENA_ACTORS);
    for (uint32_t f = 0; f < 2 * kHalf; ++f) straight.frame();

    Arena first;
    first.setup(ARENA_ACTORS);
    for (uint32_t f = 0; f < kHalf; ++f) first.frame();
    const Bytes saved = first.save();

    Arena second;  // a fresh context with the same assets
    CHECK(second.desc->state_load(second.ctx, saved.data(), saved.size()) == AGES_OK);
    CHECK(second.save() == saved);
    *second.host = *first.host;
    second.world = first.world;
    second.trace = first.trace;
    for (uint32_t f = 0; f < kHalf; ++f) second.frame();
    CHECK(second.trace == straight.trace);
    CHECK(second.save() == straight.save());
}

}  // namespace

int main()
{
    test::section("ABL-A-3 10k actors: one range and 8 threads byte-identical", ranges);
    test::section("ABL-A-4 2000 frames == 1000 + save + load + 1000", save_and_load);
    test::section("determinism: no leaks", [] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
