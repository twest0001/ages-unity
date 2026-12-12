// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Curve tables. The expected values are computed by hand from the cubic Hermite
// formula that unweighted AnimationCurve keys use (m = tangent * segment
// length); they were not sampled from a running engine.
#include "src/runtime.hpp"
#include "systems/ability/tests/ab_support.hpp"

using namespace abt;

namespace {

float eval(const std::vector<ages_ab_curve_key>& keys, float x)
{
    return ages::ab::curve_eval_keys(keys.data(), uint32_t(keys.size()), x);
}

void shapes()
{
    const float inf = __builtin_inff();
    CHECK(eval({}, 1.0f) == 0.0f);
    CHECK(eval({{1.0f, 7.0f, 3.0f, 3.0f}}, -5.0f) == 7.0f);
    CHECK(eval({{1.0f, 7.0f, 3.0f, 3.0f}}, 5.0f) == 7.0f);

    const std::vector<ages_ab_curve_key> linear = {{0, 0, 1, 1}, {1, 1, 1, 1}};
    CHECK(near(eval(linear, 0.25f), 0.25f, 1e-6f));
    CHECK(near(eval(linear, 0.75f), 0.75f, 1e-6f));

    const std::vector<ages_ab_curve_key> ease = {{0, 0, 0, 0}, {1, 1, 0, 0}};
    CHECK(near(eval(ease, 0.25f), 0.15625f, 1e-6f));
    CHECK(near(eval(ease, 0.5f), 0.5f, 1e-6f));
    CHECK(near(eval(ease, 0.75f), 0.84375f, 1e-6f));

    // Tangents are slopes: a 2-long segment of slope 2 stays a line.
    const std::vector<ages_ab_curve_key> slope = {{0, 0, 2, 2}, {2, 4, 2, 2}};
    CHECK(near(eval(slope, 0.5f), 1.0f, 1e-6f));
    CHECK(near(eval(slope, 1.5f), 3.0f, 1e-6f));

    const std::vector<ages_ab_curve_key> bent = {{1, 2, 0, 3}, {3, -1, 0.5f, 0}};
    CHECK(near(eval(bent, 1.5f), 2.328125f, 1e-6f));
    CHECK(near(eval(bent, 2.0f), 1.125f, 1e-6f));
    CHECK(near(eval(bent, 2.5f), -0.390625f, 1e-6f));

    // Clamped outside, exact on keys, three segments.
    const std::vector<ages_ab_curve_key> three = {{0, 1, 0, 0}, {1, 3, 0, 0}, {5, 3, 0, 0}, {6, 0, 0, 0}};
    CHECK(eval(three, -1.0f) == 1.0f);
    CHECK(eval(three, 0.0f) == 1.0f);
    CHECK(near(eval(three, 0.5f), 2.0f, 1e-6f));
    CHECK(eval(three, 1.0f) == 3.0f);
    CHECK(near(eval(three, 3.0f), 3.0f, 1e-6f));
    CHECK(near(eval(three, 5.5f), 1.5f, 1e-6f));
    CHECK(eval(three, 6.0f) == 0.0f);
    CHECK(eval(three, 99.0f) == 0.0f);

    // An infinite tangent on either side of a segment makes it a step.
    const std::vector<ages_ab_curve_key> step_out = {{0, 1, 0, inf}, {1, 2, 0, 0}};
    const std::vector<ages_ab_curve_key> step_in = {{0, 1, 0, 0}, {1, 2, inf, 0}};
    CHECK(eval(step_out, 0.999f) == 1.0f && eval(step_out, 1.0f) == 2.0f);
    CHECK(eval(step_in, 0.5f) == 1.0f && eval(step_in, 1.0f) == 2.0f);

    // A NaN input takes the first key.
    CHECK(eval(ease, __builtin_nanf("")) == 0.0f);
}

void rows_and_scaling()
{
    Plugin p;
    const uint32_t row = id("DamageByLevel");
    p.add(curves(7, row, {{1, 10, 0, 10}, {3, 30, 10, 0}}));
    CHECK(p.link() == AGES_OK);
    const ages::ab::Context& ctx = p.ctx->c;
    CHECK(near(ages::ab::curve_eval(ctx, row, 2.0f), 20.0f));
    CHECK(ages::ab::curve_eval(ctx, id("Missing"), 2.5f) == 2.5f);  // identity
    CHECK(near(ages::ab::scalable_value(ctx, ages_ab_scalable{2.0f, row}, 3.0f), 60.0f));
    CHECK(ages::ab::scalable_value(ctx, ages_ab_scalable{2.0f, 0}, 3.0f) == 2.0f);
}

void rejected_tables()
{
    const std::vector<ages_ab_curve_key> good = {{0, 0, 0, 0}, {1, 1, 0, 0}};
    const auto check = [](const Bytes& b) { return ages::ab::curves_validate(b.data(), b.size()); };
    CHECK(check(curves(7, 5, good)) == AGES_OK);
    CHECK(check(curves(7, 5, {})) == AGES_ERR_CORRUPT_DATA);                          // a row without keys
    CHECK(check(curves(7, 0, good)) == AGES_ERR_CORRUPT_DATA);                        // row id 0
    CHECK(check(curves(7, 5, {{1, 0, 0, 0}, {1, 1, 0, 0}})) == AGES_ERR_CORRUPT_DATA);  // time not increasing
    CHECK(check(curves(7, 5, {{0, __builtin_nanf(""), 0, 0}})) == AGES_ERR_CORRUPT_DATA);
    Bytes cut = curves(7, 5, good);
    CHECK(ages::ab::curves_validate(cut.data(), cut.size() - 8) == AGES_ERR_CORRUPT_DATA);
    CHECK(ages::ab::curves_validate(cut.data(), 16) == AGES_ERR_CORRUPT_DATA);
}

}  // namespace

int main()
{
    test::section("curves: Hermite shapes, steps and clamping", shapes);
    test::section("curves: linked rows and level scaling", rows_and_scaling);
    test::section("curves: invalid tables rejected", rejected_tables);
    test::section("curves: no leaks", [] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
