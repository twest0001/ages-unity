// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ABL-A-5: seeded mutations of saved state, with the checksum repaired so that
// they reach the loader. Whatever loads must still run.
#include "systems/ability/tests/fuzz_support.hpp"

using namespace abt;

namespace {

constexpr uint32_t kMutations = 100000;

void state_blobs()
{
    Arena source;
    source.setup(6);  // small, so that 100k loads stay quick under the sanitizers
    for (int f = 0; f < 40; ++f) source.frame();
    const Bytes seed = source.save();

    Arena target;
    ages::Rng rng(99);
    int loaded = 0;
    for (uint32_t n = 0; n < kMutations; ++n) {
        const bool header_too = n % 16 == 0;
        Bytes mutant = mutate(seed, rng, header_too ? 0 : sizeof(ages_state_header), header_too || n % 8 == 1);
        if (n % 32) {
            mutant.resize(mutant.size() & ~size_t(7));
            test::reseal(mutant);
        }
        const Bytes exact(mutant.begin(), mutant.end());
        const ages_result r = target.desc->state_load(target.ctx, exact.data(), exact.size());
        CHECK(r == AGES_OK || refusal(r));
        if (r != AGES_OK && !refusal(r)) printf("  state_load returned %d at mutation %u\n", r, n);
        if (r == AGES_OK) {
            ++loaded;
            // The saved world handle may be gone; calls must then just fail.
            target.api->frame_step(target.ctx, source.world, 0.5f);
            target.api->frame_step(target.ctx, source.world, 3.0f);
            const ages_ab_event* e = nullptr;
            uint64_t count = 0;
            if (target.api->events_get(target.ctx, source.world, &e, &count) == AGES_OK)
                target.api->events_consume(target.ctx, source.world, count);
            test::save_state(target.desc, target.ctx);
        }
        if (test::g_failures) {
            printf("  stopped at mutation %u\n", n);
            return;
        }
    }
    printf("  %u mutants of a %zu byte state, %d loaded\n", kMutations, seed.size(), loaded);
    // The untouched blob still loads after all that.
    CHECK(target.desc->state_load(target.ctx, seed.data(), seed.size()) == AGES_OK);
    CHECK(target.save() == seed);
}

}  // namespace

int main()
{
    test::g_quiet = true;
    test::section("ABL-A-5 fuzz state blobs", state_blobs);
    test::section("fuzz state: no leaks", [] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
