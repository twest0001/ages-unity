// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.node_<kind>: golden output of the spatial operations, the volume and mesh
// samplers, the ray hit surface and the point modifiers on small fixed inputs,
// with default settings and each enum value.
// Rewrite the golden files with AGES_UPDATE_GOLDEN=1 and review the diff.
#include "golden_support.hpp"

using namespace pcg_test;

namespace {

void set_color(PointData* d, uint32_t i, Vec4 color)
{
    Point p = d->points.get(i);
    p.color = color;
    CHECK(d->points.set(i, p));
}

void set_rotation(PointData* d, uint32_t i, Quat rotation)
{
    Point p = d->points.get(i);
    p.transform.rot = rotation;
    CHECK(d->points.set(i, p));
}

PointData* cloud(Harness& h)
{
    PointData* d = h.points({at(0, 0, 0, 0.5, 0.5f, 31), at(2, 0, 0, 0.5, 1.0f, 32)});
    set_color(d, 0, Vec4{1, 0.5, 0.5, 1});
    h.attribute(d, "Weight", {1, 2});
    h.attribute(d, "Left", {3, 4});
    h.tag(d, "cloud");
    return d;
}

PointData* other(Harness& h)
{
    PointData* d = h.points({at(0.25, 0, 0.25, 0.5, 0.75f, 41), at(6, 0, 0, 0.5, 1.0f, 42)});
    set_color(d, 0, Vec4{0.5, 0.5, 1, 0.5});
    h.attribute(d, "Weight", {10, 20});
    h.attribute(d, "Right", {5, 6});
    h.tag(d, "other");
    return d;
}

template <class T>
void add_run(Golden& g, Harness& h, const char* label, int32_t kind, const T& s, const Inputs& in)
{
    g.add(label, h, h.run(kind, &s, in));
}

void union_node()
{
    Golden g;
    Harness h;
    PointData* a = cloud(h);
    PointData* b = other(h);
    auto s = defaults<ages_pcg_union_settings>(h, AGES_PCG_NODE_UNION);
    add_run(g, h, "default", AGES_PCG_NODE_UNION, s, {{a, b}});
    s.type = AGES_PCG_UNION_RIGHT_TO_LEFT;
    add_run(g, h, "right to left", AGES_PCG_NODE_UNION, s, {{a, b}});
    s.type = AGES_PCG_UNION_KEEP_ALL;
    add_run(g, h, "keep all", AGES_PCG_NODE_UNION, s, {{a, b}});
    s = defaults<ages_pcg_union_settings>(h, AGES_PCG_NODE_UNION);
    s.density_function = AGES_PCG_UNIONDENS_CLAMPED_ADDITION;
    add_run(g, h, "clamped addition", AGES_PCG_NODE_UNION, s, {{a, b}});
    s.density_function = AGES_PCG_UNIONDENS_BINARY;
    add_run(g, h, "binary", AGES_PCG_NODE_UNION, s, {{a, b}});
    const Result alone = h.run(AGES_PCG_NODE_UNION, &s, {{a}});
    CHECK(alone.out[0].size() == 1 && alone.out[0][0] == a);
    g.add("single input", h, alone);
    g.check("union");
}

void intersection()
{
    Golden g;
    Harness h;
    PointData* a = cloud(h);
    PointData* b = other(h);
    auto s = defaults<ages_pcg_intersection_settings>(h, AGES_PCG_NODE_INTERSECTION);
    add_run(g, h, "default", AGES_PCG_NODE_INTERSECTION, s, {{a, b}});
    s.density_function = AGES_PCG_INTERDENS_MINIMUM;
    add_run(g, h, "minimum", AGES_PCG_NODE_INTERSECTION, s, {{a, b}});
    s.keep_zero_density_points = 1;
    add_run(g, h, "keep zero density", AGES_PCG_NODE_INTERSECTION, s, {{a, b}});
    s.keep_zero_density_points = 0;
    add_run(g, h, "with a volume", AGES_PCG_NODE_INTERSECTION, s, {{h.volume(v3(0, 0, 0), v3(1, 1, 1)), a}});
    g.check("intersection");
}

void projection()
{
    Golden g;
    Harness h;
    PointData* a = h.points({at(0, 0, 3, 0.5, 0.5f, 31), at(2, 1, 3, 0.5, 1.0f, 32)});
    set_color(a, 0, Vec4{1, 0.5, 0.5, 1});
    set_color(a, 1, Vec4{0.25, 0.5, 1, 1});
    h.attribute(a, "Weight", {1, 2});
    h.tag(a, "source");
    Data* ground = h.heightfield(-4, -4, 9, 9, 1, [](double x, double) { return 0.5 * x; });
    h.tag(ground, "ground");
    const auto base = defaults<ages_pcg_projection_settings>(h, AGES_PCG_NODE_PROJECTION);
    const auto run = [&](const char* label, const ages_pcg_projection_settings& s, Data* target) {
        add_run(g, h, label, AGES_PCG_NODE_PROJECTION, s, {{a}, {target}});
    };
    run("default", base, ground);
    auto s = base;
    s.project_positions = 0;
    run("keep positions", s, ground);
    s = base;
    s.project_rotations = 0;
    s.project_scales = 1;
    run("scales, no rotation", s, ground);

    PointData* target = h.points({at(0, 0, 2, 1.5, 0.75f, 41), at(2, 1, 2, 1.5, 0.5f, 42)});
    set_color(target, 0, Vec4{0.5, 0.5, 1, 0.5});
    set_color(target, 1, Vec4{0.5, 0.25, 0.5, 1});
    h.attribute(target, "Weight", {10, 20});
    h.attribute(target, "Extra", {5, 6});
    h.tag(target, "target");
    const char* blends[] = {"source colour", "target colour", "add colour", "subtract colour", "multiply colour"};
    for (uint32_t b = 0; b <= AGES_PCG_COLORBLEND_MULTIPLY; ++b) {
        s = base;
        s.color_blend = b;
        run(blends[b], s, target);
    }
    const char* merges[] = {"min", "max", "sub", "add", "mul", "div", "source value", "target value"};
    for (uint32_t m = 0; m <= AGES_PCG_MDOP_TARGET_VALUE; ++m) {
        s = base;
        s.attribute_merge = m;
        run(merges[m], s, target);
    }
    s = base;
    s.attribute_list = h.str("Extra");
    run("exclude Extra", s, target);
    s.attribute_mode = AGES_PCG_ATTRLIST_INCLUDE;
    run("include Extra", s, target);
    s = base;
    s.tag_merge = AGES_PCG_TAGMERGE_TARGET;
    run("target tags", s, target);
    s.tag_merge = AGES_PCG_TAGMERGE_BOTH;
    run("both tags", s, target);
    s = base;
    s.keep_zero_density_points = 1;
    s.force_collapse_to_point = 1;
    run("keep zero density, collapsed", s, h.points({at(0, 0, 0, 0.5, 0.0f, 51)}));
    g.check("projection");
}

void volume_sampler()
{
    Golden g;
    Harness h;
    Data* box = h.volume(v3(0, 0, 0), v3(1, 1, 0.5), 0.5f);
    auto s = defaults<ages_pcg_volume_sampler_settings>(h, AGES_PCG_NODE_VOLUME_SAMPLER);
    add_run(g, h, "default", AGES_PCG_NODE_VOLUME_SAMPLER, s, {{box}});
    s.voxel_size = {0.5, 2, 1};
    s.point_steepness = 0.25f;
    add_run(g, h, "uneven voxels", AGES_PCG_NODE_VOLUME_SAMPLER, s, {{box}});
    s = defaults<ages_pcg_volume_sampler_settings>(h, AGES_PCG_NODE_VOLUME_SAMPLER);
    add_run(g, h, "bounding shape", AGES_PCG_NODE_VOLUME_SAMPLER, s,
            {{box}, {h.volume(v3(1, 0, 0), v3(0.75, 0.25, 0.25))}});
    h.set_generator(v3(0, 0, 0), v3(0.5, 3, 3));
    add_run(g, h, "clipped to the generator", AGES_PCG_NODE_VOLUME_SAMPLER, s, {{box}});
    s.unbounded = 1;
    add_run(g, h, "unbounded", AGES_PCG_NODE_VOLUME_SAMPLER, s, {{box}});
    g.check("volume_sampler");
}

void mesh_sampler()
{
    Golden g;
    Harness h;
    // Two triangles, clockwise seen from above (the host's front face).
    const std::vector<ages_vec3> positions = {{0, 0, 0}, {2, 0, 0}, {0, 2, 0}, {2, 2, 1}};
    const std::vector<uint32_t> indices = {0, 2, 1, 1, 2, 3};
    const std::vector<Vec4> colors = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 1, 1, 0}};
    const std::vector<Vec2> uvs = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    Data* mesh = h.mesh(positions, indices, colors, uvs);
    const auto base = defaults<ages_pcg_mesh_sampler_settings>(h, AGES_PCG_NODE_MESH_SAMPLER);
    const char* methods[] = {"one per triangle", "one per vertex"};
    for (uint32_t m = 0; m <= AGES_PCG_MESHSAMPLE_ONE_PER_VERTEX; ++m) {
        auto s = base;
        s.method = m;
        add_run(g, h, methods[m], AGES_PCG_NODE_MESH_SAMPLER, s, {{mesh}});
        s.flags = AGES_PCG_MESHSAMPLE_COLOR_AS_DENSITY | AGES_PCG_MESHSAMPLE_EXTRACT_UV |
                  AGES_PCG_MESHSAMPLE_TRIANGLE_IDS;
        s.color_channel = 1;
        add_run(g, h, "attributes", AGES_PCG_NODE_MESH_SAMPLER, s, {{mesh}});
    }
    add_run(g, h, "no colours or uvs", AGES_PCG_NODE_MESH_SAMPLER, base, {{h.mesh(positions, indices)}});
    g.check("mesh_sampler");
}

