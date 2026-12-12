// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// tests/perf_budget.hpp: wall-clock budgets for tests that run on a shared,
// sometimes busy machine (parallel ctest, other builds, a hot CPU).
//
//   ages_perf::LoadProbe probe;              // before the timed work
//   ... time several repeats, keep the samples ...
//   const ages_perf::Load load = probe.finish();
//   CHECK(ages_perf::judge("10k effects_apply", ages_perf::median(samples), 3.0, load, n));
//
// judge() compares the median of repeats against the budget:
//   - at or under the budget: pass;
//   - under budget * load factor (1 + load level, at most 2): pass, noted as
//     inside the load allowance;
//   - over that while the machine is busy (load level >= 0.5, Tctl >= 90 C or
//     AGES_PERF_BUSY=1): a WARNING line, not a failure;
//   - otherwise: a failure.
// The load level is the larger of the CPU share other processes used during the
// probe and the one-minute load average per CPU. AGES_PERF_STRICT=1 turns the
// allowance and the warning off, for runs on a quiet machine.
#ifndef AGES_TESTS_PERF_BUDGET_HPP
#define AGES_TESTS_PERF_BUDGET_HPP

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <vector>

#if defined(__linux__)
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace ages_perf {

// Kept out of line: inlined copies of the sample vector trip a false
// -Wfree-nonheap-object in GCC 15.
#if defined(__GNUC__)
#define AGES_PERF_NOINLINE __attribute__((noinline))
#else
#define AGES_PERF_NOINLINE
#endif

// Median of the samples (mean of the middle two for an even count); 0 if none.
AGES_PERF_NOINLINE inline double median(std::vector<double> v)
{
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    const size_t n = v.size();
    return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

// The q-quantile (0..1) of the samples, nearest rank below; 0 if none.
AGES_PERF_NOINLINE inline double quantile(std::vector<double> v, double q)
{
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[size_t(double(v.size() - 1) * q)];
}

struct Load {
    double others = 0.0;    // CPU share of all cores used by other processes during the probe, 0..1
    double average = 0.0;   // one-minute load average per CPU
    double tctl = 0.0;      // CPU temperature in C, 0 if unknown
    double level = 0.0;     // max(others, average)
    bool forced_busy = false;
    bool strict = false;

    bool busy() const { return !strict && (forced_busy || level >= 0.5 || tctl >= 90.0); }
    double factor() const { return strict ? 1.0 : 1.0 + std::min(level, 1.0); }
};

inline bool env_set(const char* name)
{
    const char* v = getenv(name);
    return v && *v && strcmp(v, "0") != 0;
}

#if defined(__linux__)
// Sum of all CPU time and of idle time in /proc/stat, in clock ticks.
inline bool read_cpu_ticks(double* total, double* idle)
{
    FILE* f = fopen("/proc/stat", "r");
    if (!f) return false;
    unsigned long long v[10] = {};
    const int got = fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3],
                           &v[4], &v[5], &v[6], &v[7], &v[8], &v[9]);
    fclose(f);
    if (got < 4) return false;
    *total = 0.0;
    for (int i = 0; i < 8; ++i) *total += double(v[i]);  // guest time is already in user
    *idle = double(v[3]) + double(v[4]);                  // idle + iowait
    return true;
}

inline double own_cpu_seconds()
{
    struct rusage u;
    if (getrusage(RUSAGE_SELF, &u) != 0) return 0.0;
    return double(u.ru_utime.tv_sec + u.ru_stime.tv_sec) + double(u.ru_utime.tv_usec + u.ru_stime.tv_usec) * 1e-6;
}

inline double cpu_temperature()
{
    for (int i = 0; i < 32; ++i) {
        char path[64], name[32] = {};
        snprintf(path, sizeof path, "/sys/class/hwmon/hwmon%d/name", i);
        FILE* f = fopen(path, "r");
        if (!f) continue;
        const bool cpu = fscanf(f, "%31s", name) == 1 && (!strcmp(name, "k10temp") || !strcmp(name, "coretemp"));
        fclose(f);
        if (!cpu) continue;
        snprintf(path, sizeof path, "/sys/class/hwmon/hwmon%d/temp1_input", i);
        long milli = 0;
        f = fopen(path, "r");
        if (f && fscanf(f, "%ld", &milli) != 1) milli = 0;
        if (f) fclose(f);
        return double(milli) / 1000.0;
    }
    return 0.0;
}

inline double load_average_per_cpu()
{
    double avg = 0.0;
    FILE* f = fopen("/proc/loadavg", "r");
    if (!f) return 0.0;
    if (fscanf(f, "%lf", &avg) != 1) avg = 0.0;
    fclose(f);
    const long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    return cpus > 0 ? avg / double(cpus) : 0.0;
}
#endif

// Measures what the rest of the machine does between construction (or start())
// and finish().
class LoadProbe {
public:
    LoadProbe() { start(); }
    void start()
    {
#if defined(__linux__)
        ok_ = read_cpu_ticks(&total_, &idle_);
        own_ = own_cpu_seconds();
#endif
    }
    Load finish() const
    {
        Load l;
        l.forced_busy = env_set("AGES_PERF_BUSY");
        l.strict = env_set("AGES_PERF_STRICT");
#if defined(__linux__)
        double total = 0.0, idle = 0.0;
        const long hz = sysconf(_SC_CLK_TCK);
        if (ok_ && hz > 0 && read_cpu_ticks(&total, &idle) && total > total_) {
            const double busy = (total - total_) - (idle - idle_);
            const double own = (own_cpu_seconds() - own_) * double(hz);
            l.others = std::max(0.0, std::min(1.0, (busy - own) / (total - total_)));
        }
        l.average = load_average_per_cpu();
        l.tctl = cpu_temperature();
#endif
        l.level = std::max(l.others, l.average);
        return l;
    }

private:
    bool ok_ = false;
    double total_ = 0.0, idle_ = 0.0, own_ = 0.0;
};

enum class Verdict { pass, pass_under_load, warn, fail };

inline const char* label(Verdict v)
{
    switch (v) {
    case Verdict::pass: return "PASS";
    case Verdict::pass_under_load: return "PASS (inside the load allowance)";
    case Verdict::warn: return "WARNING (over the allowance on a busy machine)";
    default: return "FAIL";
    }
}

// Judges `got` (the median of `samples` repeats) against `budget` and prints one
// line (starting "WARNING:" for a warning, which scripts/test_native.sh lists).
inline Verdict judge_verdict(const char* name, double got, double budget, const Load& load, uint32_t samples,
                             const char* unit = "ms")
{
    const double allowance = budget * load.factor();
    Verdict v = Verdict::pass;
    if (got > budget) v = got <= allowance ? Verdict::pass_under_load : (load.busy() ? Verdict::warn : Verdict::fail);
    char temp[32] = "";
    if (load.tctl > 0.0) snprintf(temp, sizeof temp, ", Tctl %.0f C", load.tctl);
    printf("  %stiming %s: %.4g %s (median of %u; budget %.4g, allowance %.4g at load %.2f [others %.2f, "
           "average %.2f]%s%s) %s\n",
           v == Verdict::warn ? "WARNING: " : "", name, got, unit, samples, budget, allowance, load.level, load.others,
           load.average, temp, load.strict ? ", strict" : "", label(v));
    return v;
}

// judge_verdict(), true unless it is a failure.
inline bool judge(const char* name, double got, double budget, const Load& load, uint32_t samples,
                  const char* unit = "ms")
{
    return judge_verdict(name, got, budget, load, samples, unit) != Verdict::fail;
}

}  // namespace ages_perf

#endif
