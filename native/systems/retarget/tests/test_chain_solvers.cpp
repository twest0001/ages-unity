// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The chain solvers the animation libraries share (native/epic/anim): two-bone,
// FABRIK and cyclic coordinate descent, in the three host spaces.
#include <initializer_list>

#include "epic/anim/ccdik.hpp"
#include "epic/anim/fabrik.hpp"
#include "epic/anim/two_bone_ik.hpp"
#include "tests/retarget_test.hpp"

using namespace rt_test;
namespace ik = ages::anim::ik;
using ages::dmath::length;
using ages::dmath::normalize;

namespace {

bool finite(ages_vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }

void test_two_bone(const Space& s)
{
    const float cm = s.cm(1.0f), upper = 42.0f * cm, lower = 41.0f * cm;
    const ages_vec3 root = s.up() * (90.0f * cm), joint = root - s.up() * upper, end = joint - s.up() * lower;
    const ages_vec3 pole = root + s.forward() * (100.0f * cm);
    ages_vec3 out_joint, out_end;

    // Reachable: the end lands on the target, lengths hold, the knee leads.
    float worst = 0.0f;
    for (int i = 0; i < 20; ++i) {
        const ages_vec3 target = root + s.up() * ((-30.0f - 2.5f * float(i)) * cm) +
                                 s.forward() * (float(i % 5 - 2) * 8.0f * cm) +
                                 s.right() * (float(i % 3 - 1) * 10.0f * cm);
        ik::solve_two_bone(s, root, joint, end, pole, target, &out_joint, &out_end, upper, lower, false, 1.0f, 1.0f);
        worst = ages::anim::maxf(worst, distance(out_end, target) / cm);
        CHECK(fabsf(distance(root, out_joint) - upper) < 0.01f * cm);
        CHECK(fabsf(distance(out_joint, out_end) - lower) < 0.01f * cm);
        const ages_vec3 along = normalize(out_end - root), bend = out_joint - root;
        const ages_vec3 off = bend - along * ages::dmath::dot(bend, along);
        const ages_vec3 side = (pole - root) - along * ages::dmath::dot(pole - root, along);
        CHECK(ages::dmath::dot(off, side) >= 0.0f);
    }
    CHECK(worst <= 0.01f);

    // Out of reach: straight toward the target, unless stretching is allowed.
    const ages_vec3 far = root - s.up() * (200.0f * cm);
    ik::solve_two_bone(s, root, joint, end, pole, far, &out_joint, &out_end, upper, lower, false, 1.0f, 1.0f);
    CHECK(fabsf(distance(root, out_end) - upper - lower) < 0.01f * cm);
    CHECK(fabsf(distance(root, out_joint) - upper) < 0.01f * cm);
    const ages_vec3 near_far = root - s.up() * (100.0f * cm);
    ik::solve_two_bone(s, root, joint, end, pole, near_far, &out_joint, &out_end, upper, lower, true, 0.9f, 1.5f);
    CHECK(distance(out_end, near_far) < 0.01f * cm);
    CHECK(distance(root, out_joint) > upper);

    // Degenerate input stays finite.
    ik::solve_two_bone(s, root, joint, end, root, root, &out_joint, &out_end, upper, lower, false, 1.0f, 1.0f);
    CHECK(finite(out_joint) && finite(out_end));
    ik::solve_two_bone(s, root, joint, end, far, far, &out_joint, &out_end, 0.0f, 0.0f, true, 1.0f, 1.0f);
    CHECK(finite(out_joint) && finite(out_end));

    // Transform form: each bone's rotation follows its segment.
    Transform a(ages::dmath::quat_identity(), root), b(a.q, joint), c(a.q, end);
    const ages_vec3 target = root - s.up() * (60.0f * cm) + s.forward() * (20.0f * cm);
    ik::solve_two_bone(s, &a, &b, &c, pole, target, upper, lower, false, 1.0f, 1.0f);
    CHECK(distance(c.t, target) < 0.01f * cm);
    CHECK(distance(a.q * (joint - root), b.t - a.t) < 0.01f * cm);
    CHECK(distance(b.q * (end - joint), c.t - b.t) < 0.01f * cm);
}

void test_fabrik(const Space& s)
{
    constexpr uint32_t kCount = 6;
    const float cm = s.cm(1.0f);
    float lengths[kCount];
    ages_vec3 rest[kCount], p[kCount];
    for (uint32_t i = 0; i < kCount; ++i) {
        lengths[i] = 10.0f * cm;
        rest[i] = s.up() * (float(i) * 10.0f * cm);
        p[i] = rest[i];
    }
    const ages_vec3 target = s.forward() * (25.0f * cm) + s.up() * (20.0f * cm) + s.right() * (10.0f * cm);
    CHECK(ik::solve_fabrik(p, lengths, kCount, target, 50.0f * cm, 0.01f * cm, 50));
    CHECK(distance(p[kCount - 1], target) < 0.05f * cm);
    CHECK(distance(p[0], rest[0]) == 0.0f);
    for (uint32_t i = 1; i < kCount; ++i) CHECK(fabsf(distance(p[i - 1], p[i]) - lengths[i]) < 0.01f * cm);
    CHECK(!ik::solve_fabrik(p, lengths, kCount, p[kCount - 1], 50.0f * cm, 0.01f * cm, 50));  // already there

    const ages_vec3 far = s.forward() * (500.0f * cm);
    CHECK(ik::solve_fabrik(p, lengths, kCount, far, 50.0f * cm, 0.01f * cm, 50));
    CHECK(fabsf(distance(p[0], p[kCount - 1]) - 50.0f * cm) < 0.01f * cm);
    CHECK(!ik::solve_fabrik(p, lengths, 1, far, 50.0f * cm, 0.01f * cm, 50));
}

void build_chain(const Space& s, ik::CcdLink* chain, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        chain[i] = ik::CcdLink();
        chain[i].transform = Transform(ages::dmath::quat_identity(), s.up() * s.cm(10.0f * float(i)));
        chain[i].local = i ? chain[i].transform.relative_to(chain[i - 1].transform) : chain[i].transform;
    }
}