void world_ray_hit()
{
    Golden g;
    Harness h;
    h.ground(0);
    auto s = defaults<ages_pcg_world_ray_hit_settings>(h, AGES_PCG_NODE_WORLD_RAY_HIT);
    add_run(g, h, "default", AGES_PCG_NODE_WORLD_RAY_HIT, s, {});
    s.ray_direction = {0, 1, -1};
    s.ray_length = 500;
    s.layer_mask = 5;
    s.query_flags = AGES_PCG_QUERY_IGNORE_BACKFACES;
    h.set_generator(v3(1, 2, 3), v3(4, 5, 6));
    add_run(g, h, "slanted, short", AGES_PCG_NODE_WORLD_RAY_HIT, s, {});
    g.check("world_ray_hit");
}

PointData* spread(Harness& h)
{
    PointData* d = sample_item(h);
    set_rotation(d, 1, Quat{kQ, 0, 0, kQ});  // up tips over to forward
    set_rotation(d, 2, Quat{1, 0, 0, 0});    // upside down
    return d;
}

void density_remap()
{
    Golden g;
    Harness h;
    PointData* in = sample_item(h);
    auto s = defaults<ages_pcg_density_remap_settings>(h, AGES_PCG_NODE_DENSITY_REMAP);
    add_run(g, h, "default", AGES_PCG_NODE_DENSITY_REMAP, s, {{in}});
    s.in_range_min = 0.4f;
    s.in_range_max = 0.8f;
    s.out_range_min = 1;
    s.out_range_max = 0.5f;
    add_run(g, h, "reversed output", AGES_PCG_NODE_DENSITY_REMAP, s, {{in}});
    s.exclude_values_outside_input_range = 1;
    add_run(g, h, "outside excluded", AGES_PCG_NODE_DENSITY_REMAP, s, {{in}});
    s.in_range_min = s.in_range_max = 0.75f;
    add_run(g, h, "empty input range", AGES_PCG_NODE_DENSITY_REMAP, s, {{in}});
    g.check("density_remap");
}

