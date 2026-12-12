// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One source rig in three host spaces gives the same physical motion. Authored
// rigs are already in host space, so this drives the basis change that .dna
// rigs use.
#include "ages/epic/ages_facerig_epic.h"
#include "facerig_test.hpp"

namespace {

struct Scene {
    double f, r, u;
};

ages_vec3 to_host(const ages_space& s, Scene v)
{
    return {float(v.f * s.forward.x + v.r * s.right.x + v.u * s.up.x), float(v.f * s.forward.y + v.r * s.right.y + v.u * s.up.y),
            float(v.f * s.forward.z + v.r * s.right.z + v.u * s.up.z)};
}
Scene to_scene(const ages_space& s, ages_vec3 h)
{
    return {double(h.x) * s.forward.x + double(h.y) * s.forward.y + double(h.z) * s.forward.z,
            double(h.x) * s.right.x + double(h.y) * s.right.y + double(h.z) * s.right.z,
            double(h.x) * s.up.x + double(h.y) * s.up.y + double(h.z) * s.up.z};
}
ages_vec3 rotate(ages_quat q, ages_vec3 v)
{
    const double tx = 2.0 * (double(q.y) * v.z - double(q.z) * v.y), ty = 2.0 * (double(q.z) * v.x - double(q.x) * v.z),
                 tz = 2.0 * (double(q.x) * v.y - double(q.y) * v.x);
    return {float(v.x + q.w * tx + q.y * tz - q.z * ty), float(v.y + q.w * ty + q.z * tx - q.x * tz),
            float(v.z + q.w * tz + q.x * ty - q.y * tx)};
}
void check_scene(Scene a, Scene b, double tol)
{
    CHECK_NEAR(a.f, b.f, tol);
    CHECK_NEAR(a.r, b.r, tol);
    CHECK_NEAR(a.u, b.u, tol);
}

// Source: x right, y up, z front, centimetres, degrees.
ages_facerig_epic_basis basis_for(const ages_space& s, int32_t sequence)
{
    const int32_t sign[3] = {1, 1, 1};
    ages_facerig_epic_basis b = {};
    CHECK(ages_facerig_epic_basis_init(&s, AGES_FACERIG_DIR_RIGHT, AGES_FACERIG_DIR_UP, AGES_FACERIG_DIR_FRONT, 1, 0,
                                       sequence, sign, &b) == AGES_OK);
    return b;
}

void absolute_values()
{
    for (int kind = 0; kind < 3; ++kind) {
        const ages_space s = test::make_space(test::SpaceKind(kind));
        const ages_facerig_epic_basis b = basis_for(s, AGES_FACERIG_EPIC_SEQ_XYZ);
        const float attrs[9] = {1, 2, 3, 0, 90, 0, 0, 0, 0};
        ages_transform t;
        ages_facerig_epic_joint_delta(&b, attrs, &t);
        Scene pos = to_scene(s, t.pos);
        const double m = s.meters_per_unit;
        check_scene({pos.f * m, pos.r * m, pos.u * m}, {0.03, 0.01, 0.02}, 1e-6);
        // +90 about source Y takes source X (right) to source -Z (back).
        check_scene(to_scene(s, rotate(t.rot, to_host(s, {0, 1, 0}))), {-1, 0, 0}, 1e-5);

        const float about_x[9] = {0, 0, 0, 90, 0, 0, 0, 0, 0};
        ages_facerig_epic_joint_delta(&b, about_x, &t);
        // +90 about source X takes source Y (up) to source Z (front).
        check_scene(to_scene(s, rotate(t.rot, to_host(s, {0, 0, 1}))), {1, 0, 0}, 1e-5);
    }
}

void images()
{
    test::Random rng(11);
    const ages_space a = test::make_space(test::kYUpRight);
    for (int kind = 0; kind < 3; ++kind) {
        const ages_space s = test::make_space(test::SpaceKind(kind));
        const double m = s.meters_per_unit;
        for (int sequence = 0; sequence < 6; ++sequence) {
            const ages_facerig_epic_basis ba = basis_for(a, sequence), bs = basis_for(s, sequence);
            for (int i = 0; i < 50; ++i) {
                float attrs[9];
                for (float& v : attrs) v = rng.range(-2.0f, 2.0f);
                for (int r = 3; r < 6; ++r) attrs[r] *= 80.0f;
                ages_transform ta, ts;
                ages_facerig_epic_joint_delta(&ba, attrs, &ta);
                ages_facerig_epic_joint_delta(&bs, attrs, &ts);
                const Scene pa = to_scene(a, ta.pos), ps = to_scene(s, ts.pos);
                check_scene({ps.f * m, ps.r * m, ps.u * m}, pa, 1e-5);
                const Scene probe = {0.3, -0.5, 0.8};
                check_scene(to_scene(s, rotate(ts.rot, to_host(s, probe))), to_scene(a, rotate(ta.rot, to_host(a, probe))), 1e-5);
                // Scale is per axis: permuted, never negated.
                const Scene sa = to_scene(a, ta.scale), ss = to_scene(s, ts.scale);
                check_scene({fabs(ss.f), fabs(ss.r), fabs(ss.u)}, {fabs(sa.f), fabs(sa.r), fabs(sa.u)}, 1e-6);
            }
        }
    }
}

}  // namespace

int main()
{
    test::section("converted values by hand", absolute_values);
    test::section("three spaces are exact images", images);
    return test::done();
}
