// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ABL-A-6: 10,000 actors with 8 attributes, three duration effects of two
// modifiers each and one periodic effect. Budgets are checked in optimised,
// unsanitised builds only, on medians of repeats, with the load allowance of
// tests/perf_budget.hpp. Ability grants (track B) are not part of this load.
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "systems/ability/tests/arena_support.hpp"
#include "tests/perf_budget.hpp"

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || !defined(__OPTIMIZE__)
#define ABT_CHECK_BUDGETS 0
#else
#define ABT_CHECK_BUDGETS 1
#endif

using namespace abt;

namespace {

constexpr uint32_t kActors = 10000, kWorkers = 8, kWarmup = 90, kFrames = 300, kApplyRepeats = 7, kSaves = 7;

std::atomic<uint64_t> g_allocations{0}, g_allocated_bytes{0};

void* AGES_CALL counted_alloc(void* user, uint64_t size, uint64_t align, uint32_t tag)
{
    ++g_allocations;
    g_allocated_bytes += size;
    return test::mem_alloc(user, size, align, tag);
}

double now_ms()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

double tctl()
{
#if defined(__linux__)
    return ages_perf::cpu_temperature();
#else
    return 0.0;
#endif
}

// Persistent workers, so that the range timing does not include thread creation.
class Pool {
public:
    explicit Pool(Plugin& p) : plugin_(p)
    {
        for (uint32_t w = 0; w < kWorkers; ++w) threads_.emplace_back([this, w] { work(w); });
    }
    ~Pool()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            quit_ = true;
        }
        start_.notify_all();
        for (std::thread& t : threads_) t.join();
    }
    void run(uint32_t count)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        count_ = count;
        left_ = kWorkers;
        ++generation_;
        start_.notify_all();
        done_.wait(lock, [this] { return !left_; });
    }

private:
    void work(uint32_t w)
    {
        uint64_t seen = 0;
        std::unique_lock<std::mutex> lock(mutex_);
        for (;;) {
            start_.wait(lock, [&] { return quit_ || generation_ != seen; });
            if (quit_) return;
            seen = generation_;
            const uint32_t begin = uint32_t(uint64_t(count_) * w / kWorkers);
            const uint32_t end = uint32_t(uint64_t(count_) * (w + 1) / kWorkers);
            lock.unlock();
            CHECK(plugin_.api->frame_advance_range(plugin_.ctx, plugin_.world, begin, end, w) == AGES_OK);
            lock.lock();
            if (!--left_) done_.notify_one();
        }
    }
    Plugin& plugin_;
    std::vector<std::thread> threads_;
    std::mutex mutex_;
    std::condition_variable start_, done_;
    uint64_t generation_ = 0;
    uint32_t count_ = 0, left_ = 0;
    bool quit_ = false;
};

struct Timing {
    double median = 0, mean = 0, p99 = 0, max = 0;
};
Timing summarise(std::vector<double> ms)
{
    Timing t;
    for (double v : ms) t.mean += v / double(ms.size());
    t.median = ages_perf::median(ms);
    std::sort(ms.begin(), ms.end());
    t.p99 = ms[ms.size() * 99 / 100];
    t.max = ms.back();
    return t;
}

