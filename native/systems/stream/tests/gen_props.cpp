// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Properties of `generate` over 200 random worlds, determinism (object order,
// repeated runs, worker count), axis conventions and conflict resolution.
#include <map>
#include <set>

#include "tests/gen_world.hpp"

namespace {

using namespace gentest;

constexpr int32_t kAlways = INT32_MAX;

void add(ages_stream_aabb* a, const ages_stream_aabb& b)
{
    a->min = {fminf(a->min.x, b.min.x), fminf(a->min.y, b.min.y), fminf(a->min.z, b.min.z)};
    a->max = {fmaxf(a->max.x, b.max.x), fmaxf(a->max.y, b.max.y), fmaxf(a->max.z, b.max.z)};
}
bool equal(const ages_stream_aabb& a, const ages_stream_aabb& b) { return memcmp(&a, &b, sizeof a) == 0; }

std::vector<uint32_t> layers_of(const Result& r, const ages_stream_cell_desc& c)
{
    return std::vector<uint32_t>(r.layer_indices.begin() + c.layer_first,
                                 r.layer_indices.begin() + c.layer_first + c.layer_count);
}

void check_properties(const Input& in, const Result& r)
{
    REQUIRE(r.code == AGES_OK);
    const uint32_t n = uint32_t(in.objects.size()), cell_count = uint32_t(r.cells.size());

    // Clusters, recomputed: the representative is the lowest index of each.
    std::vector<uint32_t> rep(n);
    for (uint32_t i = 0; i < n; ++i) rep[i] = i;
    auto root = [&](uint32_t i) {
        while (rep[i] != i) i = rep[i] = rep[rep[i]];
        return i;
    };
    for (const ages_stream_gen_ref& ref : in.refs) {
        const uint32_t a = root(ref.from), b = root(ref.to);
        rep[a > b ? a : b] = a > b ? b : a;
    }
    std::vector<char> spatial(n, 1);
    for (uint32_t i = 0; i < n; ++i)
        if (!(in.objects[i].flags & AGES_STREAM_OBJ_SPATIAL)) spatial[root(i)] = 0;

    for (const ages_stream_gen_ref& ref : in.refs) EXPECT(r.object_cells[ref.from] == r.object_cells[ref.to]);

    std::vector<ages_stream_aabb> content(cell_count);
    std::vector<int32_t> priority(cell_count, INT32_MAX);
    std::vector<int> members(cell_count, 0), proxies_in(cell_count, 0), blocking(cell_count, 0);
    auto take = [&](uint32_t cell, const ages_stream_aabb& b, int32_t prio, int count) {
        if (!count) content[cell] = b;
        add(&content[cell], b);
        if (prio < priority[cell]) priority[cell] = prio;
    };

    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t c = r.object_cells[i];
        REQUIRE(c < cell_count);
        const uint32_t first = root(i);
        const ages_stream_cell_desc& cell = r.cells[c];
        EXPECT(cell.grid == in.objects[first].grid);
        EXPECT(!(cell.flags & AGES_STREAM_CELL_PROXY));
        EXPECT(layers_of(r, cell) == object_layers(in, in.objects[first]));
        if (!(in.objects[i].flags & AGES_STREAM_OBJ_SPATIAL))
            EXPECT(cell.level == kAlways && (cell.flags & AGES_STREAM_CELL_ALWAYS_LOADED));
        if (!spatial[first]) EXPECT(cell.level == kAlways);
        take(c, in.objects[i].bounds, in.objects[i].priority, members[c]++);
        if (in.objects[i].flags & AGES_STREAM_OBJ_BLOCK_ON_SLOW) blocking[c] = 1;

        // Spatial cells in CELL mode: where the content sits relative to its cell box.
        if (in.bounds_mode == AGES_STREAM_BOUNDS_CELL && cell.level != kAlways) {
            const ages_stream_aabb& o = in.objects[i].bounds;
            if (in.grids[cell.grid].kind == AGES_STREAM_GRID_SQUARE) {
                bool by_location = true;  // a whole cluster asking for it
                for (uint32_t k = 0; k < n; ++k)
                    if (root(k) == first && !(in.objects[k].flags & AGES_STREAM_OBJ_BY_LOCATION)) by_location = false;
                if (!by_location)
                    EXPECT(cell.bounds.min.x <= o.min.x && cell.bounds.max.x >= o.max.x &&
                           cell.bounds.min.z <= o.min.z && cell.bounds.max.z >= o.max.z);
            }
        }
    }

