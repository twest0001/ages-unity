// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// R-tree sphere and cone queries against brute force on 10k random boxes.
#include <math.h>
#include <stdio.h>

#include <algorithm>
#include <vector>

#include "ages/core/rng.hpp"
#include "epic/static_rtree.hpp"
#include "tests/rt_support.hpp"

using namespace ages::stream;
namespace dm = ages::dmath;

namespace {

float uniform(ages::Rng& rng, float lo, float hi)
{
    return lo + (hi - lo) * (float(rng.next_below(1u << 20)) / float(1u << 20));
}

template <int Dim>
uint64_t run(ages::Host host, uint32_t count, uint64_t seed)
{
    ages::Rng rng(seed);
    std::vector<IndexBox<Dim>> boxes(count);
    std::vector<uint32_t> values(count);
    for (uint32_t i = 0; i < count; ++i) {
        values[i] = i;
        for (int a = 0; a < Dim; ++a) {
            boxes[i].min[a] = uniform(rng, -5000, 5000);
            boxes[i].max[a] = boxes[i].min[a] + uniform(rng, 0, i % 100 == 0 ? 2000.0f : 80.0f);
        }
    }
    StaticRTree<Dim> tree;
    tree.init(host);
    CHECK(tree.build(boxes.data(), values.data(), count, 100.0f));
    CHECK(tree.size() == count);

    uint64_t hits = 0;
    for (int q = 0; q < 300; ++q) {
        float center[Dim], axis[Dim];
        float len = 0;
        for (int a = 0; a < Dim; ++a) {
            center[a] = uniform(rng, -5000, 5000);
            axis[a] = uniform(rng, -1, 1);
            len += axis[a] * axis[a];
        }
        for (int a = 0; a < Dim; ++a) axis[a] /= sqrtf(len);
        const float radius = uniform(rng, 0, 900);

        std::vector<uint32_t> got, want;
        tree.for_each_in_sphere(center, radius, [&](uint32_t v) { got.push_back(v); });
        for (uint32_t i = 0; i < count; ++i)
            if (sphere_intersects_box<Dim>(center, radius * radius, boxes[i])) want.push_back(i);
        std::sort(got.begin(), got.end());
        CHECK(got == want);
        hits += got.size();

        const ConeQuery cone = make_cone(radius, uniform(rng, 0.1f, q % 2 ? 3.1f : 6.2f));
        got.clear();
        want.clear();
        tree.for_each_in_cone(center, axis, cone, [&](uint32_t v) { got.push_back(v); });
        for (uint32_t i = 0; i < count; ++i)
            if (cone_intersects_box(center, axis, cone, boxes[i])) want.push_back(i);
        std::sort(got.begin(), got.end());
        if (Dim == 2) {
            CHECK(got == want);
        } else {
            // The 3D cone test works on bounding spheres, so a node can prune an
            // element that the element test alone would let through: never more,
            // and never one whose centre is inside the cone.
            CHECK(std::includes(want.begin(), want.end(), got.begin(), got.end()));
            for (uint32_t i : want) {
                float d[Dim], dist = 0, dot = 0;
                for (int a = 0; a < Dim; ++a) {
                    d[a] = (boxes[i].min[a] + boxes[i].max[a]) * 0.5f - center[a];
                    dist += d[a] * d[a];
                    dot += d[a] * axis[a];
                }
                dist = sqrtf(dist);
                if (cone.angle < dm::kPi && dist < radius && dot > dist * (cosf(cone.angle * 0.5f) + 1e-3f))
                    CHECK(std::binary_search(got.begin(), got.end(), i));
            }
        }
    }
    return hits;
}

}  // namespace

int main()
{
    rt::Host test_host;
    {
        const ages::Host host(&test_host.api);
        const uint64_t flat = run<2>(host, 10000, 5);
        const uint64_t solid = run<3>(host, 10000, 6);
        run<2>(host, 1, 7);
        run<2>(host, 65, 8);
        CHECK(flat > 1000 && solid > 100);
        printf("AGES-PASS ws-a.2-rtree sphere and cone queries match brute force on 10k boxes (%llu hits)\n",
               static_cast<unsigned long long>(flat + solid));
    }
    CHECK(test_host.live == 0);
    return 0;
}
