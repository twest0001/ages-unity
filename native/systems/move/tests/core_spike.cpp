// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The query-round measurement behind docs/systems/move/spike1.md: host batches
// per tick on the toy playground, per scenario and speculation policy. Run it
// with `ctest -R ages_move_core_spike -V` to print the table.
#include <stdio.h>

#include "core_common.hpp"

using namespace rig;

namespace {

struct Scenario {
    const char* name;
    double right, up, forward;
    float walk;      // input along the host's forward axis
    int jump_every;  // ticks, 0 = never
};

constexpr Scenario kScenarios[] = {
    {"flat", -15, 0, 2, 1, 0},     {"flat, jumping", -15, 0, 2, 1, 40}, {"ramp 30", -12, 0, 2, 1, 0},
    {"ramp 44", -9, 0, 2, 1, 0},   {"ramp 50", -6, 0, 2, 1, 0},         {"stairs 20 cm", -3, 0, 2, 1, 0},
    {"stairs 35 cm", 0, 0, 2, 1, 0}, {"stairs 45 cm", 3, 0, 2, 1, 0},   {"ledge", 6, 1, 5, 1, 0},
    {"corner", 9, 0, 3, 1, 0},     {"platform", 12, 0, 6, 0, 0},
};
constexpr int kTicks = 150;
constexpr uint32_t kTightBudget = 8;

struct Policy {
    const char* name;
    int32_t speculation;
    bool provider;
};
constexpr Policy kPolicies[] = {
    {"CLEAR", AGES_MOVE_SPECULATE_CLEAR, false},
    {"PREVIOUS_TICK", AGES_MOVE_SPECULATE_PREVIOUS_TICK, false},
    {"provider", AGES_MOVE_SPECULATE_PREVIOUS_TICK, true},
};

// Where the first character ended up, "forward, up" in metres: shows whether it
// got over its obstacle, without which the batch counts mean little.
void end_of(Rig& r, char* out, size_t size)
{
    const ages_space* sp = test::host()->space;
    const ages_vec3 p = r.states()[0].position;
    const float m = sp->meters_per_unit;
    snprintf(out, size, "%.1f, %.2f", double((p.x * sp->forward.x + p.y * sp->forward.y + p.z * sp->forward.z) * m),
             double((p.x * sp->up.x + p.y * sp->up.y + p.z * sp->up.z) * m));
}

// `needed` ran with the most rounds a world allows, so its batches are what the
// ticks need; `tight` ran with a budget of 8.
void report(const char* scenario, const Policy& policy, const Stats& needed, const Stats& tight, const char* end)
{
    std::vector<uint32_t> b = needed.batches;
    std::sort(b.begin(), b.end());
    double sum = 0;
    uint32_t over = 0;
    for (uint32_t n : b) {
        sum += n;
        if (n > kTightBudget) ++over;
    }
    printf("| %s | %s | %.2f | %u | %u | %u | %u | %.1f | %s |\n", scenario, policy.name, sum / double(b.size()),
           b[(b.size() * 95 + 99) / 100 - 1], b.back(), over, tight.budget,
           double(needed.queries) / double(b.size()), end);
    if (policy.provider) CHECK(b.back() == 0);
}

void drive(Rig& r, const Scenario& sc, int t)
{
    for (const ages_move_character c : r.characters) {
        ages_move_input_write w = {};
        w.character = c;
        w.tick = AGES_MOVE_NO_TICK;
        w.input.move_input_type = AGES_MOVE_INPUT_DIRECTIONAL;
        const ages_vec3 f = test::host()->space->forward;
        w.input.move_input = ages_vec3{f.x * sc.walk, f.y * sc.walk, f.z * sc.walk};
        if (sc.jump_every && t % sc.jump_every == sc.jump_every / 2)
            w.input.flags = AGES_MOVE_INPUT_JUMP_PRESSED | AGES_MOVE_INPUT_JUMP_JUST_PRESSED;
        CHECK(api()->inputs_write(r.ctx, &w, 1) == AGES_OK);
    }
}

}  // namespace

int main()
{
    test::section("ages_move_core_spike", [] {
        printf("| scenario | policy | batches mean | p95 | max | ticks needing > 8 | budget events at 8 "
               "| queries/tick | ends at (fwd, up m) |\n");
        printf("|---|---|---|---|---|---|---|---|---|\n");
        for (const Scenario& sc : kScenarios) {
            for (const Policy& p : kPolicies) {
                Stats stats[2];
                char end[32] = "";
                for (int i = 0; i < 2; ++i) {
                    Options o;
                    o.speculation = p.speculation;
                    o.provider = p.provider;
                    o.rounds = i ? kTightBudget : AGES_MOVE_MAX_QUERY_ROUNDS;
                    Rig r(o);
                    r.make_world();
                    r.add(sc.right, sc.up, sc.forward);
                    for (int t = 0; t < kTicks; ++t) {
                        r.move_platform(t);
                        drive(r, sc, t);
                        r.run_tick();
                    }
                    if (!i) end_of(r, end, sizeof(end));
                    stats[i] = r.stats;
                }
                report(sc.name, p, stats[0], stats[1], end);
            }
        }
        // Everything at once: a world's batch count is its slowest character's.
        for (const Policy& p : kPolicies) {
            Stats stats[2];
            for (int i = 0; i < 2; ++i) {
                Options o;
                o.speculation = p.speculation;
                o.provider = p.provider;
                o.rounds = i ? kTightBudget : AGES_MOVE_MAX_QUERY_ROUNDS;
                Rig r(o);
                r.make_world();
                r.populate();
                for (int t = 0; t < 600; ++t) r.step();
                stats[i] = r.stats;
            }
            report("12 characters", p, stats[0], stats[1], "-");
        }
    });
    return test::g_failures ? 1 : 0;
}
