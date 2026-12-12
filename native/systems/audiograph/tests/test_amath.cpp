// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// amath against long double libm references: worst error in ulp of the float result.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "src/amath.hpp"
#include "tests/test_support.hpp"

using namespace ages::ag;

namespace {

float from_bits(uint32_t b)
{
    float f;
    memcpy(&f, &b, 4);
    return f;
}

double ulp_error(float got, long double want)
{
    const float w = (float)want;
    if (w != w) return got != got ? 0.0 : 1e9;
    if (isinf(w) || w == 0.0f) return got == w ? 0.0 : fabs((double)got - (double)w) / 1.4e-45;
    const float a = fabsf(w);
    const double ulp = a < 1.17549435e-38f ? 1.401298e-45 : (double)(nextafterf(a, INFINITY) - a);
    return (double)fabsl((long double)got - want) / ulp;
}

struct Rand {
    uint64_t s = 0x243F6A8885A308D3ull;
    uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return (uint32_t)(s >> 16);
    }
    float uniform(float lo, float hi) { return lo + (hi - lo) * ((float)(next() >> 8) / 16777216.0f); }
};

void check(const char* name, float (*mine)(float), long double (*ref)(long double), float lo, float hi, double limit)
{
    double worst = 0.0;
    float at = 0.0f;
    const auto one = [&](float x) {
        const double e = ulp_error(mine(x), ref((long double)x));
        if (e > worst) worst = e, at = x;
    };
    Rand r;
    for (int i = 0; i < 400000; ++i) {
        one(r.uniform(lo, hi));
        const float any = from_bits(r.next()); // every exponent, both signs
        if (any >= lo && any <= hi) one(any);
    }
    printf("amath %-6s worst %.3f ulp at %.9g\n", name, worst, (double)at);
    CHECK(worst <= limit);
}

} // namespace

int main()
{
    const float big = 3.4e38f;
    // pow with exponent 1 takes a short way out.
    const float exact[] = {0.0f, -0.0f, 1.0e-38f, 0.1f, 0.5f, 0.999999f, 2.0f, -3.5f, big};
    for (const float x : exact) {
        const float r = amath::pow(x, 1.0f);
        CHECK(memcmp(&r, &x, sizeof r) == 0);
    }
    check("exp", amath::exp, expl, -110.0f, 100.0f, 1.0);
    check("exp2", amath::exp2, exp2l, -160.0f, 140.0f, 1.0);
    check("log", amath::log, logl, 0.0f, big, 1.0);
    check("log2", amath::log2, log2l, 0.0f, big, 1.0);
    check("log10", amath::log10, log10l, 0.0f, big, 1.0);
    check("tanh", amath::tanh, tanhl, -30.0f, 30.0f, 1.0);
    check("tan", amath::tan, tanl, -1048576.0f, 1048576.0f, 1.0);
    check("atan", amath::atan, atanl, -1.0e9f, 1.0e9f, 1.0);
    check("atan0", amath::atan, atanl, -4.0f, 4.0f, 1.0);
    check("tan0", amath::tan, tanl, -1.6f, 1.6f, 1.0);

    Rand r;
    double worst = 0.0;
    for (int i = 0; i < 1000000; ++i) {
        const float x = i % 2 ? r.uniform(0.0f, 4.0f) : r.uniform(0.0f, 100000.0f);
        const float y = r.uniform(-12.0f, 12.0f);
        const long double want = powl(x, y);
        if (want > 3e38L) continue;
        const double e = ulp_error(amath::pow(x, y), want);
        if (e > worst) worst = e;
    }
    printf("amath pow    worst %.3f ulp\n", worst);
    CHECK(worst <= 1.0);

    // Special cases follow C.
    const float inf = INFINITY, nan = NAN;
    const float special[] = {0.0f, -0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 2.0f, -2.0f, 3.0f, -3.0f, inf, -inf, nan};
    for (float x : special)
        for (float y : special) {
            const float got = amath::pow(x, y), want = powf(x, y);
            CHECK((got != got && want != want) || (got == want && signbit(got) == signbit(want)));
        }
    CHECK(amath::exp(inf) == inf && amath::exp(-inf) == 0.0f && amath::exp(nan) != amath::exp(nan));
    CHECK(amath::log(0.0f) == -inf && amath::log(-1.0f) != amath::log(-1.0f) && amath::log(inf) == inf);
    CHECK(amath::tanh(inf) == 1.0f && amath::tanh(-inf) == -1.0f);
    CHECK(amath::tan(inf) != amath::tan(inf));
    CHECK(amath::atan(inf) == 1.57079632f && amath::atan(-inf) == -1.57079632f);
    return 0;
}
