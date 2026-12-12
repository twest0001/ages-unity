// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// KD-tree against brute force, PCA reconstruction, trajectory springs.
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ages/core/array.hpp"
#include "ages/core/rng.hpp"
#include "src/kdtree.hpp"
#include "src/pca.hpp"
#include "src/trajectory.hpp"
#include "tests/test_support.hpp"

using namespace ages;
using namespace ages::motion;

namespace {

uint32_t g_state = 12345u;
float random_unit()
{
    g_state ^= g_state << 13;
    g_state ^= g_state >> 17;
    g_state ^= g_state << 5;
    return float(g_state >> 8) / float(1u << 24);
}

void test_kdtree(Host host)
{
    const uint32_t count = 5000, k = 20;
    for (uint32_t dims : {1u, 4u, 12u}) {
        Array<float> points(host);
        CHECK(points.resize(count * dims));
        for (uint32_t i = 0; i < points.size(); ++i)
            points[i] = i % 7 == 0 ? 0.5f : random_unit();  // many duplicates
        Array<KdNode> nodes;
        Array<uint32_t> order;
        CHECK(kd_build(host, points.data(), count, dims, 16, &nodes, &order));
        CHECK(kd_valid(nodes.data(), nodes.size(), order.data(), count, dims));
        Array<float> query(host);
        CHECK(query.resize(dims));
        for (int q = 0; q < 200; ++q) {
            for (uint32_t d = 0; d < dims; ++d) query[d] = random_unit();
            Neighbor got[k], want[k];
            uint32_t wanted = 0;
            for (uint32_t i = 0; i < count; ++i) {
                float sum = 0.0f;
                for (uint32_t d = 0; d < dims; ++d) {
                    const float diff = query[d] - points[i * dims + d];
                    sum += diff * diff;
                }
                neighbor_offer(want, &wanted, k, Neighbor{sum, i});
            }
            neighbor_sort(want, wanted);
            CHECK(kd_search(nodes.data(), nodes.size(), order.data(), points.data(), dims, query.data(), k, got) ==
                  k);
            for (uint32_t i = 0; i < k; ++i)
                CHECK(got[i].index == want[i].index && got[i].distance_sq == want[i].distance_sq);
        }
    }
}

void test_pca(Host host)
{
    const uint32_t count = 2000, dims = 10;
    Array<float> data(host), mean(host), projection(host);
    CHECK(data.resize(count * dims) && mean.resize(dims) && projection.resize(dims * dims));
    for (uint32_t i = 0; i < count; ++i) {
        const float a = random_unit(), b = random_unit(), c = random_unit();
        for (uint32_t d = 0; d < dims; ++d)
            data[i * dims + d] = a * float(d) + b * float(dims - d) * 0.3f + c * float(d % 3) * 0.1f +
                                 random_unit() * 0.001f;
    }
    auto error = [&](uint32_t components) {
        CHECK(pca_fit(host, data.data(), count, dims, components, mean.data(), projection.data()));
        for (uint32_t r = 0; r < components; ++r)
            for (uint32_t s = 0; s < components; ++s) {
                float dot = 0.0f;
                for (uint32_t d = 0; d < dims; ++d) dot += projection[r * dims + d] * projection[s * dims + d];
                CHECK(fabsf(dot - (r == s ? 1.0f : 0.0f)) < 1.0e-4f);
            }
        float worst = 0.0f, low[dims];
        for (uint32_t i = 0; i < count; ++i) {
            pca_project(mean.data(), projection.data(), dims, components, &data[i * dims], low);
            for (uint32_t d = 0; d < dims; ++d) {
                float back = mean[d];
                for (uint32_t r = 0; r < components; ++r) back += low[r] * projection[r * dims + d];
                worst = fmaxf(worst, fabsf(back - data[i * dims + d]));
            }
        }
        return worst;
    };
    const float three = error(3), all = error(dims);
    printf("  pca: worst reconstruction error %.4f with 3 components, %.2g with all\n", double(three), double(all));
    CHECK(three < 0.01f && all < 1.0e-4f);
}

void test_trajectory()
{
    ages_trajectory_predict_desc d = {};
    d.size = sizeof d;
    d.version = AGES_TRAJECTORY_PREDICT_DESC_VERSION;
    d.facing = ages_quat{0, 0, 0, 1};
    d.desired_facing = ages_quat{0, 0.70710678f, 0, 0.70710678f};
    d.desired_velocity = ages_vec3{2.0f, 0.0f, 0.0f};
    d.velocity_half_life = 0.2f;
    d.facing_half_life = 0.2f;
    d.sample_count = 40;
    d.sample_dt = 0.1f;
    ages_trajectory_sample s[40];
    CHECK(trajectory_predict(&d, s) == AGES_OK);
    // after one half-life half the facing difference is left
    const float angle = 2.0f * acosf(fabsf(s[1].facing.x * d.desired_facing.x + s[1].facing.y * d.desired_facing.y +
                                           s[1].facing.z * d.desired_facing.z + s[1].facing.w * d.desired_facing.w));
    CHECK(fabsf(angle - 3.14159265f / 4.0f) < 1.0e-3f);
    // the velocity (finite difference) approaches the goal
    CHECK(fabsf((s[39].position.x - s[38].position.x) / 0.1f - 2.0f) < 1.0e-3f);
    CHECK(s[0].time == 0.1f && fabsf(s[39].time - 4.0f) < 1.0e-5f);
    // the position matches a fine integration of the velocity
    float x = 0.0f;
    const float w = 1.67834699f / 0.2f;
    for (int i = 0; i < 100000; ++i) {
        const float t = (float(i) + 0.5f) * 1.0e-5f;
        x += (2.0f - 2.0f * (1.0f + w * t) * expf(-w * t)) * 1.0e-5f;
    }
    CHECK(fabsf(s[9].position.x - x) < 1.0e-3f);
    d.sample_dt = 0.0f;
    CHECK(trajectory_predict(&d, s) == AGES_ERR_INVALID_ARG);
}

}  // namespace

int main()
{
    TestHost th;
    const Host host(&th.api);
    test_kdtree(host);
    test_pca(host);
    test_trajectory();
    CHECK(th.live == 0);
    puts("structures: ok");
    return 0;
}
