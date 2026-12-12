// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// cloth's deterministic transcendentals stay within 2 ulp of libm.
#include <initializer_list>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cmath.hpp"
#include "tests/test_support.hpp"

using namespace ages::cloth;

static int64_t ordered(float f)
{
    int32_t i;
    memcpy(&i, &f, sizeof i);
    return i < 0 ? -int64_t(i & 0x7fffffff) : int64_t(i);
}
static int64_t worst = 0;
static void near(float got, double want)
{
    const int64_t d = ordered(got) - ordered(float(want));
    const int64_t a = d < 0 ? -d : d;
    if (a > worst) worst = a;
    CHECK(a <= 2);
}

int main()
{
    for (int i = -100000; i <= 100000; ++i) {
        const float u = float(i) / 100000.f;
        near(acosf_d(u), acos(double(u)));
        near(asinf_d(u), asin(double(u)));
        const float e = u * 80.f;
        near(expf_d(e), exp(double(e)));
    }
    for (int i = 1; i <= 200000; ++i) {
        const float x = float(i) * 0.005f;
        near(logf_d(x), log(double(x)));
        for (float y : {-3.5f, -1.f, 0.5f, 2.f, 3.f}) near(powf_d(x, y), pow(double(x), double(y)));
    }
    printf("worst error %lld ulp\n", static_cast<long long>(worst));
    printf("AGES-PASS ages_cloth_core_cmath\n");
    return 0;
}
