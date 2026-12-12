// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bad blobs are refused with the right code; effect lifetime rules.
#include "vfx_test.hpp"

namespace {

test::Effect base()
{
    ages_vfx_emitter_desc d = test::emitter();
    d.spawn_rate_min = d.spawn_rate_max = 10.0f;
    return test::Effect().add(d, {test::burst(0.0f, 4)});
}

template <class F>
ages_result with(test::Plugin& p, F&& change)
{
    test::Effect e = base();
    change(e.emitters[0]);
    return p.add_effect(1, e.blob());
}

template <class F>
ages_result patched(test::Plugin& p, F&& change)
{
    std::vector<uint8_t> blob = base().blob();
    change(*reinterpret_cast<ages_vfx_effect_blob_header*>(blob.data()));
    return p.add_effect(1, blob);
}

}  // namespace

int main()
{
    test::Plugin p;
    CHECK(p.add_effect(1, base().blob()) == AGES_OK);

    using H = ages_vfx_effect_blob_header;
    using D = ages_vfx_emitter_desc;
    CHECK(patched(p, [](H& h) { h.magic ^= 1; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(patched(p, [](H& h) { h.version = 2; }) == AGES_ERR_VERSION);
    CHECK(patched(p, [](H& h) { h.total_size += 16; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(patched(p, [](H& h) { h.emitter_count = 0; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(patched(p, [](H& h) { h.emitter_count = 1000; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(patched(p, [](H& h) { h.emitter_stride -= 4; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(patched(p, [](H& h) { h.emitters_offset += 4; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(patched(p, [](H& h) { h.bursts_offset = h.total_size; }) == AGES_ERR_CORRUPT_DATA);

    CHECK(with(p, [](D& d) { d.lifetime_max = NAN; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(with(p, [](D& d) { d.spawn_rate_min = 11.0f; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(with(p, [](D& d) { d.color_min[0] = 2.0f; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(with(p, [](D& d) {
              d.color_min[0] = 2.0f;
              d.flags = AGES_VFX_EMITTER_UNIFORM_COLOR;
          }) == AGES_OK);
    CHECK(with(p, [](D& d) { d.loop_duration = 0.0f; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(with(p, [](D& d) { d.burst_count = 2; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(with(p, [](D& d) { d.color_curve = 0; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(with(p, [](D& d) { d.max_particles = 0; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(with(p, [](D& d) { d._reserved[0] = 1; }) == AGES_ERR_CORRUPT_DATA);
    CHECK(with(p, [](D& d) {
              d.flags = AGES_VFX_EMITTER_CONE_VELOCITY;
              d.cone_inner_angle = 0.5f;  // wider than cone_angle (0)
          }) == AGES_ERR_CORRUPT_DATA);
    std::vector<uint8_t> cut = base().blob();
    cut.resize(cut.size() - 1);
    CHECK(p.add_effect(1, cut) == AGES_ERR_CORRUPT_DATA);
    CHECK(p.add_effect(0, base().blob()) == AGES_ERR_INVALID_ARG);

    ages_vfx_instance_desc id = test::Plugin::instance_desc(99, 1);
    ages_vfx_instance instance = {};
    CHECK(p.vfx->instance_create(p.ctx, p.world, &id, &instance) == AGES_ERR_NOT_FOUND);
    instance = p.spawn(1u);
    CHECK(p.vfx->effect_unregister(p.ctx, 1) == AGES_ERR_STATE);
    CHECK(p.vfx->instance_destroy(p.ctx, p.world, instance) == AGES_OK);
    CHECK(p.vfx->instance_destroy(p.ctx, p.world, instance) == AGES_ERR_INVALID_HANDLE);
    CHECK(p.vfx->effect_unregister(p.ctx, 1) == AGES_OK);
    CHECK(p.vfx->effect_unregister(p.ctx, 1) == AGES_ERR_NOT_FOUND);
    return test::done("vfx blob validation");
}
