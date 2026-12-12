// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Solver kernels: polar decomposition, colouring, the corotated constraints,
// muscle rest shapes and damping.
#include "flesh_test.hpp"

using namespace ages::flesh;

static float diff(const Mat3& a, const Mat3& b)
{
    float d = 0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) d = fmaxf(d, fabsf(a.m[i][j] - b.m[i][j]));
    return d;
}

int main()
{
    test::section("polar decomposition recovers rotation and stretch", [] {
        const float c = cosf(0.7f), s = sinf(0.7f);
        const Mat3 r = {{{c, -s, 0}, {s, c, 0}, {0, 0, 1}}};
        const Mat3 u = {{{2, 0.1f, 0}, {0.1f, 1, 0}, {0, 0, 0.5f}}};
        Mat3 out_r, out_s;
        polar_decompose(mat3_mul(r, u), &out_r, &out_s);
        CHECK(diff(out_r, r) < 1e-4f);
        CHECK(diff(out_s, u) < 1e-4f);
    });
    test::section("polar rotation stays proper for inverted and flat input", [] {
        const Mat3 inverted = {{{1, 0, 0}, {0, 1, 0}, {0, 0, -1}}};
        const Mat3 flat = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 0}}};
        Mat3 r, s;
        polar_decompose(inverted, &r, &s);
        CHECK(fabsf(mat3_det(r) - 1.0f) < 1e-4f);
        polar_decompose(flat, &r, &s);
        CHECK(fabsf(mat3_det(r) - 1.0f) < 1e-4f);
    });
    test::section("colour batches share no dynamic vertex", [] {
        test::Host host;
        const uint32_t tets[4][4] = {{0, 1, 2, 3}, {1, 2, 3, 4}, {2, 3, 4, 5}, {6, 7, 8, 9}};
        float inv_mass[10];
        for (float& w : inv_mass) w = 1;
        {
            ages::Array<uint32_t> order(host.core()), start(host.core());
            CHECK(color_tets(host.core(), tets, 4, inv_mass, 10, &order, &start));
            CHECK(order.size() == 4u && start.size() >= 2u);
            for (uint32_t c = 0; c + 1 < start.size(); ++c) {
                bool used[10] = {};
                for (uint32_t i = start[c]; i < start[c + 1]; ++i)
                    for (int k = 0; k < 4; ++k) {
                        CHECK(!used[tets[order[i]][k]]);
                        used[tets[order[i]][k]] = true;
                    }
            }
        }
        CHECK(test::g_live == 0);
    });
    test::section("a stretched tet returns toward its rest shape", [] {
        ages_vec3 p[4] = {{0, 0, 0}, {2, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        const ages_vec3 rest[4] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        const uint32_t tets[1][4] = {{0, 1, 2, 3}};
        Mat3 dm_inv;
        CHECK(mat3_inverse(tet_edges(rest, tets[0]), &dm_inv));
        const float inv_mass[4] = {1, 1, 1, 1}, volume[1] = {1.0f / 6.0f}, mu[1] = {1e4f}, lambda[1] = {1e5f};
        const float alpha_j[1] = {1};
        float multipliers[2] = {0, 0};
        const TetSet set = {1, tets, &dm_inv, volume, mu, lambda, alpha_j, multipliers, false};
        const Particles particles = {p, inv_mass, 4};
        // One call per substep: XPBD multipliers start from zero in each.
        for (int i = 0; i < 300; ++i) {
            multipliers[0] = multipliers[1] = 0;
            solve_tets(set, particles, 1.0f / 240.0f, 0, 1);
        }
        const float det = mat3_det(mat3_mul(tet_edges(p, tets[0]), dm_inv));
        CHECK(det > 0.9f && det < 1.1f);
    });
    test::section("a tet at rest stays and an inverted one turns right side out", [] {
        const ages_vec3 rest[4] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        ages_vec3 p[4] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        const uint32_t tets[1][4] = {{0, 1, 2, 3}};
        Mat3 dm_inv;
        CHECK(mat3_inverse(tet_edges(rest, tets[0]), &dm_inv));
        const float inv_mass[4] = {1, 1, 1, 1}, volume[1] = {1.0f / 6.0f}, mu[1] = {1e4f}, lambda[1] = {1e5f};
        const float alpha_j[1] = {1};
        float multipliers[2] = {0, 0};
        const TetSet set = {1, tets, &dm_inv, volume, mu, lambda, alpha_j, multipliers, false};
        const Particles particles = {p, inv_mass, 4};
        solve_tets(set, particles, 1.0f / 240.0f, 0, 1);
        CHECK(memcmp(p, rest, sizeof(p)) == 0);
        p[3] = {0, 0, -1};
        for (int i = 0; i < 300; ++i) {
            multipliers[0] = multipliers[1] = 0;
            solve_tets(set, particles, 1.0f / 240.0f, 0, 1);
        }
        CHECK(mat3_det(mat3_mul(tet_edges(p, tets[0]), dm_inv)) > 0.8f);
    });
    test::section("only the two-sided volume constraint resists compression", [] {
        const ages_vec3 rest[4] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        const uint32_t tets[1][4] = {{0, 1, 2, 3}};
        Mat3 dm_inv;
        CHECK(mat3_inverse(tet_edges(rest, tets[0]), &dm_inv));
        const float inv_mass[4] = {1, 1, 1, 1}, volume[1] = {1.0f / 6.0f}, mu[1] = {0}, lambda[1] = {1e5f};
        const float alpha_j[1] = {1};
        for (int two_sided = 0; two_sided < 2; ++two_sided) {
            ages_vec3 p[4] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 0.5f}};
            float multipliers[2] = {0, 0};
            const TetSet set = {1, tets, &dm_inv, volume, mu, lambda, alpha_j, multipliers, two_sided != 0};
            const Particles particles = {p, inv_mass, 4};
            for (int i = 0; i < 100; ++i) {
                multipliers[1] = 0;
                solve_tets(set, particles, 1.0f / 240.0f, 0, 1);
            }
            const float det = mat3_det(mat3_mul(tet_edges(p, tets[0]), dm_inv));
            if (two_sided) CHECK(det > 0.95f && det < 1.05f);
            else CHECK(fabsf(det - 0.5f) < 1e-6f);
        }
    });
    test::section("muscle rest shape and damping identities", [] {
        const Mat3 i = mat3_identity();
        CHECK(diff(muscle_dm_inv(i, i, 1.0f, 1.0f), i) < 1e-6f);
        // Half the fiber length: Dm^-1 grows along the fiber.
        CHECK(muscle_dm_inv(i, i, 0.5f, 1.0f).m[0][0] > 1.5f);
        const DampingStep none = global_damping(0.0f, 0.01f);
        CHECK(fabsf(none.pow_dt - 1.0f) < 1e-6f && fabsf(none.integrated - 0.01f) < 1e-6f);
        const DampingStep half = global_damping(0.5f, 1.0f / 60.0f);
        CHECK(fabsf(half.pow_dt - 0.5f) < 1e-3f);
    });
    return test::done();
}
