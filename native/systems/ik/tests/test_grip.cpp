// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hands on a rotating steering wheel at full lock: palms on the rim, fingers wrapped, thumbs opposed.
#include <initializer_list>

#include "tests/ik_test.hpp"

using namespace ik_test;

namespace {

struct Wheel {
    ages_vec3 centre;
    ages_vec3 across;   // wheel plane axes
    ages_vec3 up;
    ages_vec3 normal;   // wheel axle
    float radius;       // rim centre line
    float tube;         // rim tube radius
    ages_vec3 rim(float angle) const
    {
        return centre + across * (ages::dmath::cos(angle) * radius) + up * (ages::dmath::sin(angle) * radius);
    }
    ages_vec3 radial(float angle) const { return across * ages::dmath::cos(angle) + up * ages::dmath::sin(angle); }
    ages_vec3 tangent(float angle) const { return across * -ages::dmath::sin(angle) + up * ages::dmath::cos(angle); }
    // Distance from a point to the surface of the rim tube.
    float surface_distance(ages_vec3 p) const
    {
        ages_vec3 q = p - centre;
        q = q - normal * ages::dmath::dot(q, normal);
        const float rho = ages::dmath::length(q);
        const ages_vec3 on = rho > 1e-6f ? centre + q * (radius / rho) : centre + across * radius;
        return ages::dmath::length(p - on) - tube;
    }
};

Wheel make_wheel(const Humanoid& hum)
{
    Wheel w;
    w.centre = hum.pos(0.0f, 1.28f, 0.32f);
    w.across = hum.sp.right();
    w.up = hum.sp.up();
    w.normal = hum.sp.forward();
    w.radius = hum.m(0.17f);
    w.tube = hum.m(0.017f);
    return w;
}

ages_vec3 finger_tip(const Frame& fr, int base, int finger)
{
    const int distal = base + finger * 3 + 2, inter = distal - 1;
    return fr.p(distal) + (fr.p(distal) - fr.p(inter)) * 0.85f;
}

void test_wheel(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const Wheel wheel = make_wheel(hum);
    Frame fr(lib, hum);
    float worst_palm = 0.0f, worst_tip = 0.0f, worst_thumb = 0.0f, worst_len = 0.0f;
    ages_vec3 last_hand[2] = {};
    bool have_last = false;
    const float pi = ages::anim::kPi;
    for (int deg = -540; deg <= 540; deg += 15) {
        const float phi = float(deg) * pi / 180.0f;
        fr.reset_pose(hum);
        fr.goal_count = 0;
        // Left hand at 9 o'clock, right hand at 3 o'clock, both turning with the wheel.
        const float angles[2] = {pi + phi, phi};
        for (int h = 0; h < 2; ++h) {
            ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_GRIP, h);
            g.position = wheel.rim(angles[h]);
            g.axis = wheel.tangent(angles[h]);
            g.radius = wheel.tube;
            g.contact = wheel.radial(angles[h]) * 1.0f;
            g.curl = 1.0f;
            g.flags = AGES_IKX_GF_STRETCH | (h == 0 ? AGES_IKX_GF_LEFT : 0u);
            g.max_stretch = 1.1f;
        }
        fr.solve(1.0f / 60.0f);
        for (int h = 0; h < 2; ++h) {
            const int hand = h == 0 ? kHandL : kHandR, base = h == 0 ? kFingersL : kFingersR;
            const ages_ikx_result& r = fr.results[h];
            CHECK((r.flags & 1u) == 0);
            // The palm: the library's own measure and an independent one from the wheel geometry.
            CHECK(r.error < hum.m(0.01f));
            const ages_vec3 hand_pos = fr.p(hand);
            // Palm centre from the skeleton alone: halfway between the wrist and the knuckle line.
            ages_vec3 knuckles = {};
            for (int f = 1; f < 5; ++f) knuckles += fr.p(base + f * 3);
            const ages_vec3 palm = (hand_pos + knuckles * 0.25f) * 0.5f;
            worst_palm = fmaxf(worst_palm, fabsf(wheel.surface_distance(palm)));
            // Bone lengths are intact (stretch is for the arm only).
            const float len = dist(fr.p(base + 0), fr.p(base + 1));
            worst_len = fmaxf(worst_len, fabsf(len - dist(hum.at(base + 0), hum.at(base + 1))));
            // Fingers wrapped: tip pads on the tube, bent toward the palm.
            for (int f = 1; f < 5; ++f) {
                const float gap = fabsf(wheel.surface_distance(finger_tip(fr, base, f)) - hum.m(0.007f));
                worst_tip = fmaxf(worst_tip, gap);
                const ages_vec3 prox = fr.p(base + f * 3 + 1) - fr.p(base + f * 3);
                const ages_vec3 dist_dir = fr.p(base + f * 3 + 2) - fr.p(base + f * 3 + 1);
                const float bend = acosf(fminf(1.0f, ages::dmath::dot(ages::dmath::normalize(prox), ages::dmath::normalize(dist_dir))));
                CHECK(bend > 0.15f || gap < hum.m(0.02f));
            }
            worst_thumb = fmaxf(worst_thumb, fabsf(wheel.surface_distance(finger_tip(fr, base, 0)) - hum.m(0.007f)));
            // The hand follows the moving wheel without jumping.
            if (have_last) CHECK(dist(hand_pos, last_hand[h]) < hum.m(0.12f));
            last_hand[h] = hand_pos;
        }
        have_last = true;
    }
    printf("  grip (%s): palm %.2f cm, finger pads %.2f cm, thumb %.2f cm, finger length drift %.4f cm\n",
           space.up.z == 1.0f ? "z-up" : "y-up", worst_palm * 100 * lib.space().meters_per_unit(),
           worst_tip * 100 * lib.space().meters_per_unit(), worst_thumb * 100 * lib.space().meters_per_unit(),
           worst_len * 100 * lib.space().meters_per_unit());
    CHECK(worst_tip < hum.m(0.015f));
    CHECK(worst_palm < hum.m(0.03f));
    CHECK(worst_thumb < hum.m(0.045f));
    CHECK(worst_len < hum.m(0.0005f));
}

