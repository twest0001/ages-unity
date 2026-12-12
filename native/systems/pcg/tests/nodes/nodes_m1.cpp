// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.node_<kind>: golden output of every first-milestone node on small fixed
// inputs, with its default settings and each enum value.
// Rewrite the golden files with AGES_UPDATE_GOLDEN=1 and review the diff.
#include <stdio.h>
#include <stdlib.h>

#include "harness.hpp"

using namespace pcg_test;

namespace {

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

// Five points with different sizes, densities, colours and orientations.
std::vector<Point> sample_points()
{
    std::vector<Point> list;
    const Vec3 at[5] = {v3(0, 0, 0), v3(0.6, 0, 0), v3(3, 1, 0.5), v3(3.2, 1.1, 0.5), v3(-4, 2, -1)};
    const double half[5] = {0.5, 0.75, 0.5, 0.5, 1.0};
    const float density[5] = {1.0f, 0.75f, 0.5f, 0.25f, 0.0f};
    for (int i = 0; i < 5; ++i) {
        Point p = default_point();
        p.transform.pos = at[i];
        if (i == 2) p.transform.rot = Quat{0, 0, kQ, kQ};
        if (i == 4) p.transform.scale = v3(2, 1, 1);
        p.bounds_min = v3s(-half[i]);
        p.bounds_max = v3s(half[i]);
        p.density = density[i];
        p.color = Vec4{i / 4.0, 1.0 - i / 4.0, 0.5, 1.0};
        p.steepness = 0.5f;
        p.seed = 100 + i * 37;
        list.push_back(p);
    }
    return list;
}

PointData* sample_item(Harness& h)
{
    PointData* d = h.points(sample_points());
    h.attribute(d, "Weight", {1, 2, 3, 4, 5});
    return d;
}

struct Golden {
    std::string text;
    void add(const std::string& label, const Harness& h, const Result& r)
    {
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

std::string bounds(const Data* d)
{
    const Box b = spatial_bounds(d);
    return "bounds " + num(b.min) + " " + num(b.max) + "\n";
}

void input_output_reroute()
{
    Golden g;
    {
        Harness h;
        h.set_generator(v3(10, 20, 0), v3(8, 4, 2));
        Result r = h.run(AGES_PCG_NODE_INPUT, nullptr);
        g.add("generator box", h, r);
        g.text += bounds(r.out[0][0]);
        h.set_cell(1, 0, 8);
        h.set_generator(v3(10, 4, 0), v3(8, 4, 2));
        h.set_cell(1, 0, 8);
        r = h.run(AGES_PCG_NODE_INPUT, nullptr);
        g.add("generator box in a cell", h, r);
        g.text += bounds(r.out[0][0]);
    }
    g.check("input");
    {
        Harness h;
        const Result r = h.run(AGES_PCG_NODE_OUTPUT, nullptr, {{sample_item(h)}});
        CHECK(r.ok);
        g.add("no outputs", h, r);
    }
    g.check("output");
    {
        Harness h;
        PointData* in = sample_item(h);
        const Result r = h.run(AGES_PCG_NODE_REROUTE, nullptr, {{in}});
        CHECK(r.out[0].size() == 1 && r.out[0][0] == in);
        g.add("passes through", h, r);
    }
    g.check("reroute");
}

void get_sources_and_param()
{
    Golden g;
    {
        Harness h;
        PointData* a = h.points({sample_points()[0]});
        PointData* b = h.points({sample_points()[2], sample_points()[3]});
        Data* terrain = h.heightfield(0, 0, 3, 3, 2, [](double x, double y) { return x + 2 * y; });
        h.sources = {{1, AGES_PCG_SOURCE_POINTS, 0, a},
                     {2, AGES_PCG_SOURCE_HEIGHTFIELD, 0, terrain},
                     {3, AGES_PCG_SOURCE_POINTS, 0, b}};
        auto s = defaults<ages_pcg_get_sources_settings>(h, AGES_PCG_NODE_GET_SOURCES);
        g.add("default", h, h.run(AGES_PCG_NODE_GET_SOURCES, &s));
        s.kind_mask = AGES_PCG_DATA_POINT;
        s.output_mode = AGES_PCG_GETSRC_MERGE_POINTS;
        g.add("merge points", h, h.run(AGES_PCG_NODE_GET_SOURCES, &s));
        s.output_mode = AGES_PCG_GETSRC_PER_SOURCE;
        g.add("points per source", h, h.run(AGES_PCG_NODE_GET_SOURCES, &s));
        s.kind_mask = AGES_PCG_DATA_SURFACE;
        const Result r = h.run(AGES_PCG_NODE_GET_SOURCES, &s);
        g.add("surfaces", h, r);
        for (const Data* d : r.out[0]) g.text += bounds(d);
    }
    g.check("get_sources");
    {
        Harness h;
        const double scalar = 2.5, vector[3] = {1, 2, 3};
        const int32_t count = 42;
        h.params = {{h.id("Radius"), AGES_PCG_ATTR_F64, &scalar},
                    {h.id("Offset"), AGES_PCG_ATTR_VEC3, vector},
                    {h.id("Count"), AGES_PCG_ATTR_I32, &count}};
        auto s = defaults<ages_pcg_get_param_settings>(h, AGES_PCG_NODE_GET_PARAM);
        s.param_name = h.id("Radius");
        g.add("scalar", h, h.run(AGES_PCG_NODE_GET_PARAM, &s));
        s.param_name = h.id("Offset");
        s.output_name = h.id("Shift");
        g.add("vector, renamed", h, h.run(AGES_PCG_NODE_GET_PARAM, &s));
        s.param_name = h.id("Count");
        s.output_name = 0;
        g.add("integer", h, h.run(AGES_PCG_NODE_GET_PARAM, &s));
        s.param_name = h.id("Missing");
        g.add("missing", h, h.run(AGES_PCG_NODE_GET_PARAM, &s));
    }
    g.check("get_param");
}

void create_points()
{
    Golden g;
    Harness h;
    h.set_generator(v3(10, 20, 0), v3(3, 3, 3));
    auto s = defaults<ages_pcg_create_points_settings>(h, AGES_PCG_NODE_CREATE_POINTS);
    g.add("default (no points)", h, h.run(AGES_PCG_NODE_CREATE_POINTS, &s));
    ages_pcg_point list[2] = {};
    for (int i = 0; i < 2; ++i) {
        list[i].transform = {{0, 0, 0, 1}, {1.0 + 9 * i, 2, 0}, {1, 1, 1}};
        list[i].density = 0.5f + 0.5f * float(i);
        list[i].bounds_min = {-1, -1, -1};
        list[i].bounds_max = {1, 1, 1};
        for (double& c : list[i].color) c = 1.0;
        list[i].steepness = 0.5f;
        list[i].seed = i ? 77 : 0;
    }
    s.points_offset = h.put(list, sizeof list);
    s.point_count = 2;
    g.add("world", h, h.run(AGES_PCG_NODE_CREATE_POINTS, &s));
    s.coordinate_space = AGES_PCG_SPACE_GENERATOR;
    g.add("generator", h, h.run(AGES_PCG_NODE_CREATE_POINTS, &s));
    s.cull_outside_volume = 1;
    g.add("generator, culled", h, h.run(AGES_PCG_NODE_CREATE_POINTS, &s));
    s.cull_outside_volume = 0;
    s.coordinate_space = AGES_PCG_SPACE_CELL;
    h.set_cell(1, 2, 8);
    g.add("cell", h, h.run(AGES_PCG_NODE_CREATE_POINTS, &s));
    g.check("create_points");
}

void create_points_grid()
{
    Golden g;
    Harness h;
    auto s = defaults<ages_pcg_create_points_grid_settings>(h, AGES_PCG_NODE_CREATE_POINTS_GRID);
    Result r = h.run(AGES_PCG_NODE_CREATE_POINTS_GRID, &s);
    CHECK(r.points()->points.size() == 100);  // 10 x 10 x 1 cells of 1 unit
    s.grid_extents = {1, 1, 0.5};
    g.add("small default", h, h.run(AGES_PCG_NODE_CREATE_POINTS_GRID, &s));
    s.point_position = AGES_PCG_POINTPOS_CELL_CORNERS;
    s.set_points_bounds = 0;
    s.point_steepness = 1.0f;
    g.add("corners, default bounds", h, h.run(AGES_PCG_NODE_CREATE_POINTS_GRID, &s));
    s = defaults<ages_pcg_create_points_grid_settings>(h, AGES_PCG_NODE_CREATE_POINTS_GRID);
    s.grid_extents = {1.7, 1, 0.5};
    s.coordinate_space = AGES_PCG_SPACE_GENERATOR;
    s.cull_outside_volume = 1;
    h.set_generator(v3(10, 0, 0), v3(1, 1, 1));
    g.add("generator, culled", h, h.run(AGES_PCG_NODE_CREATE_POINTS_GRID, &s));
    s.coordinate_space = AGES_PCG_SPACE_CELL;
    s.cull_outside_volume = 0;
    h.set_cell(2, 0, 4);
    g.add("cell", h, h.run(AGES_PCG_NODE_CREATE_POINTS_GRID, &s));
    g.check("create_points_grid");
}

void merge()
{
    Golden g;
    Harness h;
    PointData* a = sample_item(h);
    PointData* b = h.points({sample_points()[4], sample_points()[0]});
    h.attribute(b, "Height", {7, 8});
    auto s = defaults<ages_pcg_merge_settings>(h, AGES_PCG_NODE_MERGE);
    g.add("default", h, h.run(AGES_PCG_NODE_MERGE, &s, {{a, b}}));
    s.merge_attributes = 0;
    g.add("no attributes", h, h.run(AGES_PCG_NODE_MERGE, &s, {{a, b}}));
    g.add("one input keeps its attributes", h, h.run(AGES_PCG_NODE_MERGE, &s, {{h.points({}), b}}));
    g.add("nothing", h, h.run(AGES_PCG_NODE_MERGE, &s, {{}}));
    g.check("merge");
}

void surface_sampler()
{
    Golden g;
    Harness h;
    h.set_generator(v3(4, 4, 0), v3(4, 4, 20));
    Data* terrain = h.heightfield(0, 0, 5, 5, 2, [](double x, double y) { return 0.5 * x + 0.25 * y; });
    auto s = defaults<ages_pcg_surface_sampler_settings>(h, AGES_PCG_NODE_SURFACE_SAMPLER);
    s.points_per_square_meter = 0.25f;
    g.add("default extents", h, h.run(AGES_PCG_NODE_SURFACE_SAMPLER, &s, {{terrain}}));
    s.apply_density_to_points = 0;
    s.looseness = 0.0f;
    s.point_steepness = 0.5f;
    g.add("no density, regular", h, h.run(AGES_PCG_NODE_SURFACE_SAMPLER, &s, {{terrain}}));
    s.use_legacy_grid = 1;
    g.add("legacy grid", h, h.run(AGES_PCG_NODE_SURFACE_SAMPLER, &s, {{terrain}}));
    s.use_legacy_grid = 0;
    // A volume over a quarter of the terrain bounds the samples.
    h.set_generator(v3(2, 2, 0), v3(2, 2, 20));
    Result shape = h.run(AGES_PCG_NODE_INPUT, nullptr);
    h.set_generator(v3(4, 4, 0), v3(4, 4, 20));
    g.add("bounding shape", h, h.run(AGES_PCG_NODE_SURFACE_SAMPLER, &s, {{terrain}, {shape.out[0][0]}}));
    s.unbounded = 1;
    h.set_generator(v3(1, 1, 0), v3(1, 1, 20));
    g.add("unbounded", h, h.run(AGES_PCG_NODE_SURFACE_SAMPLER, &s, {{terrain}}));
    s.unbounded = 0;
    s.keep_zero_density_points = 1;
    h.set_generator(v3(4, 4, 0), v3(4, 4, 20));
    h.set_cell(0, 0, 4);
    g.add("one cell", h, h.run(AGES_PCG_NODE_SURFACE_SAMPLER, &s, {{terrain}}));
    g.check("surface_sampler");
}

void transform_points()
{
    Golden g;
    Harness h;
    PointData* in = sample_item(h);
    auto s = defaults<ages_pcg_transform_points_settings>(h, AGES_PCG_NODE_TRANSFORM_POINTS);
    g.add("default", h, h.run(AGES_PCG_NODE_TRANSFORM_POINTS, &s, {{in}}));
    s.offset_min = {-1, 0, 0};
    s.offset_max = {1, 0.5, 0};
    s.rotation_min = {0, -180, 0};
    s.rotation_max = {0, 180, 0};
    s.scale_min = {0.5, 0.5, 0.5};
    s.scale_max = {2, 3, 4};
    g.add("random, uniform scale", h, h.run(AGES_PCG_NODE_TRANSFORM_POINTS, &s, {{in}}));
    s.uniform_scale = 0;
    s.recompute_seed = 1;
    g.add("per-axis scale, new seeds", h, h.run(AGES_PCG_NODE_TRANSFORM_POINTS, &s, {{in}}));
    s.recompute_seed = 0;
    s.absolute_offset = s.absolute_rotation = s.absolute_scale = 1;
    g.add("absolute", h, h.run(AGES_PCG_NODE_TRANSFORM_POINTS, &s, {{in}}));
    s.absolute_offset = s.absolute_rotation = s.absolute_scale = 0;
    s.apply_to_attribute = 1;
    s.attribute_name = h.id("Pivot");
    g.add("missing attribute passes through", h, h.run(AGES_PCG_NODE_TRANSFORM_POINTS, &s, {{in}}));
    const int32_t pivot = in->elements.create(s.attribute_name, AGES_PCG_ATTR_TRANSFORM, value_transform(xform_identity()));
    CHECK(pivot >= 0);
    g.add("into an attribute", h, h.run(AGES_PCG_NODE_TRANSFORM_POINTS, &s, {{in}}));
    g.check("transform_points");
}

void density_filter()
{
    Golden g;
    Harness h;
    PointData* in = sample_item(h);
    auto s = defaults<ages_pcg_density_filter_settings>(h, AGES_PCG_NODE_DENSITY_FILTER);
    g.add("default", h, h.run(AGES_PCG_NODE_DENSITY_FILTER, &s, {{in}}));
    s.invert_filter = 1;
    g.add("inverted", h, h.run(AGES_PCG_NODE_DENSITY_FILTER, &s, {{in}}));
    s.invert_filter = 0;
    s.lower_bound = 0.25f;
    s.upper_bound = 0.75f;
    s.normalize_output_density = 1;
    g.add("normalised", h, h.run(AGES_PCG_NODE_DENSITY_FILTER, &s, {{in}}));
    s.keep_zero_density_points = 1;
    g.add("keep zero density", h, h.run(AGES_PCG_NODE_DENSITY_FILTER, &s, {{in}}));
    g.check("density_filter");
}

void self_pruning()
{
    Golden g;
    Harness h;
    std::vector<Point> list = sample_points();
    list.push_back(list[0]);  // an exact duplicate
    list.back().seed = 5;
    PointData* in = h.points(list);
    auto s = defaults<ages_pcg_self_pruning_settings>(h, AGES_PCG_NODE_SELF_PRUNING);
    const char* names[5] = {"large to small", "small to large", "all equal", "none", "remove duplicates"};
    for (uint32_t t = 0; t < 5; ++t) {
        s.pruning_type = t;
        s.randomized_pruning = 1;
        g.add(names[t], h, h.run(AGES_PCG_NODE_SELF_PRUNING, &s, {{in}}));
        s.randomized_pruning = 0;
        g.add(std::string(names[t]) + ", not randomized", h, h.run(AGES_PCG_NODE_SELF_PRUNING, &s, {{in}}));
    }
    s = defaults<ages_pcg_self_pruning_settings>(h, AGES_PCG_NODE_SELF_PRUNING);
    s.comparison_sel = h.str("$Density");
    g.add("compare density", h, h.run(AGES_PCG_NODE_SELF_PRUNING, &s, {{in}}));
    g.check("self_pruning");
}

void spatial_noise()
{
    Golden g;
    Harness h;
    std::vector<Point> list;
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) {
            Point p = default_point();
            p.transform.pos = v3(i * 137.5 - 100, j * 261.25 - 200, i);
            p.seed = 1 + i + 3 * j;
            list.push_back(p);
        }
    PointData* in = h.points(list);
    auto s = defaults<ages_pcg_spatial_noise_settings>(h, AGES_PCG_NODE_SPATIAL_NOISE);
    const char* modes[5] = {"perlin", "caustic", "voronoi", "fbm", "edge mask"};
    for (uint32_t m = 0; m < 5; ++m) {
        s.mode = m;
        g.add(modes[m], h, h.run(AGES_PCG_NODE_SPATIAL_NOISE, &s, {{in}}));
        s.tiling = 1;
        g.add(std::string(modes[m]) + ", tiled", h, h.run(AGES_PCG_NODE_SPATIAL_NOISE, &s, {{in}}));
        s.tiling = 0;
    }
    s.mode = AGES_PCG_NOISE_EDGE_MASK_2D;
    const char* masks[3] = {"edge perlin", "edge caustic", "edge fbm"};
    for (uint32_t m = 0; m < 3; ++m) {
        s.edge_mask_mode = m;
        s.edge_blend_distance = 400.0f;
        s.tiling = 1;
        g.add(masks[m], h, h.run(AGES_PCG_NODE_SPATIAL_NOISE, &s, {{in}}));
    }
    s = defaults<ages_pcg_spatial_noise_settings>(h, AGES_PCG_NODE_SPATIAL_NOISE);
    s.mode = AGES_PCG_NOISE_VORONOI_2D;
    h.id("CellId");
    h.id("Distance");
    s.voronoi_cell_id_sel = h.str("CellId");
    s.value_target_sel = h.str("Distance");
    s.voronoi_orient_samples_to_cell_edge = 1;
    s.brightness = 0.25f;
    s.contrast = 2.0f;
    s.force_no_use_seed = 1;
    g.add("voronoi attributes, oriented, no seed", h, h.run(AGES_PCG_NODE_SPATIAL_NOISE, &s, {{in}}));
    g.check("spatial_noise");
}

void mesh_spawner()
{
    Golden g;
    Harness h;
    PointData* in = sample_item(h);
    const int32_t kind_col = in->elements.create(h.id("Kind"), AGES_PCG_ATTR_NAME, value_name(0));
    const int32_t asset_col = in->elements.create(h.id("Asset"), AGES_PCG_ATTR_ASSET, value_asset(0));
    CHECK(kind_col >= 0 && asset_col >= 0);
    for (uint32_t i = 0; i < 5; ++i) {
        CHECK(in->elements.set(kind_col, i, value_name(h.id(i % 2 ? "Bush" : "Tree")), in->frame));
        CHECK(in->elements.set(asset_col, i, value_asset(i < 4 ? 900 + i % 2 : 0), in->frame));
    }
    ages_pcg_spawn_entry entries[3] = {};
    entries[0] = {11, 3, h.str("Tree"), {{-1, -1, 0}, {1, 1, 4}}};
    entries[1] = {12, 1, h.str("Tree"), {{-2, -2, 0}, {2, 2, 2}}};
    entries[2] = {13, 1, h.str("Bush"), {{-0.5, -0.5, 0}, {0.5, 0.5, 1}}};
    const uint32_t packer[2] = {h.str("Weight"), h.str("$Color")};

    auto s = defaults<ages_pcg_spawner_settings>(h, AGES_PCG_NODE_MESH_SPAWNER);
    g.add("default (no entries)", h, h.run(AGES_PCG_NODE_MESH_SPAWNER, &s, {{in}}));
    s.entries_offset = h.put(entries, sizeof entries);
    s.entry_count = 3;
    g.add("weighted", h, h.run(AGES_PCG_NODE_MESH_SPAWNER, &s, {{in}}));
    s.packer_offset = h.put(packer, sizeof packer);
    s.packer_count = 2;
    s.out_attribute_name = h.id("Mesh");
    s.apply_bounds_to_points = 0;
    g.add("weighted, packed, named", h, h.run(AGES_PCG_NODE_MESH_SPAWNER, &s, {{in}}));
    s.packer_count = 0;
    s.selector = AGES_PCG_MESHSEL_BY_ATTRIBUTE;
    s.attribute_sel = h.str("Asset");
    g.add("by attribute", h, h.run(AGES_PCG_NODE_MESH_SPAWNER, &s, {{in}}));
    s.selector = AGES_PCG_MESHSEL_WEIGHTED_BY_CATEGORY;
    s.attribute_sel = h.str("Kind");
    s.out_attribute_name = 0;
    s.apply_bounds_to_points = 1;
    g.add("by category", h, h.run(AGES_PCG_NODE_MESH_SPAWNER, &s, {{in}}));
    PointData* second = h.points({sample_points()[1]});
    s.selector = AGES_PCG_MESHSEL_WEIGHTED;
    s.merge_inputs = 0;
    g.add("two inputs, separate batches", h, h.run(AGES_PCG_NODE_MESH_SPAWNER, &s, {{in, second}}));
    g.check("mesh_spawner");
}

void debug()
{
    Golden g;
    Harness h;
    PointData* in = sample_item(h);
    auto s = defaults<ages_pcg_debug_settings>(h, AGES_PCG_NODE_DEBUG);
    g.add("density", h, h.run(AGES_PCG_NODE_DEBUG, &s, {{in}}));
    s.color_mode = AGES_PCG_DEBUGCOLOR_COLOR;
    s.point_scale = 0.5f;
    g.add("colour", h, h.run(AGES_PCG_NODE_DEBUG, &s, {{in}}));
    s.color_mode = AGES_PCG_DEBUGCOLOR_ATTRIBUTE;
    s.color_sel = h.str("Weight");
    g.add("attribute", h, h.run(AGES_PCG_NODE_DEBUG, &s, {{in}}));
    g.check("debug");
}

}  // namespace

int main()
{
    input_output_reroute();
    get_sources_and_param();
    create_points();
    create_points_grid();
    merge();
    surface_sampler();
    transform_points();
    density_filter();
    self_pruning();
    spatial_noise();
    mesh_spawner();
    debug();
    return 0;
}
