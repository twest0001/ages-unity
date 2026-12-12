// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// 10k actors with two abilities each; one batch of 1000 activations per frame,
// each committing cost and cooldown and ending at once. One thread.
#include <algorithm>
#include <chrono>

#include "abl_rig.hpp"
#include "tests/perf_budget.hpp"

using namespace abl;

namespace {

constexpr uint64_t kCost = 10, kCooldownA = 11, kCooldownB = 12, kBoltA = 100, kBoltB = 101;
constexpr uint32_t kActors = 10000, kPerFrame = 1000, kFrames = 200;

double now_ms()
{
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

// The limit only binds in optimised builds without sanitizers.
bool timing_enforced()
{
#if !defined(__OPTIMIZE__) || defined(__SANITIZE_ADDRESS__)
    return false;
#else
    return true;
#endif
}

void consume(Rig& rig)
{
    const ages_ab_event* e = nullptr;
    uint64_t n = 0;
    CHECK(rig.api->events_get(rig.ctx, rig.world, &e, &n) == AGES_OK);
    CHECK(rig.api->events_consume(rig.ctx, rig.world, n) == AGES_OK);
}

void test_activation_batch()
{
    Rig rig({"Cooldown.A", "Cooldown.B"});
    rig.reg(schema(kSchema, {attr(name_id("Mana"), 1000)}));
    rig.reg(Effect(kCost).add(name_id("Mana"), -1).build());
    rig.reg(Effect(kCooldownA).lasts(0.1f).grant_tag(tag("Cooldown.A")).build());
    rig.reg(Effect(kCooldownB).lasts(0.1f).grant_tag(tag("Cooldown.B")).build());
    rig.reg(Ability(kBoltA).cost(kCost).cooldown(kCooldownA).flags(AGES_AB_ABL_AUTO_COMMIT).auto_end(0).build());
    rig.reg(Ability(kBoltB).cost(kCost).cooldown(kCooldownB).flags(AGES_AB_ABL_AUTO_COMMIT).auto_end(0).build());
    rig.link();

    std::vector<ages_ab_grant> grants;
    grants.reserve(kActors * 2);
    for (uint32_t i = 0; i < kActors; ++i) {
        const ages_ab_actor a = rig.actor();
        grants.push_back(rig.grant(a, kBoltA));
        grants.push_back(rig.grant(a, kBoltB));
    }
    consume(rig);

    const ages_perf::LoadProbe probe;
    std::vector<ages_ab_activate_req> reqs(kPerFrame);
    std::vector<ages_ab_activate_result> results(kPerFrame);
    std::vector<double> times;
    uint64_t succeeded = 0;
    for (uint32_t f = 0; f < kFrames; ++f) {
        for (uint32_t i = 0; i < kPerFrame; ++i) {
            const uint32_t n = f * kPerFrame + i;
            memset(&reqs[i], 0, sizeof reqs[i]);
            reqs[i].mode = AGES_AB_ACTIVATE_BY_GRANT;
            reqs[i].grant = grants[(n % kActors) * 2 + (n / kActors) % 2];
        }
        const double start = now_ms();
        CHECK(rig.api->abilities_try_activate(rig.ctx, rig.world, reqs.data(), kPerFrame, results.data()) == AGES_OK);
        times.push_back(now_ms() - start);
        for (const ages_ab_activate_result& r : results) succeeded += r.result == AGES_AB_ACT_OK;
        rig.step(1.0f / 60.0f);
        consume(rig);
    }
    const ages_perf::Load load = probe.finish();
    CHECK(succeeded == uint64_t(kFrames) * kPerFrame);
    const double median = ages_perf::median(times), p95 = ages_perf::quantile(times, 0.95);
    const double worst = ages_perf::quantile(times, 1.0);
    printf("  %u activations/frame, %u actors: median %.3f ms, p95 %.3f ms, max %.3f ms\n", kPerFrame, kActors, median,
           p95, worst);
    if (!timing_enforced()) return;
    // The median of the frames is the budget, with the load allowance of
    // tests/perf_budget.hpp. The tail moves with the load of a shared machine
    // (p95 1.7-2.6 ms at load 15): a warning.
    CHECK(ages_perf::judge("abilities_try_activate, 1000 per frame", median, 2.0, load, kFrames));
    if (p95 > 2.0) printf("  WARNING: abilities_try_activate p95 %.3f ms is over the 2 ms target\n", p95);
}

}  // namespace

int main()
{
    section("ABL-B-5 activation batch", test_activation_batch);
    return g_failures ? 1 : 0;
}