void bounds_modifier()
{
    Golden g;
    Harness h;
    PointData* in = sample_item(h);
    auto s = defaults<ages_pcg_bounds_modifier_settings>(h, AGES_PCG_NODE_BOUNDS_MODIFIER);
    add_run(g, h, "default", AGES_PCG_NODE_BOUNDS_MODIFIER, s, {{in}});
    s.bounds_min = {-60, -10, 0};
    s.bounds_max = {60, 20, 200};
    const char* modes[] = {"set", "intersect", "include", "translate", "scale"};
    for (uint32_t m = 0; m <= AGES_PCG_BOUNDSMOD_SCALE; ++m) {
        s.mode = m;
        add_run(g, h, modes[m], AGES_PCG_NODE_BOUNDS_MODIFIER, s, {{in}});
    }
    s.affect_steepness = 1;
    s.steepness = 0.25f;
    add_run(g, h, "steepness", AGES_PCG_NODE_BOUNDS_MODIFIER, s, {{in}});
    g.check("bounds_modifier");
}

void extents_modifier()
{
    Golden g;
    Harness h;
    PointData* in = sample_item(h);
    auto s = defaults<ages_pcg_extents_modifier_settings>(h, AGES_PCG_NODE_EXTENTS_MODIFIER);
    add_run(g, h, "default", AGES_PCG_NODE_EXTENTS_MODIFIER, s, {{in}});
    s.extents = {60, 80, 40};
    const char* modes[] = {"set", "minimum", "maximum", "add", "multiply"};
    for (uint32_t m = 0; m <= AGES_PCG_EXTMOD_MULTIPLY; ++m) {
        s.mode = m;
        add_run(g, h, modes[m], AGES_PCG_NODE_EXTENTS_MODIFIER, s, {{in}});
    }
    g.check("extents_modifier");
}

