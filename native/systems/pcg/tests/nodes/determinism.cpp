// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.determinism: every node gives the same output on a second run, with its
// slices run backwards, and (where order does not matter) with its input items
// shuffled.
#include <stdio.h>

#include <algorithm>

#include "harness.hpp"

using namespace pcg_test;

namespace {

constexpr uint32_t kBig = 10000;  // more than one slice

std::vector<Point> cloud(uint32_t n, uint32_t salt)
{
    std::vector<Point> list;
    RandomStream stream(int32_t(1000 + salt));
    for (uint32_t i = 0; i < n; ++i) {
        Point p = default_point();
        p.transform.pos = v3(stream.frand_range(0, 200), stream.frand_range(0, 200), stream.frand_range(0, 5));
        const double half = 0.2 + stream.frand();
        p.bounds_min = v3s(-half);
        p.bounds_max = v3s(half);
        p.density = stream.frand();
        p.seed = int32_t(stream.unsigned_int());
        list.push_back(p);
    }
    return list;
}

enum Order { ORDER_KEPT, ORDER_FREE };  // does the input item order matter?

struct Case {
    int32_t kind;
    Order order;
    std::function<void(Harness&, std::vector<uint64_t>& settings, Inputs&)> setup;
};

// The output as one block per item or batch, in order.
std::vector<std::string> blocks(const Harness& h, const Result& r)
{
    CHECK(r.ok);
    std::vector<std::string> out;
    for (size_t pin = 0; pin < r.out.size(); ++pin)
        for (const Data* d : r.out[pin]) out.push_back(std::to_string(pin) + "\n" + dump(h, d));
    for (const Batch& b : r.batches) {
        Result one;
        one.ok = true;
        one.batches.push_back(b);
        out.push_back(dump(h, one));
    }
    return out;
}

std::vector<std::string> run(const Case& c, bool reverse_slices, bool shuffle)
{
    Harness h;
    h.reverse_slices = reverse_slices;
    h.set_generator(v3(100, 100, 0), v3(100, 100, 50));
    const NodeKind* k = h.reg.find(c.kind);
    CHECK(k);
    std::vector<uint64_t> settings((k->settings_size + 7) / 8 + 1, 0);
    if (k->settings_size) memcpy(settings.data(), k->default_settings, k->settings_size);
    Inputs inputs;
    c.setup(h, settings, inputs);
    if (shuffle)
        for (std::vector<Data*>& pin : inputs) std::reverse(pin.begin(), pin.end());
    return blocks(h, h.run(c.kind, settings.data(), inputs));
}

template <class T>
T& as(std::vector<uint64_t>& settings)
{
    return *reinterpret_cast<T*>(settings.data());
}

void three_clouds(Harness& h, Inputs& in)
{
    in = {{h.points(cloud(kBig, 1)), h.points(cloud(300, 2)), h.points(cloud(7, 3))}};
}

}  // namespace