// The palm point itself (hand bone plus the derived offset) lies on the rim: checked through the result.
void test_palm_on_rim(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const Wheel wheel = make_wheel(hum);
    Frame fr(lib, hum);
    for (int deg = 0; deg < 360; deg += 20) {
        fr.reset_pose(hum);
        fr.goal_count = 0;
        const float a = float(deg) * ages::anim::kPi / 180.0f;
        ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_GRIP, 1);
        g.position = wheel.rim(a);
        g.axis = wheel.tangent(a);
        g.radius = wheel.tube;
        g.curl = 1.0f;
        fr.solve();
        CHECK(fr.results[0].error < hum.m(0.005f));  // palm to surface
        CHECK(fr.results[0].aux < hum.m(0.02f));     // fingertip pads to surface
    }
    // Curl 0 leaves the fingers as animated; weight 0 leaves the hand where it was.
    fr.reset_pose(hum);
    fr.goal_count = 0;
    ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_GRIP, 1);
    g.position = wheel.rim(0.0f);
    g.axis = wheel.tangent(0.0f);
    g.radius = wheel.tube;
    g.curl = 0.0f;
    fr.solve();
    const ages_vec3 hand_to_tip = fr.p(kFingersR + 14) - fr.p(kHandR);
    CHECK(fabsf(ages::dmath::length(hand_to_tip) - ages::dmath::length(hum.at(kFingersR + 14) - hum.at(kHandR))) < hum.m(0.002f));
    fr.reset_pose(hum);
    fr.goal_count = 0;
    ages_ikx_goal& z = fr.add(AGES_IKX_GOAL_GRIP, 1);
    z.position = wheel.rim(0.0f);
    z.axis = wheel.tangent(0.0f);
    z.radius = wheel.tube;
    z.curl = 1.0f;
    z.weight = 0.0f;
    fr.solve();
    for (int b = 0; b < kBoneCount; ++b) CHECK(dist(fr.p(b), hum.at(b)) < hum.m(1e-4f));
}

