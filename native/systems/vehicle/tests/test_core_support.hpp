// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Checks for the vehicle core tests. Expected values are worked out in each
// test from the formulas, with the inputs listed, not by calling the port.
#ifndef AGES_VEHICLE_TEST_CORE_SUPPORT_HPP
#define AGES_VEHICLE_TEST_CORE_SUPPORT_HPP

#include <cmath>
#include <initializer_list>
#include <cstdio>

namespace coretest {

inline int g_failures = 0;

inline void fail(const char* file, int line, const char* what, double got, double want)
{
    if (g_failures < 40) std::printf("  %s:%d: failed: %s (got %.9g, want %.9g)\n", file, line, what, got, want);
    ++g_failures;
}

template <class F>
void section(const char* name, F&& body)
{
    const int before = g_failures;
    body();
    std::printf("%s %s\n", g_failures == before ? "AGES-PASS" : "AGES-FAIL", name);
    std::fflush(stdout);
}

inline int result() { return g_failures == 0 ? 0 : 1; }

} // namespace coretest

#define CHECK(c)                                                           \
    do {                                                                   \
        if (!(c)) coretest::fail(__FILE__, __LINE__, #c, 0.0, 1.0);        \
    } while (0)

// |got - want| <= tol
#define CHECK_NEAR(got, want, tol)                                                          \
    do {                                                                                    \
        const double g_ = static_cast<double>(got), w_ = static_cast<double>(want);          \
        if (!(std::fabs(g_ - w_) <= static_cast<double>(tol)))                              \
            coretest::fail(__FILE__, __LINE__, #got " ~ " #want, g_, w_);                   \
    } while (0)

// relative tolerance, with an absolute floor of `tol` near zero
#define CHECK_REL(got, want, tol)                                                           \
    do {                                                                                    \
        const double g_ = static_cast<double>(got), w_ = static_cast<double>(want);          \
        if (!(std::fabs(g_ - w_) <= static_cast<double>(tol) * (1.0 + std::fabs(w_))))      \
            coretest::fail(__FILE__, __LINE__, #got " ~ " #want, g_, w_);                   \
    } while (0)

#endif