int main()
{
    const auto clouds = [](Harness& h, std::vector<uint64_t>&, Inputs& in) { three_clouds(h, in); };
    std::vector<Case> cases = {
        {AGES_PCG_NODE_INPUT, ORDER_KEPT, [](Harness&, std::vector<uint64_t>&, Inputs&) {}},
        {AGES_PCG_NODE_OUTPUT, ORDER_KEPT, clouds},
        {AGES_PCG_NODE_REROUTE, ORDER_FREE, clouds},
        {AGES_PCG_NODE_GET_SOURCES, ORDER_KEPT,
         [](Harness& h, std::vector<uint64_t>&, Inputs&) {
             h.sources = {{1, AGES_PCG_SOURCE_POINTS, 0, h.points(cloud(5, 1))},
                          {2, AGES_PCG_SOURCE_POINTS, 0, h.points(cloud(6, 2))}};
         }},
        {AGES_PCG_NODE_GET_PARAM, ORDER_KEPT,
         [](Harness& h, std::vector<uint64_t>& s, Inputs&) {
             static const double value = 3.5;
             h.params = {{h.id("P"), AGES_PCG_ATTR_F64, &value}};
             as<ages_pcg_get_param_settings>(s).param_name = h.id("P");
         }},
        {AGES_PCG_NODE_CREATE_POINTS, ORDER_KEPT,
         [](Harness& h, std::vector<uint64_t>& s, Inputs&) {
             ages_pcg_point p = {};
             p.transform = {{0, 0, 0, 1}, {1, 2, 3}, {1, 1, 1}};
             as<ages_pcg_create_points_settings>(s).points_offset = h.put(&p, sizeof p);
             as<ages_pcg_create_points_settings>(s).point_count = 1;
         }},
        {AGES_PCG_NODE_CREATE_POINTS_GRID, ORDER_KEPT, [](Harness&, std::vector<uint64_t>&, Inputs&) {}},
        {AGES_PCG_NODE_MERGE, ORDER_KEPT, clouds},
        {AGES_PCG_NODE_SURFACE_SAMPLER, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>&, Inputs& in) {
             in = {{h.heightfield(0, 0, 101, 101, 2, [](double x, double y) { return 0.01 * x * y; }),
                    h.heightfield(0, 0, 51, 51, 4, [](double x, double) { return 0.1 * x; })}};
         }},
        {AGES_PCG_NODE_TRANSFORM_POINTS, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             auto& t = as<ages_pcg_transform_points_settings>(s);
             t.offset_min = {-1, -1, 0};
             t.offset_max = {1, 1, 0};
             t.rotation_max = {0, 360, 0};
             t.scale_min = {0.5, 0.5, 0.5};
             t.scale_max = {2, 2, 2};
             t.recompute_seed = 1;
             three_clouds(h, in);
         }},
        {AGES_PCG_NODE_DENSITY_FILTER, ORDER_FREE, clouds},
        {AGES_PCG_NODE_SELF_PRUNING, ORDER_FREE, clouds},
        {AGES_PCG_NODE_SPATIAL_NOISE, ORDER_FREE, clouds},
        {AGES_PCG_NODE_DEBUG, ORDER_FREE, clouds},
        {AGES_PCG_NODE_MESH_SPAWNER, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             ages_pcg_spawn_entry entries[2] = {};
             entries[0] = {11, 3, 0, {{-1, -1, -1}, {1, 1, 1}}};
             entries[1] = {12, 1, 0, {{-1, -1, -1}, {1, 1, 1}}};
             auto& t = as<ages_pcg_spawner_settings>(s);
             t.entries_offset = h.put(entries, sizeof entries);
             t.entry_count = 2;
             t.merge_inputs = 0;
             three_clouds(h, in);
             // Batches are numbered by input, so compare them without it.
             t.merge_inputs = 1;
         }},
        {AGES_PCG_NODE_PREFAB_SPAWNER, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             ages_pcg_spawn_entry entries[2] = {};
             entries[0] = {11, 3, 0, {{-1, -1, -1}, {1, 1, 1}}};
             entries[1] = {12, 1, 0, {{-1, -1, -1}, {1, 1, 1}}};
             auto& t = as<ages_pcg_spawner_settings>(s);
             t.entries_offset = h.put(entries, sizeof entries);
             t.entry_count = 2;
             three_clouds(h, in);
         }},
        {AGES_PCG_NODE_DENSITY_REMAP, ORDER_FREE, clouds},
        {AGES_PCG_NODE_BOUNDS_MODIFIER, ORDER_FREE, clouds},
        {AGES_PCG_NODE_EXTENTS_MODIFIER, ORDER_FREE, clouds},
        {AGES_PCG_NODE_NORMAL_TO_DENSITY, ORDER_FREE, clouds},
        {AGES_PCG_NODE_SELECT_POINTS, ORDER_FREE, clouds},
        {AGES_PCG_NODE_MUTATE_SEED, ORDER_FREE, clouds},
        {AGES_PCG_NODE_GENERATE_SEED, ORDER_FREE, clouds},
        {AGES_PCG_NODE_ATTRIBUTE_NOISE, ORDER_FREE, clouds},
        {AGES_PCG_NODE_COPY_POINTS, ORDER_KEPT,
         [](Harness& h, std::vector<uint64_t>&, Inputs& in) {
             in = {{h.points(cloud(40, 1)), h.points(cloud(30, 2))}, {h.points(cloud(200, 3)), h.points(cloud(3, 4))}};
         }},
        {AGES_PCG_NODE_DISTANCE, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>&, Inputs& in) {
             three_clouds(h, in);
             in.push_back({h.points(cloud(300, 4))});
         }},
        {AGES_PCG_NODE_DIFFERENCE, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>&, Inputs& in) {
             three_clouds(h, in);
             in.push_back({h.points(cloud(500, 4)), h.points(cloud(200, 5))});
         }},
        {AGES_PCG_NODE_SPLINE_SAMPLER, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             auto& t = as<ages_pcg_spline_sampler_settings>(s);
             t.mode = AGES_PCG_SPLINE_MODE_DISTANCE;
             t.distance_increment = 0.5f;
             t.max_random_offset_normalized = 0.5f;
             t.compute_flags = 0xFF;
             in = {{h.spline({v3(20, 20, 0), v3(80, 30, 1), v3(120, 90, 0)}, false),
                    h.spline({v3(40, 100, 0), v3(90, 110, 0), v3(80, 160, 2), v3(30, 150, 0)}, true)}};
         }},
        {AGES_PCG_NODE_WORLD_RAYCAST, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             auto& t = as<ages_pcg_world_raycast_settings>(s);
             t.keep_original_point_on_miss = 1;
             t.hit_object_name = h.id("Hit");
             h.ground(-2, 150);
             three_clouds(h, in);
         }},
        {AGES_PCG_NODE_UNION, ORDER_KEPT, clouds},
        {AGES_PCG_NODE_INTERSECTION, ORDER_KEPT, clouds},
        {AGES_PCG_NODE_PROJECTION, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>&, Inputs& in) {
             three_clouds(h, in);
             in.push_back({h.heightfield(0, 0, 101, 101, 2, [](double x, double y) { return 0.01 * x * y; })});
         }},
        {AGES_PCG_NODE_VOLUME_SAMPLER, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             auto& t = as<ages_pcg_volume_sampler_settings>(s);
             t.voxel_size = {2, 2, 2};
             t.unbounded = 1;
             in = {{h.volume(v3(50, 50, 0), v3(30, 20, 10), 0.5f), h.volume(v3(120, 50, 0), v3(10, 10, 4))}};
         }},
        {AGES_PCG_NODE_MESH_SAMPLER, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             auto& t = as<ages_pcg_mesh_sampler_settings>(s);
             t.flags = AGES_PCG_MESHSAMPLE_EXTRACT_UV | AGES_PCG_MESHSAMPLE_TRIANGLE_IDS;
             in = {{h.mesh({{0, 0, 0}, {10, 0, 1}, {0, 10, 2}, {10, 10, 0}}, {0, 2, 1, 1, 2, 3}),
                    h.mesh({{50, 50, 0}, {60, 50, 0}, {50, 60, 5}}, {0, 2, 1})}};
         }},
        {AGES_PCG_NODE_WORLD_RAY_HIT, ORDER_KEPT, [](Harness&, std::vector<uint64_t>&, Inputs&) {}},
        {AGES_PCG_NODE_ATTRIBUTE_FILTER, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             auto& t = as<ages_pcg_attribute_filter_settings>(s);
             t.threshold.use_constant = 1;
             t.threshold.constant = h.constant(0.5);
             three_clouds(h, in);
         }},
        {AGES_PCG_NODE_ATTRIBUTE_FILTER_RANGE, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             auto& t = as<ages_pcg_attribute_filter_range_settings>(s);
             t.min_threshold.use_constant = t.max_threshold.use_constant = 1;
             t.min_threshold.constant = h.constant(0.25);
             t.max_threshold.constant = h.constant(0.75);
             three_clouds(h, in);
         }},
        {AGES_PCG_NODE_METADATA_MATHS, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             // $Density is float and the constant double, so the sum needs its own attribute.
             as<ages_pcg_metadata_maths_settings>(s).output_sel = h.str("Sum");
             three_clouds(h, in);
             in.push_back({h.param("Add", {0.25})});
         }},
        {AGES_PCG_NODE_CREATE_ATTRIBUTE, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             auto& t = as<ages_pcg_create_attribute_settings>(s);
             t.output_name = h.id("Made");
             t.value = h.constant(4);
             three_clouds(h, in);
         }},
        {AGES_PCG_NODE_ADD_TAGS, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             as<ages_pcg_add_tags_settings>(s).tags = h.str("a, b:2");
             three_clouds(h, in);
         }},
        {AGES_PCG_NODE_FILTER_BY_TAG, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             as<ages_pcg_filter_by_tag_settings>(s).tags = h.str("keep");
             three_clouds(h, in);
             h.tag(in[0][1], "keep");
         }},
        {AGES_PCG_NODE_BRANCH, ORDER_FREE, clouds},
        {AGES_PCG_NODE_SWITCH, ORDER_FREE,
         [](Harness& h, std::vector<uint64_t>& s, Inputs& in) {
             const int32_t options[2] = {5, 0};
             auto& t = as<ages_pcg_switch_settings>(s);
             t.options_offset = h.put(options, sizeof options);
             t.option_count = 2;
             three_clouds(h, in);
         }},
    };

    // Every registered kind has a case.
    {
        Harness h;
        for (int32_t kind = 0; kind < 1000; ++kind) {
            if (!h.reg.find(kind)) continue;
            bool found = false;
            for (const Case& c : cases) found = found || c.kind == kind;
            if (!found) fprintf(stderr, "no determinism case for node kind %d\n", kind);
            CHECK(found);
        }
    }
    for (const Case& c : cases) {
        std::vector<std::string> first = run(c, false, false);
        CHECK(run(c, false, false) == first);
        CHECK(run(c, true, false) == first);
        if (c.order == ORDER_FREE) {
            std::vector<std::string> shuffled = run(c, false, true);
            // Batches from several inputs append in input order; compare their lines.
            if (c.kind == AGES_PCG_NODE_MESH_SPAWNER || c.kind == AGES_PCG_NODE_PREFAB_SPAWNER ||
                c.kind == AGES_PCG_NODE_DEBUG) {
                const auto lines = [](const std::vector<std::string>& v) {
                    std::vector<std::string> out;
                    for (const std::string& s : v) {
                        size_t at = 0;
                        while (at < s.size()) {
                            const size_t end = s.find('\n', at);
                            out.push_back(s.substr(at, end - at));
                            at = end + 1;
                        }
                    }
                    std::sort(out.begin(), out.end());
                    return out;
                };
                CHECK(lines(shuffled) == lines(first));
            } else {
                std::sort(first.begin(), first.end());
                std::sort(shuffled.begin(), shuffled.end());
                CHECK(shuffled == first);
            }
        }
    }
    printf("AGES-PASS pcg.determinism\n");
    return 0;
}