// Finger curl smoothing eases toward the grip over a few frames.
void test_curl_smoothing(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    const Wheel wheel = make_wheel(hum);
    Frame fr(lib, hum);
    ages_ikx_params p;
    CHECK(lib.api->params_default(lib.ctx, &p) == AGES_OK);
    p.curl_halflife = 0.08f;
    CHECK(lib.api->character_set_params(lib.ctx, fr.h, &p) == AGES_OK);
    float previous = 1e9f;
    for (int frame = 0; frame < 40; ++frame) {
        fr.reset_pose(hum);
        fr.goal_count = 0;
        ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_GRIP, 1);
        g.position = wheel.rim(0.0f);
        g.axis = wheel.tangent(0.0f);
        g.radius = wheel.tube;
        g.curl = 1.0f;
        fr.solve(1.0f / 60.0f);
        if (frame == 0) continue;  // the first frame snaps
        const float gap = fabsf(wheel.surface_distance(finger_tip(fr, kFingersR, 2)) - hum.m(0.007f));
        CHECK(gap <= previous + hum.m(0.001f));
        previous = gap;
    }
    CHECK(previous < hum.m(0.015f));
}

// A thin rim (1.35 cm tube radius, like a car steering wheel): fingers wrap it with a contact on each phalanx,
// nothing passes through the tube, and the thumb opposes the fingers from the other side.
float axis_dist(ages_vec3 p, ages_vec3 centre, ages_vec3 axis)
{
    const ages_vec3 v = p - centre;
    return ages::dmath::length(v - axis * ages::dmath::dot(v, axis));
}

void test_thin_rim(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    Wheel wheel = make_wheel(hum);
    wheel.tube = hum.m(0.0135f);
    wheel.radius = hum.m(0.19f);
    Frame fr(lib, hum);
    const float pi = ages::anim::kPi;
    float worst_pen = 0.0f, worst_tip = 0.0f, worst_palm = 0.0f, worst_thumb = 0.0f, worst_side = -1e9f;
    int min_contacts = 99;
    for (int deg = -360; deg <= 360; deg += 20) {
        const float phi = float(deg) * pi / 180.0f;
        const float angles[2] = {pi + phi, phi};
        fr.reset_pose(hum);
        fr.goal_count = 0;
        for (int h = 0; h < 2; ++h) {
            ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_GRIP, h);
            g.position = wheel.rim(angles[h]);
            g.axis = wheel.tangent(angles[h]);
            g.radius = wheel.tube;
            g.contact = wheel.radial(angles[h]);
            g.curl = 1.0f;
            g.flags = AGES_IKX_GF_STRETCH | (h == 0 ? AGES_IKX_GF_LEFT : 0u);
            g.max_stretch = 1.1f;
        }
        fr.solve(1.0f / 60.0f);
        for (int h = 0; h < 2; ++h) {
            const int base = h == 0 ? kFingersL : kFingersR;
            const ages_vec3 c = wheel.rim(angles[h]), ax = wheel.tangent(angles[h]), palm_dir = wheel.radial(angles[h]);
            worst_palm = fmaxf(worst_palm, fr.results[h].error);
            for (int f = 0; f < 5; ++f) {
                int contacts = 0;
                for (int j = 0; j < 3; ++j) {
                    const ages_vec3 a = fr.p(base + f * 3 + j);
                    const ages_vec3 b = j < 2 ? fr.p(base + f * 3 + j + 1) : finger_tip(fr, base, f);
                    float nearest = 1e9f;
                    for (int k = 0; k <= 8; ++k) nearest = fminf(nearest, axis_dist(a + (b - a) * (float(k) / 8.0f), c, ax));
                    worst_pen = fmaxf(worst_pen, wheel.tube - nearest);
                    if (nearest < wheel.tube + hum.m(0.012f)) ++contacts;
                }
                if (f > 0) min_contacts = contacts < min_contacts ? contacts : min_contacts;
                const ages_vec3 tip = finger_tip(fr, base, f);
                if (f > 0) worst_tip = fmaxf(worst_tip, fabsf(axis_dist(tip, c, ax) - wheel.tube - hum.m(0.007f)));
                else {
                    worst_thumb = fmaxf(worst_thumb, fabsf(axis_dist(tip, c, ax) - wheel.tube - hum.m(0.007f)));
                    // The thumb ends on the far side of the tube from the palm.
                    const ages_vec3 v = tip - c;
                    const ages_vec3 perp = v - ax * ages::dmath::dot(v, ax);
                    worst_side = fmaxf(worst_side, ages::dmath::dot(perp, palm_dir));
                }
            }
        }
    }
    const float cm = 100.0f * lib.space().meters_per_unit();
    printf("  thin rim (%s): palm %.2f cm, penetration %.2f cm, finger pads %.2f cm, thumb %.2f cm, thumb side %.2f cm, contacts per finger >= %d\n",
           space.up.z == 1.0f ? "z-up" : "y-up", worst_palm * cm, worst_pen * cm, worst_tip * cm, worst_thumb * cm, worst_side * cm, min_contacts);
    CHECK(worst_palm < hum.m(0.015f));
    CHECK(worst_pen < hum.m(0.004f));
    CHECK(worst_tip < hum.m(0.02f));
    CHECK(worst_thumb < hum.m(0.025f));
    CHECK(worst_side < hum.m(0.004f));
    CHECK(min_contacts >= 2);
}