void normal_to_density()
{
    Golden g;
    Harness h;
    PointData* in = spread(h);
    auto s = defaults<ages_pcg_normal_to_density_settings>(h, AGES_PCG_NODE_NORMAL_TO_DENSITY);
    add_run(g, h, "default", AGES_PCG_NODE_NORMAL_TO_DENSITY, s, {{in}});
    s.offset = 0.25;
    s.strength = 2;
    const char* modes[] = {"set", "minimum", "maximum", "add", "subtract", "multiply", "divide"};
    for (uint32_t m = 0; m <= AGES_PCG_N2D_DIVIDE; ++m) {
        s.density_mode = m;
        add_run(g, h, modes[m], AGES_PCG_NODE_NORMAL_TO_DENSITY, s, {{in}});
    }
    s = defaults<ages_pcg_normal_to_density_settings>(h, AGES_PCG_NODE_NORMAL_TO_DENSITY);
    s.normal = {0, 1, 0};
    add_run(g, h, "towards forward", AGES_PCG_NODE_NORMAL_TO_DENSITY, s, {{in}});
    g.check("normal_to_density");
}

void select_points()
{
    Golden g;
    Harness h;
    std::vector<Point> list;
    for (int i = 0; i < 20; ++i) list.push_back(at(i, 0, 0, 0.5, i % 5 ? 1.0f : 0.0f, 1000 + 17 * i));
    PointData* in = h.points(list);
    auto s = defaults<ages_pcg_select_points_settings>(h, AGES_PCG_NODE_SELECT_POINTS);
    add_run(g, h, "default", AGES_PCG_NODE_SELECT_POINTS, s, {{in}});
    s.ratio = 0.5f;
    add_run(g, h, "half", AGES_PCG_NODE_SELECT_POINTS, s, {{in}});
    s.keep_zero_density_points = 1;
    add_run(g, h, "half, zero density kept", AGES_PCG_NODE_SELECT_POINTS, s, {{in}});
    g.check("select_points");
}