    // Proxies: placement, layer sets, order, and exactly the expected set.
    std::set<std::pair<uint32_t, uint32_t>> expected, got;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t c = r.object_cells[i];
        if (in.objects[i].proxy_layer != AGES_STREAM_NONE && r.cells[c].level != kAlways)
            expected.insert({c, in.objects[i].proxy_layer});
    }
    for (size_t k = 0; k < r.proxies.size(); ++k) {
        const ages_stream_proxy_desc& p = r.proxies[k];
        REQUIRE(p.source_cell < cell_count && p.proxy_cell < cell_count && p.proxy_layer < in.proxy_layers.size());
        const ages_stream_gen_proxy_layer& layer = in.proxy_layers[p.proxy_layer];
        const ages_stream_cell_desc &s = r.cells[p.source_cell], &c = r.cells[p.proxy_cell];
        EXPECT(p.payload == 0 && s.level != kAlways);
        EXPECT(c.grid == layer.grid && (c.flags & AGES_STREAM_CELL_PROXY));
        EXPECT(layers_of(r, c) == layers_of(r, s));
        if (!(layer.flags & AGES_STREAM_PROXY_LAYER_SPATIAL)) EXPECT(c.level == kAlways);
        EXPECT(got.insert({p.source_cell, p.proxy_layer}).second);
        if (k) {
            const ages_stream_proxy_desc& q = r.proxies[k - 1];
            EXPECT(q.proxy_cell < p.proxy_cell || (q.proxy_cell == p.proxy_cell && q.source_cell <= p.source_cell));
        }
        if (layer.parent != AGES_STREAM_NONE && c.level != kAlways) expected.insert({p.proxy_cell, layer.parent});
    }
    EXPECT(got == expected);

    // A source is complete before it contributes: lower proxy grids first.
    for (uint32_t g = 0; g < in.grids.size(); ++g)
        for (const ages_stream_proxy_desc& p : r.proxies)
            if (r.cells[p.proxy_cell].grid == g)
                take(p.proxy_cell, content[p.source_cell], priority[p.source_cell], proxies_in[p.proxy_cell]++);

    std::set<uint64_t> keys;
    uint32_t layer_at = 0;
    for (uint32_t c = 0; c < cell_count; ++c) {
        const ages_stream_cell_desc& cell = r.cells[c];
        const ages_stream_grid_desc& grid = in.grids[cell.grid];
        const bool proxy = (grid.flags & AGES_STREAM_GRID_PROXY) != 0;
        const bool always = cell.level == kAlways;
        EXPECT(members[c] + proxies_in[c] > 0);
        EXPECT(equal(cell.content, content[c]));
        EXPECT(cell.priority == priority[c]);
        EXPECT(cell.payload == 0 && cell._pad0 == 0);
        EXPECT(((cell.flags & AGES_STREAM_CELL_ALWAYS_LOADED) != 0) == always);
        EXPECT(((cell.flags & AGES_STREAM_CELL_SPATIAL) != 0) == !always);
        EXPECT(((cell.flags & AGES_STREAM_CELL_PROXY) != 0) == proxy);
        EXPECT(((cell.flags & AGES_STREAM_CELL_2D) != 0) ==
               (grid.kind == AGES_STREAM_GRID_SQUARE || !(grid.flags & AGES_STREAM_GRID_3D)));
        EXPECT(((cell.flags & AGES_STREAM_CELL_BLOCK_ON_SLOW) != 0) ==
               (!proxy && (blocking[c] || (grid.flags & AGES_STREAM_GRID_BLOCK_ON_SLOW))));
        if (always || in.bounds_mode == AGES_STREAM_BOUNDS_CONTENT) {
            EXPECT(equal(cell.bounds, cell.content));
        } else if (in.bounds_mode == AGES_STREAM_BOUNDS_CELL) {
            const float size = grid.cell_size * float(1u << cell.level);
            EXPECT(fabsf((cell.bounds.max.x - cell.bounds.min.x) - size) < 0.01f);
            EXPECT(fabsf((cell.bounds.max.z - cell.bounds.min.z) - size) < 0.01f);
            if (grid.flags & AGES_STREAM_GRID_3D)
                EXPECT(fabsf((cell.bounds.max.y - cell.bounds.min.y) - size) < 0.01f);
            else
                EXPECT(cell.bounds.min.y == cell.content.min.y && cell.bounds.max.y == cell.content.max.y);
        } else {  // clipped to the content, so never outside it
            EXPECT(cell.bounds.min.x >= cell.content.min.x && cell.bounds.max.x <= cell.content.max.x);
            EXPECT(cell.bounds.min.z >= cell.content.min.z && cell.bounds.max.z <= cell.content.max.z);
        }
        EXPECT(cell.layer_first == layer_at);
        layer_at += cell.layer_count;
        EXPECT(keys.insert(cell.key).second);
        if (c) {
            const ages_stream_cell_desc& q = r.cells[c - 1];
            EXPECT(q.grid < cell.grid ||
                   (q.grid == cell.grid && (q.level > cell.level || (q.level == cell.level && q.key < cell.key))));
        }
    }
    EXPECT(layer_at == r.layer_indices.size());
}

