// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.node_<kind>: golden output of the later nodes on small fixed inputs, with
// default settings and each enum value.
// Rewrite the golden files with AGES_UPDATE_GOLDEN=1 and review the diff.
#include "golden_support.hpp"

using namespace pcg_test;

namespace {

void prefab_spawner()
{
    Golden g;
    Harness h;
    ages_pcg_spawn_entry entries[2] = {};
    entries[0] = {11, 3, 0, {{-1, -1, -1}, {1, 1, 1}}};
    entries[1] = {12, 1, 0, {{-1, -1, -1}, {1, 1, 1}}};
    auto s = defaults<ages_pcg_spawner_settings>(h, AGES_PCG_NODE_PREFAB_SPAWNER);
    s.entries_offset = h.put(entries, sizeof entries);
    s.entry_count = 2;
    const Result r = h.run(AGES_PCG_NODE_PREFAB_SPAWNER, &s, {{sample_item(h)}});
    CHECK(!r.batches.empty() && r.batches[0].kind == AGES_PCG_BATCH_PREFABS);
    g.add("weighted", h, r);
    g.check("prefab_spawner");
}

void difference()
{
    Golden g;
    Harness h;
    PointData* source = sample_item(h);
    PointData* a = h.points({at(0, 0, 0, 0.4, 0.25f, 1), at(3, 1, 0.5, 0.4, 1.0f, 2)});
    PointData* b = h.points({at(0.2, 0, 0, 0.4, 0.5f, 3)});
    h.attribute(a, "Weight", {100, 100});
    auto s = defaults<ages_pcg_difference_settings>(h, AGES_PCG_NODE_DIFFERENCE);
    const char* functions[] = {"minimum", "clamped subtraction", "binary"};
    for (uint32_t f = 0; f <= AGES_PCG_DIFFDENS_BINARY; ++f) {
        s.density_function = f;
        g.add(functions[f], h, h.run(AGES_PCG_NODE_DIFFERENCE, &s, {{source}, {a, b}}));
    }
    s.density_function = AGES_PCG_DIFFDENS_MINIMUM;
    s.keep_zero_density_points = 1;
    s.diff_attributes = 0;
    g.add("keep zero density, no attribute difference", h, h.run(AGES_PCG_NODE_DIFFERENCE, &s, {{source}, {a, b}}));
    s.keep_zero_density_points = 0;
    s.diff_attributes = 1;
    s.mode = AGES_PCG_DIFFMODE_CONTINUOUS;
    const Result lazy = h.run(AGES_PCG_NODE_DIFFERENCE, &s, {{source}, {a, b}});
    CHECK(lazy.out[0].size() == 1 && lazy.out[0][0]->vt->kind == AGES_PCG_DATA_COMPOSITE);
    g.add("continuous", h, lazy);
    Point probe;
    for (const double x : {0.0, 0.6, 3.0, -4.0, 9.0}) {
        Xform query = xform_identity();
        query.pos = v3(x, x > 2 ? 1 : (x < 0 ? 2 : 0), x > 2 ? 0.5 : (x < 0 ? -1 : 0));
        const bool hit = spatial_sample(lazy.out[0][0], query, box(v3s(-0.1), v3s(0.1)), &probe, nullptr);
        g.text += "sample " + num(x) + " " + (hit ? num(probe.density) : std::string("none")) + "\n";
    }
    s.mode = AGES_PCG_DIFFMODE_DISCRETE;
    g.add("discrete", h, h.run(AGES_PCG_NODE_DIFFERENCE, &s, {{source}, {a, b}}));
    const Result alone = h.run(AGES_PCG_NODE_DIFFERENCE, &s, {{source}});
    CHECK(alone.out[0].size() == 1 && alone.out[0][0] == source);
    g.add("nothing to subtract", h, alone);
    g.check("difference");
}

void spline_sampler()
{
    Golden g;
    Harness h;
    SplineData* open = h.spline({v3(0, 0, 0), v3(4, 2, 0), v3(8, 0, 1)}, false);
    SplineData* loop = h.spline({v3(0, 0, 0), v3(4, 0, 0), v3(4, 4, 0), v3(0, 4, 0)}, true, AGES_PCG_INTERP_LINEAR);
    const ages_pcg_spline_sampler_settings base =
        defaults<ages_pcg_spline_sampler_settings>(h, AGES_PCG_NODE_SPLINE_SAMPLER);
    const auto run = [&](const char* label, const ages_pcg_spline_sampler_settings& s, Data* in) {
        g.add(label, h, h.run(AGES_PCG_NODE_SPLINE_SAMPLER, &s, {{in}}));
    };

    run("subdivision, open", base, open);
    run("subdivision, closed", base, loop);
    auto s = base;
    s.compute_flags = 0xFF;
    run("every attribute", s, open);
    s = base;
    s.mode = AGES_PCG_SPLINE_MODE_DISTANCE;
    s.distance_increment = 3;
    run("distance", s, open);
    s.fit_to_curve = 1;
    run("distance fitted", s, open);
    s.max_random_offset_normalized = 1;
    run("distance with random offset", s, open);
    s = base;
    s.mode = AGES_PCG_SPLINE_MODE_NUM_SAMPLES;
    s.num_samples = 4;
    s.start_offset = 1;
    s.end_offset = 1;
    run("number of samples with offsets", s, open);
    s.seeding_mode = AGES_PCG_SPLINE_SEED_FROM_INDEX;
    run("seeds from index", s, open);

    s = base;
    s.num_planar_subdivisions = 2;
    s.num_height_subdivisions = 2;
    s.subdivisions_per_segment = 0;
    s.dimension = AGES_PCG_SPLINE_DIM_ON_HORIZONTAL;
    run("horizontal", s, open);
    s.dimension = AGES_PCG_SPLINE_DIM_ON_VERTICAL;
    run("vertical", s, open);
    s.dimension = AGES_PCG_SPLINE_DIM_ON_VOLUME;
    run("volume", s, open);
    s.fill = AGES_PCG_SPLINE_FILL_EDGES_ONLY;
    run("volume edges", s, open);

    s = base;
    s.dimension = AGES_PCG_SPLINE_DIM_ON_INTERIOR;
    s.interior_sample_spacing = 1;
    s.interior_border_sample_spacing = 1;
    run("interior", s, loop);
    const float falloff[2][2] = {{0, 0}, {1, 1}};
    s.falloff_curve_offset = h.put(falloff, sizeof falloff);
    s.falloff_curve_keys = 2;
    run("interior with falloff", s, loop);
    s.treat_spline_as_polyline = 1;
    s.interior_orientation = AGES_PCG_SPLINE_ORIENT_FOLLOW_CURVATURE;
    run("polyline interior following the curve", s, loop);

    s = base;
    const Result bounded = h.run(AGES_PCG_NODE_SPLINE_SAMPLER, &s, {{open}, {targets(h)}});
    g.add("bounding shape", h, bounded);
    h.set_generator(v3(0, 0, 0), v3(3, 3, 3));
    run("clipped to the generator", base, open);
    s.unbounded = 1;
    run("unbounded", s, open);
    g.check("spline_sampler");
}

void world_raycast()
{
    Golden g;
    Harness h;
    h.ground(-2, 2);  // rays starting right of x = 2 miss
    PointData* in = sample_item(h);
    const ages_pcg_world_raycast_settings base =
        defaults<ages_pcg_world_raycast_settings>(h, AGES_PCG_NODE_WORLD_RAYCAST);
    const auto run = [&](const char* label, const ages_pcg_world_raycast_settings& s) {
        const Result r = h.run(AGES_PCG_NODE_WORLD_RAYCAST, &s, {{in}});
        CHECK(r.queries > 0);
        g.add(label, h, r);
    };

    run("down, infinite", base);
    auto s = base;
    s.keep_original_point_on_miss = 1;
    s.hit_object_name = h.id("Hit");
    run("keep misses, hit object", s);
    s = base;
    s.apply_hit_normal = 0;
    s.override_ray_directions = 1;
    s.ray_direction_sel = h.str("$Position");
    s.raycast_mode = AGES_PCG_RAYMODE_SCALED_VECTOR;
    run("scaled vector from an attribute", s);
    s = base;
    s.raycast_mode = AGES_PCG_RAYMODE_NORMALIZED_WITH_LENGTH;
    s.ray_length = 1.5;
    run("short rays", s);
    s.override_ray_lengths = 1;
    s.ray_length_sel = h.str("Weight");
    run("lengths from an attribute", s);
    s = base;
    s.raycast_mode = AGES_PCG_RAYMODE_SEGMENTS;
    s.end_point_sel = h.str("$BoundsMin");  // ends at (-half, -half, -half)
    h.ground(-0.25);
    run("segments", s);
    h.ground(-2, 2);
    h.set_generator(v3(0, 0, 0), v3(1, 1, 1));  // every hit is below the box
    const Result outside = h.run(AGES_PCG_NODE_WORLD_RAYCAST, &base, {{in}});
    CHECK(outside.out[0].size() == 1 && outside.points()->points.size() == 0);
    s = base;
    s.unbounded = 1;
    run("unbounded", s);
    g.check("world_raycast");
}

}  // namespace

int main()
{
    prefab_spawner();
    difference();
    spline_sampler();
    world_raycast();
    return 0;
}