void seeds()
{
    Golden g;
    Harness h;
    PointData* in = sample_item(h);
    add_run(g, h, "default", AGES_PCG_NODE_MUTATE_SEED, 0, {{in}});
    h.node_seed = 999;
    add_run(g, h, "another node seed", AGES_PCG_NODE_MUTATE_SEED, 0, {{in}});
    g.check("mutate_seed");

    h.node_seed = 12345;
    auto s = defaults<ages_pcg_generate_seed_settings>(h, AGES_PCG_NODE_GENERATE_SEED);
    add_run(g, h, "random stream", AGES_PCG_NODE_GENERATE_SEED, s, {{in, sample_item(h)}});
    s.reset_seed_per_input = 0;
    add_run(g, h, "one stream for all inputs", AGES_PCG_NODE_GENERATE_SEED, s, {{in, sample_item(h)}});
    s.reset_seed_per_input = 1;
    s.source = AGES_PCG_SEEDSRC_HASH_ATTRIBUTE;
    s.seed_source_sel = h.str("Weight");
    add_run(g, h, "hash of an attribute", AGES_PCG_NODE_GENERATE_SEED, s, {{in}});
    s.source = AGES_PCG_SEEDSRC_HASH_STRING;
    s.source_string = h.str("forest");
    s.output_sel = h.str("Made");
    add_run(g, h, "hash of a string, to an attribute", AGES_PCG_NODE_GENERATE_SEED, s, {{in}});
    g.check("generate_seed");
}

void attribute_noise()
{
    Golden g;
    Harness h;
    PointData* in = sample_item(h);
    const auto base = defaults<ages_pcg_attribute_noise_settings>(h, AGES_PCG_NODE_ATTRIBUTE_NOISE);
    add_run(g, h, "default", AGES_PCG_NODE_ATTRIBUTE_NOISE, base, {{in}});
    auto s = base;
    s.noise_min = 0.25f;
    s.noise_max = 0.75f;
    const char* modes[] = {"set", "minimum", "maximum", "add", "multiply"};
    for (uint32_t m = 0; m <= AGES_PCG_ANOISE_MULTIPLY; ++m) {
        s.mode = m;
        add_run(g, h, modes[m], AGES_PCG_NODE_ATTRIBUTE_NOISE, s, {{in}});
    }
    s.mode = AGES_PCG_ANOISE_ADD;
    s.invert_source = 1;
    s.clamp_result = 1;
    add_run(g, h, "inverted and clamped", AGES_PCG_NODE_ATTRIBUTE_NOISE, s, {{in}});
    s = base;
    s.input_sel = h.str("Weight");
    s.output_sel = h.str("Noisy");
    add_run(g, h, "an attribute", AGES_PCG_NODE_ATTRIBUTE_NOISE, s, {{in}});
    s.has_custom_seed_source = 1;
    s.custom_seed_sel = h.str("Weight");
    add_run(g, h, "seeded by an attribute", AGES_PCG_NODE_ATTRIBUTE_NOISE, s, {{in}});
    g.check("attribute_noise");
}