// The caller can own the hand's roll (and with curl 0, the fingers): the hand lands with exactly the rotation it
// asked for and the wrist is solved for it; FLIP_WRAP wraps the fingers the other way round.
void test_own_roll_and_flip(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    Wheel wheel = make_wheel(hum);
    wheel.tube = hum.m(0.0135f);
    Frame fr(lib, hum);
    const float a = 0.0f;
    auto grip = [&](uint32_t flags, float curl) {
        fr.reset_pose(hum);
        fr.goal_count = 0;
        ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_GRIP, 1);
        g.position = wheel.rim(a);
        g.axis = wheel.tangent(a);
        g.radius = wheel.tube;
        g.contact = wheel.radial(a);
        g.curl = curl;
        g.flags = flags;
        return &g;
    };
    // Own roll: the hand takes the rotation it is given, the palm still lands on the rim.
    ages_ikx_goal* g = grip(AGES_IKX_GF_OWN_ROLL, 0.0f);
    g->rotation = ages::anim::quat_from_rotation_vector(hum.sp.forward() * 0.4f);
    const ages_quat want = g->rotation;
    fr.solve();
    const ages_quat got = fr.pose[kHandR].rot;
    CHECK(fabsf(got.x * want.x + got.y * want.y + got.z * want.z + got.w * want.w) > 0.9999f);
    CHECK(fr.results[0].error < hum.m(0.005f));
    // Curl 0 leaves the fingers as animated.
    const ages_vec3 hand_to_tip = fr.p(kFingersR + 14) - fr.p(kHandR);
    CHECK(fabsf(ages::dmath::length(hand_to_tip) - ages::dmath::length(hum.at(kFingersR + 14) - hum.at(kHandR))) < hum.m(0.002f));
    // Flipping the wrap turns the hand about the palm normal: the thumb swaps sides of the palm.
    grip(0u, 1.0f);
    fr.solve();
    const ages_vec3 fingers_a = fr.p(kFingersR + 5) - fr.p(kHandR);
    grip(AGES_IKX_GF_FLIP_WRAP, 1.0f);
    fr.solve();
    const ages_vec3 fingers_b = fr.p(kFingersR + 5) - fr.p(kHandR);
    CHECK(ages::dmath::dot(ages::dmath::normalize(fingers_a), ages::dmath::normalize(fingers_b)) < 0.2f);
    CHECK(fr.results[0].error < hum.m(0.005f));
}

}  // namespace

int main()
{
    for (const ages_space& s : {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()}) {
        test_thin_rim(s);
        test_own_roll_and_flip(s);
        test_wheel(s);
        test_palm_on_rim(s);
        test_curl_smoothing(s);
    }
    printf("ik grip: ok\n");
    return 0;
}
