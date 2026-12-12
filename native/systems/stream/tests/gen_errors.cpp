// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bad input, 500 fuzzed inputs, two-call sizing, strides and out-of-memory.
#include <functional>

#include "tests/gen_world.hpp"

namespace {

using namespace gentest;

constexpr uint32_t kNone = AGES_STREAM_NONE;

Input small_scene()
{
    Input in;
    in.grids = {grid("main", AGES_STREAM_GRID_LOOSE, 100.0f), grid("far", AGES_STREAM_GRID_LOOSE, 400.0f,
                                                                   AGES_STREAM_GRID_PROXY)};
    in.layers = {{ages_name_id("a"), kNone, AGES_STREAM_ACTIVATED, 0}, {ages_name_id("b"), 0, 0, 0}};
    in.layer_indices = {1, 0};
    in.proxy_layers = {{ages_name_id("p"), 1, kNone, AGES_STREAM_PROXY_LAYER_SPATIAL}};
    in.objects = {object(box(0, 0, 0, 10, 10, 10), 0, AGES_STREAM_OBJ_SPATIAL, 0),
                  object(box(200, 0, 0, 210, 10, 10), 0, AGES_STREAM_OBJ_SPATIAL, 0)};
    in.objects[0].layer_count = 2;
    in.refs = {{0, 1}};
    return in;
}

void bad_fields()
{
    Host host;
    int cases = 0;
    auto refused = [&](const char* what, const std::function<void(Input&)>& change) {
        Input in = small_scene();
        change(in);
        const Result r = run(host, in);
        if (r.code != AGES_ERR_INVALID_ARG) fprintf(stderr, "%s: result %d\n", what, r.code);
        EXPECT(r.code == AGES_ERR_INVALID_ARG);
        EXPECT(host.live == 0);
        ++cases;
    };
    EXPECT(run(host, small_scene()).code == AGES_OK);

    refused("unknown grid", [](Input& in) { in.objects[0].grid = 2; });
    refused("grid none", [](Input& in) { in.objects[0].grid = kNone; });
    refused("object on a proxy grid", [](Input& in) { in.objects[0].grid = 1; });
    refused("layer range", [](Input& in) { in.objects[0].layer_count = 3; });
    refused("layer_count overflow", [](Input& in) { in.objects[1].layer_first = 1, in.objects[1].layer_count = kNone; });
    refused("layer_first overflow", [](Input& in) { in.objects[1].layer_first = kNone, in.objects[1].layer_count = 2; });
    refused("layer index", [](Input& in) { in.layer_indices[0] = 2; });
    refused("proxy layer", [](Input& in) { in.objects[0].proxy_layer = 1; });
    refused("object flags", [](Input& in) { in.objects[0].flags = 8; });
    refused("NaN bounds", [](Input& in) { in.objects[0].bounds.max.y = NAN; });
    refused("infinite bounds", [](Input& in) { in.objects[0].bounds.max.x = INFINITY; });
    refused("inverted bounds", [](Input& in) { in.objects[0].bounds.min.x = 20; });
    refused("too far", [](Input& in) { in.objects[0].bounds = box(1e30f, 0, 0, 1e30f, 1, 1), in.refs.clear(); });
    refused("too far, square", [](Input& in) {
        in.grids[0].kind = AGES_STREAM_GRID_SQUARE;
        in.objects[0].bounds = box(1e30f, 0, 0, 1e30f, 1, 1);
    });
    refused("ref from", [](Input& in) { in.refs[0].from = 2; });
    refused("ref to", [](Input& in) { in.refs[0].to = kNone; });
    refused("grid kind", [](Input& in) { in.grids[0].kind = 3; });
    refused("cell size 0", [](Input& in) { in.grids[0].cell_size = 0; });
    refused("cell size NaN", [](Input& in) { in.grids[0].cell_size = NAN; });
    refused("loading range", [](Input& in) { in.grids[0].loading_range = -1; });
    refused("origin", [](Input& in) { in.grids[0].origin.x = INFINITY; });
    refused("grid flags", [](Input& in) { in.grids[0].flags = 1u << 5; });
    refused("proxy source self", [](Input& in) { in.grids[1].proxy_source_grid = 1; });
    refused("proxy source range", [](Input& in) { in.grids[1].proxy_source_grid = 2; });
    refused("grid names", [](Input& in) { in.grids[1].name_id = in.grids[0].name_id; });
    refused("layer names", [](Input& in) { in.layers[1].name_id = in.layers[0].name_id; });
    refused("layer parent", [](Input& in) { in.layers[1].parent = 2; });
    refused("layer own parent", [](Input& in) { in.layers[1].parent = 1; });
    refused("layer state", [](Input& in) { in.layers[0].initial_state = 3; });
    refused("proxy layer grid", [](Input& in) { in.proxy_layers[0].grid = 2; });
    refused("proxy layer on content grid", [](Input& in) { in.proxy_layers[0].grid = 0; });
    refused("proxy layer parent", [](Input& in) { in.proxy_layers[0].parent = 1; });
    refused("proxy layer flags", [](Input& in) { in.proxy_layers[0].flags = 2; });
    refused("layout flags", [](Input& in) { in.flags = 2; });
    refused("bounds mode", [](Input& in) { in.bounds_mode = 3; });
    refused("too many grids", [](Input& in) { in.grids.resize(65, in.grids[0]); });

    char detail[64];
    snprintf(detail, sizeof detail, "%d bad fields give AGES_ERR_INVALID_ARG", cases);
    report("gen.errors.fields", detail);
}

void bad_calls()
{
    Host host;
    const Input in = small_scene();
    const ages_stream_gen_input good = in.desc();
    ages_stream_gen_output out = empty_output();
    auto call = [&](const ages_stream_gen_input& d, ages_stream_gen_output& o) {
        return ages::stream::generate(&host.api, &d, &o);
    };
    EXPECT(ages::stream::generate(nullptr, &good, &out) == AGES_ERR_INVALID_ARG);
    EXPECT(ages::stream::generate(&host.api, nullptr, &out) == AGES_ERR_INVALID_ARG);
    EXPECT(ages::stream::generate(&host.api, &good, nullptr) == AGES_ERR_INVALID_ARG);

    ages_stream_gen_input d = good;
    d.size -= 1;
    EXPECT(call(d, out) == AGES_ERR_INVALID_ARG);
    d = good;
    d.version = 2;
    EXPECT(call(d, out) == AGES_ERR_VERSION);
    ages_stream_gen_output small = empty_output();
    small.size = 8;
    EXPECT(call(good, small) == AGES_ERR_INVALID_ARG);

    d = good;
    d.objects.stride = sizeof(ages_stream_gen_object) - 1;
    EXPECT(call(d, out) == AGES_ERR_INVALID_ARG);
    d = good;
    d.grids.data = nullptr;
    EXPECT(call(d, out) == AGES_ERR_INVALID_ARG);
    d = good;
    d.objects.count = 1ull << 40;
    EXPECT(call(d, out) == AGES_ERR_INVALID_ARG);

    uint32_t word = 0;
    out = empty_output();
    out.object_cells = ages_view{&word, 2, 2, 0};
    EXPECT(call(good, out) == AGES_ERR_INVALID_ARG);

    out = empty_output();
    host.space.up = {0, 0.5f, 0};
    EXPECT(call(good, out) == AGES_ERR_UNSUPPORTED);
    host.space.up = {1, 0, 0};  // same axis as right
    EXPECT(call(good, out) == AGES_ERR_UNSUPPORTED);
    EXPECT(host.live == 0);
    report("gen.errors.calls", "null, size, version, views, strides and space are refused");
}

// 500 inputs with one or two words overwritten, counts cut or strides changed.
void fuzz()
{
    const Input base = random_world(5, true);
    ages::Rng rng(0xf022);
    uint32_t ok = 0, invalid = 0;
    for (int i = 0; i < 500; ++i) {
        Host host;
        Input in = base;
        const uint32_t kind = rng.next_below(8);
        auto scribble = [&](auto& v) {
            if (v.empty()) return;
            const uint32_t words = uint32_t(v.size() * sizeof v[0] / 4);
            const uint32_t values[] = {0u,          1u,          2u,          64u,         0xFFFFFFFFu, 0x7FFFFFFFu,
                                       0x80000000u, 0x7FC00000u, 0x7F800000u, 0x7F7FFFFFu, 1u << 30,    rng.next()};
            const uint32_t value = values[rng.next_below(12)];
            memcpy(reinterpret_cast<char*>(v.data()) + 4 * rng.next_below(words), &value, 4);
        };
        for (uint32_t k = 0; k <= rng.next_below(2); ++k) {
            switch (kind) {
            case 0: scribble(in.grids); break;
            case 1: scribble(in.layers); break;
            case 2: scribble(in.layer_indices); break;
            case 3:
            case 4: scribble(in.objects); break;
            case 5: scribble(in.refs); break;
            case 6: scribble(in.proxy_layers); break;
            default: break;
            }
        }
        Result r;
        if (kind == 7) {  // cut a count below the data
            const uint32_t which = rng.next_below(4);
            if (which == 0) in.grids.resize(rng.next_below(uint32_t(in.grids.size())));
            if (which == 1) in.layers.resize(rng.next_below(uint32_t(in.layers.size())));
            if (which == 2) in.layer_indices.resize(rng.next_below(uint32_t(in.layer_indices.size()) + 1));
            if (which == 3) in.objects.resize(rng.next_below(uint32_t(in.objects.size())));
        }
        r = run(host, in);
        EXPECT(r.code == AGES_OK || r.code == AGES_ERR_INVALID_ARG);
        EXPECT(host.live == 0);
        if (r.code == AGES_OK) {
            ++ok;
            for (uint32_t c : r.object_cells) EXPECT(c < r.cells.size());
            for (const ages_stream_proxy_desc& p : r.proxies)
                EXPECT(p.source_cell < r.cells.size() && p.proxy_cell < r.cells.size());
        } else {
            ++invalid;
        }
    }
    EXPECT(ok > 0 && invalid > 0);
    char detail[96];
    snprintf(detail, sizeof detail, "500 fuzzed inputs, no crash or leak: %u accepted, %u refused", ok, invalid);
    report("gen.errors.fuzz", detail);
}

template <class T>
struct Guarded {  // a strided buffer with a recognisable fill
    std::vector<uint8_t> bytes;
    uint64_t stride;
    Guarded(uint64_t count, uint64_t stride_) : bytes(count * stride_ + 1, 0xAB), stride(stride_) {}
    ages_view view(uint64_t count) { return ages_view{bytes.data() + 1, count, uint32_t(stride), 0}; }  // unaligned
    bool untouched() const
    {
        for (uint8_t b : bytes)
            if (b != 0xAB) return false;
        return true;
    }
    T at(uint64_t i) const
    {
        T v;
        memcpy(&v, bytes.data() + 1 + i * stride, sizeof v);
        return v;
    }
};

void sizing()
{
    Host host;
    const Input in = random_world(3, true);
    const Result want = run(host, in);
    REQUIRE(want.code == AGES_OK && !want.proxies.empty() && !want.layer_indices.empty());
    const uint64_t n = in.objects.size(), cells = want.cells.size(), indices = want.layer_indices.size(),
                   proxies = want.proxies.size();
    const ages_stream_gen_input desc = in.desc();

    ages_stream_gen_output out = empty_output();
    EXPECT(ages::stream::generate(&host.api, &desc, &out) == AGES_ERR_BUFFER_TOO_SMALL);
    EXPECT(out.cell_count == cells && out.layer_index_count == indices && out.proxy_count == proxies &&
           out.cluster_count == want.cluster_count);

    Guarded<ages_stream_cell_desc> gc(cells, sizeof(ages_stream_cell_desc) + 7);
    Guarded<uint32_t> gi(indices, 9), go(n, 5), gk(n, 6);
    Guarded<ages_stream_proxy_desc> gp(proxies, sizeof(ages_stream_proxy_desc) + 3);
    // Any one view too small: nothing is written.
    for (int short_one = 0; short_one < 5; ++short_one) {
        out = empty_output();
        out.cells = gc.view(cells - (short_one == 0));
        out.layer_indices = gi.view(indices - (short_one == 1));
        out.proxies = gp.view(proxies - (short_one == 2));
        out.object_cells = go.view(n - (short_one == 3));
        out.object_clusters = gk.view(n - (short_one == 4));
        EXPECT(ages::stream::generate(&host.api, &desc, &out) == AGES_ERR_BUFFER_TOO_SMALL);
        EXPECT(out.cell_count == cells && out.proxy_count == proxies);
        EXPECT(gc.untouched() && gi.untouched() && gp.untouched() && go.untouched() && gk.untouched());
    }
    // Unaligned, strided buffers; object_clusters is optional.
    out = empty_output();
    out.cells = gc.view(cells);
    out.layer_indices = gi.view(indices);
    out.proxies = gp.view(proxies);
    out.object_cells = go.view(n);
    EXPECT(ages::stream::generate(&host.api, &desc, &out) == AGES_OK);
    EXPECT(gk.untouched());
    for (uint64_t i = 0; i < cells; ++i) {
        const ages_stream_cell_desc c = gc.at(i);
        EXPECT(memcmp(&c, &want.cells[i], sizeof c) == 0);
    }
    for (uint64_t i = 0; i < indices; ++i) EXPECT(gi.at(i) == want.layer_indices[i]);
    for (uint64_t i = 0; i < n; ++i) EXPECT(go.at(i) == want.object_cells[i]);
    for (uint64_t i = 0; i < proxies; ++i) {
        const ages_stream_proxy_desc p = gp.at(i);
        EXPECT(memcmp(&p, &want.proxies[i], sizeof p) == 0);
    }

    // Nothing in, nothing out.
    const Input none;
    const ages_stream_gen_input empty = none.desc();
    out = empty_output();
    EXPECT(ages::stream::generate(&host.api, &empty, &out) == AGES_OK);
    EXPECT(out.cell_count == 0 && out.proxy_count == 0 && out.cluster_count == 0);
    EXPECT(host.live == 0);
    report("gen.errors.sizing", "two-call counts, short views write nothing, strided buffers, empty input");
}

void out_of_memory()
{
    const Input in = random_world(3, true);
    long failed = 0;
    for (long allowed = 0;; allowed += allowed < 64 ? 1 : 7) {
        Host host;
        host.fail_after = allowed;
        const Result r = run(host, in);
        EXPECT(host.live == 0);
        if (r.code == AGES_OK) break;
        EXPECT(r.code == AGES_ERR_OUT_OF_MEMORY);
        ++failed;
        REQUIRE(allowed < 100000);
    }
    char detail[96];
    snprintf(detail, sizeof detail, "%ld failure points return OUT_OF_MEMORY without leaks", failed);
    report("gen.errors.out_of_memory", detail);
}

}  // namespace

int main()
{
    bad_fields();
    bad_calls();
    fuzz();
    sizing();
    out_of_memory();
    return finish();
}