void test_ccd(const Space& s)
{
    constexpr uint32_t kCount = 6;
    const float cm = s.cm(1.0f);
    ik::CcdLink chain[kCount];
    float limits[kCount];
    const ages_vec3 target = s.forward() * (25.0f * cm) + s.up() * (25.0f * cm) + s.right() * (10.0f * cm);
    for (const bool from_tail : {true, false}) {
        build_chain(s, chain, kCount);
        for (float& l : limits) l = Space::deg(30.0f);
        CHECK(ik::solve_ccd(chain, kCount, target, 0.01f * cm, 100, from_tail, false, limits));
        CHECK(distance(chain[kCount - 1].transform.t, target) < 0.1f * cm);
        for (uint32_t i = 1; i < kCount; ++i)
            CHECK(fabsf(distance(chain[i - 1].transform.t, chain[i].transform.t) - 10.0f * cm) < 0.01f * cm);
    }

    // With limits no link turns further than allowed.
    build_chain(s, chain, kCount);
    for (float& l : limits) l = Space::deg(5.0f);
    ik::solve_ccd(chain, kCount, target, 0.01f * cm, 100, true, true, limits);
    for (uint32_t i = 1; i < kCount; ++i) CHECK(chain[i].current_angle_delta <= limits[i] + 1.0e-5f);
    CHECK(distance(chain[kCount - 1].transform.t, target) > 1.0f * cm);

    CHECK(!ik::solve_ccd(chain, 1, target, 0.01f * cm, 10, true, false, limits));
    // A target on the root cannot divide by zero.
    build_chain(s, chain, kCount);
    ik::solve_ccd(chain, kCount, chain[0].transform.t, 0.01f * cm, 10, true, false, limits);
    CHECK(finite(chain[kCount - 1].transform.t));
}

}  // namespace

int main()
{
    const ages_space spaces[] = {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()};
    for (const ages_space& space : spaces) {
        const Space s(space);
        test_two_bone(s);
        test_fabrik(s);
        test_ccd(s);
    }
    printf("AGES-PASS retarget_chain_solvers\n");
    return 0;
}