void properties()
{
    uint64_t objects = 0, cells = 0, proxies = 0;
    for (uint64_t seed = 1; seed <= 200; ++seed) {
        Host host;
        const Input in = random_world(seed, seed % 2 == 0);
        const Result r = run(host, in);
        check_properties(in, r);
        EXPECT(host.live == 0);
        objects += in.objects.size();
        cells += r.cells.size();
        proxies += r.proxies.size();
        if (g_failures) {
            fprintf(stderr, "seed %llu\n", static_cast<unsigned long long>(seed));
            break;
        }
    }
    char detail[128];
    snprintf(detail, sizeof detail, "200 seeds, %llu objects -> %llu cells, %llu proxies",
             static_cast<unsigned long long>(objects), static_cast<unsigned long long>(cells),
             static_cast<unsigned long long>(proxies));
    report("gen.properties", detail);
}

bool same_output(const Result& a, const Result& b)
{
    return a.code == b.code && same_bytes(a.cells, b.cells) && same_bytes(a.layer_indices, b.layer_indices) &&
           same_bytes(a.proxies, b.proxies);
}

void shuffled_input()
{
    for (uint64_t seed = 1; seed <= 200; ++seed) {
        Host host;
        const Input in = random_world(seed, true);
        const Result a = run(host, in);

        ages::Rng rng(seed * 7919);
        const uint32_t n = uint32_t(in.objects.size());
        std::vector<uint32_t> from(n), to(n);  // new index -> old, and back
        for (uint32_t i = 0; i < n; ++i) from[i] = i;
        shuffle(rng, from);
        for (uint32_t i = 0; i < n; ++i) to[from[i]] = i;

        Input other = in;
        other.layer_indices.clear();
        for (uint32_t i = 0; i < n; ++i) {
            ages_stream_gen_object o = in.objects[from[i]];
            std::vector<uint32_t> list(in.layer_indices.begin() + o.layer_first,
                                       in.layer_indices.begin() + o.layer_first + o.layer_count);
            shuffle(rng, list);
            o.layer_first = uint32_t(other.layer_indices.size());
            other.layer_indices.insert(other.layer_indices.end(), list.begin(), list.end());
            other.objects[i] = o;
        }
        for (ages_stream_gen_ref& ref : other.refs) ref = {to[ref.to], to[ref.from]};
        shuffle(rng, other.refs);

        const Result b = run(host, other);
        EXPECT(a.code == AGES_OK);
        EXPECT(same_output(a, b));
        for (uint32_t i = 0; i < n && a.code == AGES_OK && b.code == AGES_OK; ++i)
            EXPECT(a.object_cells[from[i]] == b.object_cells[i]);
        if (g_failures) {
            fprintf(stderr, "seed %llu\n", static_cast<unsigned long long>(seed));
            break;
        }
    }
    report("gen.determinism.order", "200 seeds: shuffled objects, refs and layer lists give identical bytes");
}

void repeated_and_threaded()
{
    // Enough clusters that placement fans out over the workers.
    Input in = random_world(11, true);
    ages::Rng rng(99);
    for (uint32_t i = 0; i < 6000; ++i) {
        const float x = uniform(rng, -5000, 5000), z = uniform(rng, -5000, 5000);
        in.objects.push_back(object(box(x, 0, z, x + uniform(rng, 1, 90), 10, z + uniform(rng, 1, 90)),
                                    rng.next_below(kContentGrids), AGES_STREAM_OBJ_SPATIAL, rng.next_below(5)));
    }
    Host one(1);
    const Result first = run(one, in);
    EXPECT(first.code == AGES_OK && first.cluster_count > 1000);
    auto equal_to_first = [&](const Result& r) {
        return same_output(first, r) && same_bytes(first.object_cells, r.object_cells) &&
               same_bytes(first.object_clusters, r.object_clusters);
    };
    for (int i = 0; i < 10; ++i) EXPECT(equal_to_first(run(one, in)));
    for (uint32_t workers : {2u, 3u, 8u}) {
        Host many(workers);
        for (int i = 0; i < 3; ++i) EXPECT(equal_to_first(run(many, in)));
        EXPECT(many.live == 0);
    }
    EXPECT(one.live == 0);
    report("gen.determinism.runs", "10 repeated runs and 1 vs 2/3/8 workers give identical bytes");
}