void copy_points()
{
    Golden g;
    Harness h;
    PointData* source = h.points({at(0, 0, 0, 0.5, 0.5f, 1), at(1, 0, 0, 0.5, 1.0f, 2)});
    set_rotation(source, 1, Quat{0, 0, kQ, kQ});
    set_color(source, 0, Vec4{0.5, 1, 0.5, 1});
    h.attribute(source, "Weight", {1, 2});
    h.attribute(source, "Left", {3, 4});
    h.tag(source, "source");
    PointData* to = targets(h);
    h.tag(to, "target");
    const auto base = defaults<ages_pcg_copy_points_settings>(h, AGES_PCG_NODE_COPY_POINTS);
    const auto run = [&](const char* label, const ages_pcg_copy_points_settings& s) {
        add_run(g, h, label, AGES_PCG_NODE_COPY_POINTS, s, {{source}, {to}});
    };
    run("default", base);
    const char* inherit[] = {"relative", "source", "target"};
    for (uint32_t i = 0; i <= AGES_PCG_INHERIT_TARGET; ++i) {
        auto s = base;
        s.rotation_inheritance = s.scale_inheritance = s.color_inheritance = s.seed_inheritance = i;
        run(inherit[i], s);
    }
    auto s = base;  // the position flags apply to source inheritance only
    s.rotation_inheritance = s.scale_inheritance = AGES_PCG_INHERIT_SOURCE;
    s.apply_target_rotation_to_positions = 0;
    s.apply_target_scale_to_positions = 0;
    run("positions not turned or scaled", s);
    const char* attributes[] = {"source first", "target first", "source only", "target only", "no attributes"};
    for (uint32_t i = 0; i <= AGES_PCG_ATTRINHERIT_NONE; ++i) {
        s = base;
        s.attribute_inheritance = i;
        run(attributes[i], s);
    }
    s = base;
    s.tag_inheritance = AGES_PCG_TAGINHERIT_SOURCE;
    run("source tags", s);
    s.tag_inheritance = AGES_PCG_TAGINHERIT_TARGET;
    run("target tags", s);
    PointData* second = h.points({at(0, 1, 0, 0.5, 1.0f, 3)});
    s = base;
    add_run(g, h, "every source on every target", AGES_PCG_NODE_COPY_POINTS, s, {{source, second}, {to}});
    s.copy_each_source_on_every_target = 0;
    add_run(g, h, "sources matched to targets", AGES_PCG_NODE_COPY_POINTS, s, {{source, second}, {to, targets(h)}});
    s = base;
    s.match_based_on_attribute = 1;
    s.match_attribute = h.id("Kind");
    PointData* kinds = targets(h);
    h.attribute(kinds, "Kind", {2, 1});
    h.attribute(source, "Kind", {1, 1});
    h.attribute(second, "Kind", {2});
    add_run(g, h, "matched by attribute", AGES_PCG_NODE_COPY_POINTS, s, {{source, second}, {kinds}});
    g.check("copy_points");
}

void distance()
{
    Golden g;
    Harness h;
    PointData* source = sample_item(h);
    PointData* to = targets(h);
    const auto base = defaults<ages_pcg_distance_settings>(h, AGES_PCG_NODE_DISTANCE);
    const auto run = [&](const char* label, const ages_pcg_distance_settings& s) {
        add_run(g, h, label, AGES_PCG_NODE_DISTANCE, s, {{source}, {to}});
    };
    run("default", base);
    const char* shapes[] = {"sphere bounds", "box bounds", "centre"};
    for (uint32_t i = 0; i <= AGES_PCG_DISTSHAPE_CENTER; ++i) {
        auto s = base;
        s.source_shape = s.target_shape = i;
        run(shapes[i], s);
    }
    auto s = base;
    s.output_distance_vector = 1;
    run("vector", s);
    s = base;
    s.set_density = 1;
    s.maximum_distance = 200;
    run("density from distance", s);
    s.output_to_attribute = 0;
    run("density only", s);
    s = base;
    s.check_source_against_respective_target = 1;
    run("respective targets", s);
    g.check("distance");
}

}  // namespace

int main()
{
    union_node();
    intersection();
    projection();
    volume_sampler();
    mesh_sampler();
    world_ray_hit();
    density_remap();
    bounds_modifier();
    extents_modifier();
    normal_to_density();
    select_points();
    seeds();
    attribute_noise();
    copy_points();
    distance();
    return 0;
}
