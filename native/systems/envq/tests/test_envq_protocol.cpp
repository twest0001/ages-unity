// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Protocol equivalence: how the host paces the round loop must not change what
// a query reports. Each case runs four queries side by side (a) all at once,
// (b) with one request per round, (c) with an item budget of one, (d) with every
// second round left unanswered and (e) with the slots split over three jobs run
// last first. Results and debug data must be byte-identical.
#include <stdio.h>

#include "envq_test_common.hpp"

namespace {

constexpr uint32_t kQueries = 4;

struct Named {
    const char* name;
    envqt::Variant v;
};

const Named kVariants[] = {
    {"one request per round", {1, 0, 1, 0}},
    {"item budget 1", {256, 1, 1, 0}},
    {"dropped rounds", {256, 0, 1, 1}},
    {"three jobs reversed", {256, 0, 3, 0}},
};

bool run(const envqt::Case& c, int mode, const envqt::Variant& v, std::vector<envqt::Outcome>* out)
{
    envqt::Fixture fx(envqt::space_ref());
    if (!fx.ready() || fx.populate() < 0) {
        CHECK(false);
        return false;
    }
    return envqt::run_case(fx, c.build, mode, kQueries, v, out);
}

void compare(const envqt::Case& c, int mode)
{
    std::vector<envqt::Outcome> ref, got;
    const envqt::Variant all_at_once = {256, 0, 1, 0};
    if (!run(c, mode, all_at_once, &ref)) return;
    for (const Named& n : kVariants) {
        if (!run(c, mode, n.v, &got)) return;
        for (uint32_t q = 0; q < kQueries; ++q) {
            const bool same = ref[q].status == got[q].status && ref[q].results_rc == got[q].results_rc
                              && ref[q].debug_rc == got[q].debug_rc && envqt::same_bytes(ref[q].items, got[q].items)
                              && envqt::same_bytes(ref[q].debug, got[q].debug)
                              && envqt::same_bytes(ref[q].values, got[q].values);
            if (!same) printf("  %s differs with %s (query %u)\n", c.name, n.name, q);
            CHECK(same);
        }
    }
}

} // namespace

int main()
{
    char label[96];
    for (uint32_t i = 0; i < envqt::kCaseCount; ++i) {
        const envqt::Case& c = envqt::kCases[i];
        snprintf(label, sizeof label, "envq protocol %s", c.name);
        test::section(label, [&] { compare(c, AGES_ENVQ_RUN_ALL_MATCHING); });
    }
    test::section("envq protocol random best", [&] { compare(envqt::kCases[0], AGES_ENVQ_RUN_RANDOM_BEST_25PCT); });
    test::section("envq protocol no leaks", [&] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
