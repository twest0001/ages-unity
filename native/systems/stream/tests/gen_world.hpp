// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A random scene for the generation property, determinism and error tests.
#ifndef AGES_STREAM_TESTS_GEN_WORLD_HPP
#define AGES_STREAM_TESTS_GEN_WORLD_HPP

#include <algorithm>

#include "tests/gen_support.hpp"

namespace gentest {

constexpr uint32_t kContentGrids = 4;  // grids 0..3; 4..6 hold proxies

inline std::vector<uint32_t> object_layers(const Input& in, const ages_stream_gen_object& o)
{
    std::vector<uint32_t> set(in.layer_indices.begin() + o.layer_first,
                              in.layer_indices.begin() + o.layer_first + o.layer_count);
    std::sort(set.begin(), set.end());
    set.erase(std::unique(set.begin(), set.end()), set.end());
    return set;
}

// compatible: references only join objects that agree on grid, layer set and the
// spatial flag, so no conflict has to be resolved.
inline Input random_world(uint64_t seed, bool compatible)
{
    ages::Rng rng(seed);
    Input in;
    in.bounds_mode = uint32_t(seed % 3);
    in.grids.push_back(grid("square", AGES_STREAM_GRID_SQUARE, 100.0f));
    in.grids.push_back(grid("square_unaligned", AGES_STREAM_GRID_SQUARE, 128.0f, AGES_STREAM_GRID_UNALIGNED));
    in.grids.push_back(grid("loose", AGES_STREAM_GRID_LOOSE, 64.0f, AGES_STREAM_GRID_BLOCK_ON_SLOW));
    in.grids.push_back(grid("loose3d", AGES_STREAM_GRID_LOOSE, 150.0f, AGES_STREAM_GRID_3D));
    in.grids.push_back(grid("proxy1", AGES_STREAM_GRID_LOOSE, 256.0f, AGES_STREAM_GRID_PROXY));
    in.grids.push_back(grid("proxy2", AGES_STREAM_GRID_LOOSE, 1024.0f, AGES_STREAM_GRID_PROXY));
    in.grids.push_back(grid("proxy_square", AGES_STREAM_GRID_SQUARE, 512.0f, AGES_STREAM_GRID_PROXY));
    for (uint32_t g = 4; g < 7; ++g) in.grids[g].proxy_source_grid = 0;
    for (ages_stream_grid_desc& g : in.grids) g.origin = {uniform(rng, -50, 50), 0, uniform(rng, -50, 50)};

    for (const char* name : {"night", "event", "quest", "interior"}) {
        ages_stream_layer_desc l = {};
        l.name_id = ages_name_id(name);
        l.parent = AGES_STREAM_NONE;
        l.initial_state = AGES_STREAM_ACTIVATED;
        in.layers.push_back(l);
    }

    // 0 -> 1 (two levels), 2 non-spatial, 3 -> 1 (shares the parent), 4 square.
    in.proxy_layers = {{ages_name_id("p0"), 4, 1, AGES_STREAM_PROXY_LAYER_SPATIAL},
                       {ages_name_id("p1"), 5, AGES_STREAM_NONE, AGES_STREAM_PROXY_LAYER_SPATIAL},
                       {ages_name_id("far"), 5, AGES_STREAM_NONE, 0},
                       {ages_name_id("p3"), 4, 1, AGES_STREAM_PROXY_LAYER_SPATIAL},
                       {ages_name_id("sq"), 6, AGES_STREAM_NONE, AGES_STREAM_PROXY_LAYER_SPATIAL}};

    const uint32_t n = 20 + rng.next_below(400);
    const float extent = uniform(rng, 200, 4000);
    for (uint32_t i = 0; i < n; ++i) {
        const float x = uniform(rng, -extent, extent), z = uniform(rng, -extent, extent);
        const float y = uniform(rng, -100, 300);
        const float big = rng.next_below(10) == 0 ? 600.0f : 40.0f;
        ages_stream_gen_object o = object(
            box(x, y, z, x + uniform(rng, 0, big), y + uniform(rng, 0, big), z + uniform(rng, 0, big)));
        o.id = i;
        o.grid = rng.next_below(kContentGrids);
        o.flags = rng.next_below(10) ? AGES_STREAM_OBJ_SPATIAL : 0;
        if (rng.next_below(8) == 0) o.flags |= AGES_STREAM_OBJ_BLOCK_ON_SLOW;
        if (rng.next_below(6) == 0) o.flags |= AGES_STREAM_OBJ_BY_LOCATION;
        o.priority = int32_t(rng.next_below(7)) - 3;
        o.proxy_layer = rng.next_below(2) ? AGES_STREAM_NONE : rng.next_below(uint32_t(in.proxy_layers.size()));
        o.layer_first = uint32_t(in.layer_indices.size());
        if (rng.next_below(4) == 0) {  // up to 3 layers, repeats allowed, any order
            o.layer_count = 1 + rng.next_below(3);
            for (uint32_t k = 0; k < o.layer_count; ++k) in.layer_indices.push_back(rng.next_below(4));
        }
        in.objects.push_back(o);
    }

    const uint32_t wanted = rng.next_below(n / 2 + 1);
    for (uint32_t tries = 0; in.refs.size() < wanted && tries < 20 * wanted; ++tries) {
        const uint32_t a = rng.next_below(n), b = rng.next_below(n);
        const ages_stream_gen_object &x = in.objects[a], &y = in.objects[b];
        if (compatible && (x.grid != y.grid || object_layers(in, x) != object_layers(in, y) ||
                           ((x.flags ^ y.flags) & AGES_STREAM_OBJ_SPATIAL)))
            continue;
        in.refs.push_back({a, b});
    }
    return in;
}

template <class T>
void shuffle(ages::Rng& rng, std::vector<T>& v)
{
    for (uint32_t i = uint32_t(v.size()); i > 1; --i) std::swap(v[i - 1], v[rng.next_below(i)]);
}

}  // namespace gentest

#endif
