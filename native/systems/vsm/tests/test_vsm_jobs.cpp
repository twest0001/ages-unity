// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Outputs do not depend on how the RANGE calls are split, their order or which
// thread runs them.
#include <thread>

#include "tests/vsm_script.hpp"

using namespace test;

namespace {

constexpr uint32_t kFrames = 60;

std::vector<Bytes> run(uint32_t split)
{
    Vsm vsm;
    Script script;
    script.setup(vsm);
    std::vector<Bytes> out;
    for (uint32_t i = 0; i < kFrames; ++i) out.push_back(flatten(script.step(vsm, split)));
    return out;
}

void splits()
{
    const std::vector<Bytes> whole = run(0);
    size_t items = 0;
    for (const Bytes& b : whole) items += b.size();
    CHECK(items > kFrames * 10000);  // the script does produce work
    for (const uint32_t split : {1u, 3u, 7u, 64u}) {
        const std::vector<Bytes> other = run(split);
        for (uint32_t i = 0; i < kFrames; ++i) CHECK(other[i] == whole[i]);
    }
}

// The same ranges on real threads.
void threads()
{
    Vsm serial, parallel;
    Script a, b;
    a.setup(serial);
    b.setup(parallel);
    for (uint32_t i = 0; i < 40; ++i) {
        const FrameOut expected = a.step(serial);

        const uint32_t f = parallel.frame_number + 1;
        b.mutate(parallel, f);
        const std::vector<ages_vsm_view_light> pairs = b.pairs(f);
        const ages_vsm_frame_desc desc = { sizeof desc, AGES_VSM_FRAME_DESC_VERSION, ++parallel.frame_number, 0,
                                           pairs.data(), uint32_t(pairs.size()), 0 };
        ages_vsm_frame_info info;
        CHECK_OK(parallel.api->begin_frame(parallel.ctx, &desc, &info));
        std::vector<ages_vsm_invalidation_item> phases[2];
        for (int phase = 0; phase < 2; ++phase) {
            ages_vsm_invalidation_info inv;
            CHECK_OK(parallel.api->invalidation_begin(parallel.ctx, phase, &inv));
            std::vector<std::thread> workers;
            for (uint32_t w = 0; w < 4; ++w)
                workers.emplace_back([&, w] {
                    std::vector<ages_vsm_invalidation_item> part(size_t(inv.max_items_per_event) * 3 + 1);
                    const ages_view v = { part.data(), part.size(), sizeof part[0], 0 };
                    for (uint32_t begin = w * 3; begin < inv.event_count; begin += 12) {
                        const uint32_t end = begin + 3 < inv.event_count ? begin + 3 : inv.event_count;
                        uint32_t n = 0;
                        CHECK_OK(parallel.api->invalidation_range(parallel.ctx, phase, begin, end, w, &v, &n));
                    }
                });
            for (std::thread& t : workers) t.join();
            phases[phase].resize(inv.end_item_bound);
            uint32_t n = 0;
            const ages_view v = { phases[phase].data(), phases[phase].size(), sizeof phases[phase][0], 0 };
            CHECK_OK(parallel.api->invalidation_end(parallel.ctx, phase, v, &n));
            phases[phase].resize(n);
        }
        std::vector<std::thread> workers;
        for (uint32_t w = 0; w < 4; ++w)
            workers.emplace_back([&, w] {
                for (uint32_t p = w; p < desc.pair_count; p += 4)
                    CHECK_OK(parallel.api->setup_lights_range(parallel.ctx, p, p + 1, w));
            });
        for (std::thread& t : workers) t.join();
        CHECK_OK(parallel.api->commit_setup(parallel.ctx, &info));

        FrameOut got;
        got.info = info;
        got.bindings = parallel.fetch<ages_vsm_light_binding>(parallel.api->get_light_bindings,
                                                              info.light_binding_count);
        got.next = parallel.fetch<ages_vsm_next_data>(parallel.api->get_next_data, info.next_data_count);
        got.views = parallel.fetch<ages_vsm_raster_view>(parallel.api->get_raster_views, info.raster_view_count);
        got.dynamic = parallel.fetch<uint32_t>(parallel.api->get_dynamic_primitive_bits,
                                               info.dynamic_primitive_word_count);
        got.ids.resize(info.projection_record_count);
        got.records.resize(info.projection_record_count);
        uint32_t n = 0;
        CHECK_OK(parallel.api->get_projection_records(
            parallel.ctx, { got.ids.data(), got.ids.size(), 4, 0 },
            { got.records.data(), got.records.size(), AGES_VSM_PROJECTION_RECORD_SIZE, 0 }, &n));
        CHECK_OK(parallel.api->get_frame_constants(parallel.ctx, &got.constants));
        CHECK_OK(parallel.api->end_frame(parallel.ctx));
        got.pre = phases[0];
        got.post = phases[1];
        CHECK(flatten(got) == flatten(expected));
    }
}

}  // namespace

int main()
{
    section("outputs identical for range splits 1, 3, 7, 64", splits);
    section("outputs identical when ranges run on threads", threads);
    return finish();
}