void effects_load()
{
    const double start_temperature = tctl();
    const ages_perf::LoadProbe probe;
    Arena a;
    a.create_world(0);
    std::vector<ages_ab_actor_desc> descs(kActors);
    for (ages_ab_actor_desc& d : descs) {
        d = {};
        d.schema = ARENA_ASSET_SCHEMA;
        d.level = 1.0f;
    }
    std::vector<ages_ab_actor> actors(kActors);
    CHECK(a.api->actors_create(a.ctx, a.world, descs.data(), kActors, actors.data()) == AGES_OK);
    a.host->world = a.world;

    std::vector<ages_ab_effect_spec> specs(kActors);
    std::vector<ages_ab_apply_result> results(kActors);
    const auto apply = [&](uint64_t def, uint32_t begin, uint32_t count) {
        for (uint32_t i = 0; i < count; ++i) specs[i] = a.spec(def, actors[begin + i], actors[begin + i]);
        const double t0 = now_ms();
        CHECK(a.api->effects_apply(a.ctx, a.world, specs.data(), count, results.data()) == AGES_OK);
        const double ms = now_ms() - t0;
        CHECK(results[count - 1].result == AGES_AB_APPLY_NEW);
        a.drain_arena();
        return ms;
    };
    const double apply_a = apply(ARENA_FX_PERF_A, 0, kActors);
    const double apply_b = apply(ARENA_FX_PERF_B, 0, kActors);
    const double apply_c = apply(ARENA_FX_PERF_C, 0, kActors);
    // The periodic effects start over 30 frames, so their executions are spread.
    for (uint32_t i = 0; i < 30; ++i) {
        apply(ARENA_FX_PERF_DOT, kActors * i / 30, kActors * (i + 1) / 30 - kActors * i / 30);
        a.step(ARENA_DT);
    }
    // The same again over memory the library has already touched, which is the
    // steady state of a game: dispel one effect from every actor and put it
    // back, several times.
    std::vector<ages_ab_effect_remove> removes(kActors);
    const auto remove_all = [&] {
        for (uint32_t i = 0; i < kActors; ++i) removes[i] = {results[i].effect, -1, 0};
        CHECK(a.api->effects_remove(a.ctx, a.world, removes.data(), kActors) == AGES_OK);
        a.drain_arena();
    };
    apply(ARENA_FX_PERF_B, 0, kActors);  // a second copy, to remove
    remove_all();
    std::vector<double> apply_warm(kApplyRepeats);
    for (double& ms : apply_warm) {
        ms = apply(ARENA_FX_PERF_B, 0, kActors);
        remove_all();
    }
    a.seen.clear();
    const auto frame = [&] {
        CHECK(a.api->frame_step(a.ctx, a.world, ARENA_DT) == AGES_OK);
        const ages_ab_event* events = nullptr;
        uint64_t n = 0;
        CHECK(a.api->events_get(a.ctx, a.world, &events, &n) == AGES_OK);
        CHECK(a.api->events_consume(a.ctx, a.world, n) == AGES_OK);
    };
    for (uint32_t f = 0; f < kWarmup; ++f) frame();

    // One thread.
    std::vector<double> step(kFrames);
    const uint64_t allocations = g_allocations.load(), bytes = g_allocated_bytes.load();
    for (uint32_t f = 0; f < kFrames; ++f) {
        const double t0 = now_ms();
        frame();
        step[f] = now_ms() - t0;
    }
    const uint64_t steady_allocations = g_allocations.load() - allocations;
    const uint64_t steady_bytes = g_allocated_bytes.load() - bytes;

    // Eight workers: the wall time of the range phase alone.
    std::vector<double> range(kFrames);
    {
        Pool pool(a);
        for (uint32_t f = 0; f < kFrames; ++f) {
            uint32_t count = 0;
            CHECK(a.api->frame_begin(a.ctx, a.world, ARENA_DT, &count) == AGES_OK);
            const double t0 = now_ms();
            pool.run(count);
            range[f] = now_ms() - t0;
            CHECK(a.api->frame_end(a.ctx, a.world) == AGES_OK);
            a.drain_arena();
        }
    }

    Bytes state;
    state.reserve(32u << 20);
    const ages_writer writer = {&state, test::write_bytes};
    std::vector<double> save(kSaves);
    for (double& ms : save) {
        state.clear();
        const double t0 = now_ms();
        CHECK(a.desc->state_save(a.ctx, &writer) == AGES_OK);
        ms = now_ms() - t0;
    }

    const ages_perf::Load load = probe.finish();
    const Timing s = summarise(step), r = summarise(range), w = summarise(save);
    const double apply_first = ages_perf::median({apply_a, apply_b, apply_c});
    const double apply_reused = ages_perf::median(apply_warm);
    printf("  frame_step, 1 thread : median %.3f ms, mean %.3f, p99 %.3f, max %.3f (budget 4)\n", s.median, s.mean,
           s.p99, s.max);
    printf("  RANGE, 8 workers     : median %.3f ms, mean %.3f, p99 %.3f, max %.3f (budget 1)\n", r.median, r.mean,
           r.p99, r.max);
    printf("  10k effects_apply    : %.3f / %.3f / %.3f ms first time, median %.3f ms of %u into reused memory "
           "(budget 3)\n",
           apply_a, apply_b, apply_c, apply_reused, kApplyRepeats);
    printf("  steady allocation    : %llu calls, %llu bytes in %u frames\n",
           static_cast<unsigned long long>(steady_allocations), static_cast<unsigned long long>(steady_bytes), kFrames);
    printf("  state save           : median %.3f ms of %u, %.2f MB (budgets 10 ms, 8 MB)\n", w.median, kSaves,
           double(state.size()) / 1e6);
    printf("  Tctl %.1f C before, %.1f C after%s\n", start_temperature, tctl(),
           ABT_CHECK_BUDGETS ? "" : "; budgets not checked in this build");
    CHECK(steady_bytes == 0);
    CHECK(state.size() <= 8u * 1000u * 1000u);
    if (!ABT_CHECK_BUDGETS) return;
    CHECK(ages_perf::judge("frame_step 1 thread", s.median, 4.0, load, kFrames));
    CHECK(ages_perf::judge("RANGE 8 workers", r.median, 1.0, load, kFrames));
    CHECK(ages_perf::judge("10k effects_apply, reused memory", apply_reused, 3.0, load, kApplyRepeats));
    CHECK(ages_perf::judge("state save", w.median, 10.0, load, kSaves));
    // The first applications also allocate and fault in about 5 MB of new
    // memory per 10k effects (pool blocks, effect data, mod lists), which the
    // host allocator and the kernel pay for: reported, not judged (DESIGN
    // section 14).
    if (apply_first > 3.0)
        printf("  WARNING: 10k effects_apply into fresh memory, median %.3f ms of 3, over the 3 ms target\n",
               apply_first);
}

}  // namespace

int main()
{
    ages_host_api* host = const_cast<ages_host_api*>(test::host());
    host->mem_alloc = counted_alloc;
    test::section("ABL-A-6 10k actors perf", effects_load);
    return test::g_failures ? 1 : 0;
}
