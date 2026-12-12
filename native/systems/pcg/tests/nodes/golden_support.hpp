// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the golden node tests: default settings, the golden text builder and
// small point inputs.
#ifndef AGES_PCG_TEST_GOLDEN_SUPPORT_HPP
#define AGES_PCG_TEST_GOLDEN_SUPPORT_HPP

#include <stdio.h>
#include <stdlib.h>

#include "harness.hpp"

namespace pcg_test {

const double kQ = 0.7071067811865476;

template <class T>
T defaults(const Harness& h, int32_t kind)
{
    const NodeKind* k = h.reg.find(kind);
    CHECK(k && k->settings_size == sizeof(T));
    T s;
    memcpy(&s, k->default_settings, sizeof(T));
    return s;
}

struct Golden {
    std::string text;
    void add(const std::string& label, const Harness& h, const Result& r)
    {
        if (!r.ok) fprintf(stderr, "case '%s' failed\n", label.c_str());
        CHECK(r.ok);
        text += "== " + label + "\n" + dump(h, r);
        for (const ages_pcg_diag& d : r.diags) text += "diag " + std::to_string(d.code) + "\n";
    }
    void check(const char* kind)
    {
        golden((std::string("node_") + kind).c_str(), text);
        printf("AGES-PASS pcg.node_%s\n", kind);
        text.clear();
    }
};

inline Point at(double x, double y, double z, double half, float density, int32_t seed)
{
    Point p = default_point();
    p.transform.pos = v3(x, y, z);
    p.bounds_min = v3s(-half);
    p.bounds_max = v3s(half);
    p.density = density;
    p.seed = seed;
    return p;
}

inline PointData* sample_item(Harness& h)
{
    std::vector<Point> list = {at(0, 0, 0, 0.5, 1.0f, 100), at(0.6, 0, 0, 0.75, 0.75f, 137),
                               at(3, 1, 0.5, 0.5, 0.5f, 174), at(-4, 2, -1, 1.0, 0.0f, 248)};
    list[2].transform.rot = Quat{0, 0, kQ, kQ};
    list[3].transform.scale = v3(2, 1, 1);
    PointData* d = h.points(list);
    h.attribute(d, "Weight", {1, 2, 3, 4});
    return d;
}

inline PointData* targets(Harness& h)
{
    std::vector<Point> list = {at(0.5, 0, 0, 0.5, 1.0f, 11), at(3, 1, 0, 1.0, 0.5f, 22)};
    list[1].transform.rot = Quat{0, 0, kQ, kQ};
    list[1].transform.scale = v3(2, 2, 2);
    list[1].color = Vec4{0.5, 0.25, 1, 1};
    PointData* d = h.points(list);
    h.attribute(d, "Weight", {10, 20});
    h.attribute(d, "Height", {7, 8});
    return d;
}

}  // namespace pcg_test

#endif