// The same scene in a Z-up host (u = X, v = -Y, h = Z) gives the same cells.
void axis_conventions()
{
    auto turn = [](ages_stream_aabb b) { return box(b.min.x, -b.max.z, b.min.y, b.max.x, -b.min.z, b.max.y); };
    for (uint64_t seed = 1; seed <= 50; ++seed) {
        Host host, z_up;
        z_up.space.right = {1, 0, 0};
        z_up.space.forward = {0, -1, 0};
        z_up.space.up = {0, 0, 1};
        const Input in = random_world(seed, false);
        Input other = in;
        for (ages_stream_gen_object& o : other.objects) o.bounds = turn(o.bounds);
        for (ages_stream_grid_desc& g : other.grids) g.origin = {g.origin.x, -g.origin.z, g.origin.y};

        const Result a = run(host, in), b = run(z_up, other);
        REQUIRE(a.code == AGES_OK && b.code == AGES_OK);
        EXPECT(same_bytes(a.object_cells, b.object_cells) && same_bytes(a.proxies, b.proxies));
        REQUIRE(a.cells.size() == b.cells.size());
        for (size_t c = 0; c < a.cells.size(); ++c) {
            ages_stream_cell_desc expected = a.cells[c];
            expected.bounds = turn(expected.bounds);
            expected.content = turn(expected.content);
            // -0 and +0 compare equal; everything else must be exact.
            const ages_stream_cell_desc& got = b.cells[c];
            EXPECT(got.key == expected.key && got.level == expected.level && got.flags == expected.flags);
            const float* x = &got.bounds.min.x;
            const float* y = &expected.bounds.min.x;
            for (int k = 0; k < 6; ++k) EXPECT(x[k] == y[k]);
            x = &got.content.min.x;
            y = &expected.content.min.x;
            for (int k = 0; k < 6; ++k) EXPECT(x[k] == y[k]);
        }
        if (g_failures) break;
    }
    report("gen.axes", "50 seeds: a Z-up, mirrored-forward host gets the same cells and keys");
}

// References across grids, layers and the spatial flag (DESIGN 9 step 2).
void conflicts()
{
    Host host;
    Input in;
    in.grids = {grid("a", AGES_STREAM_GRID_LOOSE, 100.0f), grid("b", AGES_STREAM_GRID_LOOSE, 100.0f)};
    ages_stream_layer_desc layer = {ages_name_id("night"), AGES_STREAM_NONE, AGES_STREAM_ACTIVATED, 0};
    in.layers = {layer};
    in.layer_indices = {0};
    in.objects = {object(box(10, 0, 10, 20, 1, 20), 1), object(box(910, 0, 10, 920, 1, 20), 0),
                  object(box(500, 0, 500, 510, 1, 510), 0), object(box(600, 0, 600, 610, 1, 610), 0, 0)};
    in.objects[1].layer_first = 0;
    in.objects[1].layer_count = 1;
    in.objects[1].priority = -7;
    in.objects[1].flags |= AGES_STREAM_OBJ_BLOCK_ON_SLOW;
    in.refs = {{1, 0}};
    Result r = run(host, in);
    REQUIRE(r.code == AGES_OK);
    EXPECT(host.warnings == 2);  // grid and layers, once for the pair of calls
    const ages_stream_cell_desc& joined = r.cells[r.object_cells[0]];
    EXPECT(r.object_cells[1] == r.object_cells[0] && joined.grid == 1 && joined.layer_count == 0);
    EXPECT(joined.priority == -7 && (joined.flags & AGES_STREAM_CELL_BLOCK_ON_SLOW));
    EXPECT(joined.level == 4);  // the 910-unit union of both boxes

    host.warnings = 0;
    in.refs = {{3, 2}, {2, 3}, {2, 2}};
    r = run(host, in);
    REQUIRE(r.code == AGES_OK);
    EXPECT(host.warnings == 1);
    EXPECT(r.object_cells[2] == r.object_cells[3] && r.cells[r.object_cells[2]].level == kAlways);
    EXPECT(r.cluster_count == 3);

    // A flood of conflicts is capped, then counted.
    host.warnings = 0;
    in.objects.clear();
    in.refs.clear();
    for (uint32_t i = 0; i < 500; ++i) {
        in.objects.push_back(object(box(float(i), 0, 0, float(i) + 1, 1, 1), i & 1));
        if (i) in.refs.push_back({0, i});
    }
    r = run(host, in);
    EXPECT(r.code == AGES_OK && r.cluster_count == 1);
    EXPECT(host.warnings == 33);
    report("gen.conflicts", "lowest member's grid and layers, non-spatial and block-on-slow win, warnings capped");
}

}  // namespace

int main()
{
    properties();
    shuffled_input();
    repeated_and_threaded();
    axis_conventions();
    conflicts();
    return finish();
}
