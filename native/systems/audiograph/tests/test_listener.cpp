// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// listener_relative gives the same angles in whatever space the host declares.
#include <math.h>

#include "ages/core/dmath.hpp"
#include "tests/plugin_fixture.hpp"

namespace {

const float kPi = 3.14159265f;

bool near(float a, float b) { return fabsf(a - b) < 1e-4f; }

ages_vec3 scaled(ages_vec3 v, float s) { return ages_vec3{v.x * s, v.y * s, v.z * s}; }

void check_space(ages_vec3 right, ages_vec3 forward, ages_vec3 up, float meters_per_unit)
{
    ages::ag::test::Plugin p;
    p.host.space.right = right;
    p.host.space.forward = forward;
    p.host.space.up = up;
    p.host.space.meters_per_unit = meters_per_unit;

    // A listener turned and tilted some way, away from the origin.
    const float s = 0.38268343f, c = 0.92387953f; // half of 45 degrees
    const ages_quat turn = {up.x * s, up.y * s, up.z * s, c};
    const ages_quat poses[] = {{0, 0, 0, 1}, turn, {0.18257419f, 0.36514837f, 0.54772256f, 0.73029674f}};
    for (const ages_quat q : poses) {
        const struct {
            ages_vec3 local;
            float azimuth, elevation;
        } cases[] = {
            {right, 0.0f, 0.0f},
            {forward, kPi / 2, 0.0f},
            {scaled(right, -1), kPi, 0.0f},
            {scaled(forward, -1), 3 * kPi / 2, 0.0f},
            {up, 0.0f, kPi / 2},
        };
        for (const auto& k : cases) {
            ages_ag_listener_query query = {};
            query.listener.pos = ages_vec3{3, -4, 5};
            query.listener.rot = q;
            const ages_vec3 offset = ages::dmath::quat_rotate(q, scaled(k.local, 2.0f));
            query.source = ages_vec3{3 + offset.x, -4 + offset.y, 5 + offset.z};
            ages_ag_listener_result r = {};
            CHECK(p.api->listener_relative(p.ctx, &query, 1, &r) == AGES_OK);
            CHECK(near(r.elevation, k.elevation));
            if (k.elevation == 0.0f)
                CHECK(near(r.azimuth, k.azimuth) || near(r.azimuth, k.azimuth + 2 * kPi) ||
                      near(r.azimuth + 2 * kPi, k.azimuth + 2 * kPi));
            CHECK(near(r.distance, 2.0f) && near(r.distance_m, 2.0f * meters_per_unit));
        }
    }
    CHECK(p.api->listener_relative(p.ctx, nullptr, 0, nullptr) == AGES_OK);
    CHECK(p.api->listener_relative(p.ctx, nullptr, 1, nullptr) == AGES_ERR_INVALID_ARG);
}

} // namespace

int main()
{
    check_space({1, 0, 0}, {0, 0, 1}, {0, 1, 0}, 1.0f);   // Y up, left handed
    check_space({1, 0, 0}, {0, 0, -1}, {0, 1, 0}, 1.0f);  // Y up, right handed
    check_space({0, 1, 0}, {1, 0, 0}, {0, 0, 1}, 0.01f);  // Z up, centimetres
    return 0;
}
