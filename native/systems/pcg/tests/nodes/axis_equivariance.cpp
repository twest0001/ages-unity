// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.axis_equivariance: surface sampler -> transform points -> self pruning in a
// Z-up right-handed host and a Y-up left-handed one give the same points, mapped,
// with the same seeds.
#include <stdio.h>

#include "harness.hpp"

using namespace pcg_test;

namespace {

struct Out {
    Vec3 position, scale, bounds_min, bounds_max;
    Quat rotation;
    float density;
    int32_t seed;
};

// Everything canonical goes in; the results are mapped back to canonical.
std::vector<Out> scatter(const ages_space& space)
{
    Harness h(space);
    const Frame f = Frame::from_space(space);
    const auto host = [&](double r, double fw, double u) {
        const Vec3 v = f.to_h(v3(r, fw, u));
        return ages_pcg_dvec3{v.x, v.y, v.z};
    };
    const auto extents = [&](double r, double fw, double u) {
        const Vec3 v = f.scale_to_h(v3(r, fw, u));
        return ages_pcg_dvec3{v.x, v.y, v.z};
    };
    h.set_generator(f.to_h(v3(32, 20, 0)), f.scale_to_h(v3(32, 20, 30)));
    Data* ground = h.heightfield(0, 0, 41, 41, 2, [](double x, double y) { return 0.2 * x - 0.1 * y; });

    ages_pcg_surface_sampler_settings sampler;
    memcpy(&sampler, h.reg.find(AGES_PCG_NODE_SURFACE_SAMPLER)->default_settings, sizeof sampler);
    sampler.points_per_square_meter = 0.5f;
    sampler.point_extents = extents(0.5, 0.75, 0.25);
    const Result a = h.run(AGES_PCG_NODE_SURFACE_SAMPLER, &sampler, {{ground}});
    CHECK(a.ok);

    ages_pcg_transform_points_settings move;
    memcpy(&move, h.reg.find(AGES_PCG_NODE_TRANSFORM_POINTS)->default_settings, sizeof move);
    move.offset_min = host(-0.5, -0.25, 0);
    move.offset_max = host(0.5, 0.25, 0.1);
    move.rotation_min = {-5, 0, -5};  // pitch, yaw, roll: canonical
    move.rotation_max = {5, 360, 5};
    move.scale_min = extents(0.5, 0.75, 1);
    move.scale_max = extents(1.5, 2, 1);
    move.uniform_scale = 0;
    const Result b = h.run(AGES_PCG_NODE_TRANSFORM_POINTS, &move, {{a.out[0][0]}});
    CHECK(b.ok);

    ages_pcg_self_pruning_settings prune;
    memcpy(&prune, h.reg.find(AGES_PCG_NODE_SELF_PRUNING)->default_settings, sizeof prune);
    const Result c = h.run(AGES_PCG_NODE_SELF_PRUNING, &prune, {{b.out[0][0]}});
    CHECK(c.ok);
    CHECK(c.points()->points.size() < b.points()->points.size());

    std::vector<Out> out;
    const PointArray& points = c.points()->points;
    for (uint32_t i = 0; i < points.size(); ++i) {
        const Point p = points.get(i);
        const Xform t = f.to_c(p.transform);
        const Box bounds = f.to_c(Box{p.bounds_min, p.bounds_max});
        out.push_back(Out{t.pos, t.scale, bounds.min, bounds.max, t.rot, p.density, p.seed});
    }
    return out;
}

bool near(Vec3 a, Vec3 b) { return fabs(a.x - b.x) < 1e-6 && fabs(a.y - b.y) < 1e-6 && fabs(a.z - b.z) < 1e-6; }

}  // namespace

int main()
{
    const std::vector<Out> z_up = scatter(z_up_space()), y_up = scatter(y_up_space());
    CHECK(z_up.size() > 200);
    CHECK(z_up.size() == y_up.size());
    for (size_t i = 0; i < z_up.size(); ++i) {
        const Out &a = z_up[i], &b = y_up[i];
        CHECK(a.seed == b.seed);
        CHECK(near(a.position, b.position));
        CHECK(near(a.scale, b.scale));
        CHECK(near(a.bounds_min, b.bounds_min) && near(a.bounds_max, b.bounds_max));
        CHECK(fabs(double(a.density) - double(b.density)) < 1e-6);
        const double dot = a.rotation.x * b.rotation.x + a.rotation.y * b.rotation.y + a.rotation.z * b.rotation.z +
                           a.rotation.w * b.rotation.w;
        CHECK(fabs(fabs(dot) - 1.0) < 1e-6);
    }
    printf("AGES-PASS pcg.axis_equivariance\n");
    return 0;
}
