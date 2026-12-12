// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Compile: counts, budget folding, topology identity, the parameter block and
// document errors.
#include "materials_test.hpp"

using test::Fixture;

int main()
{
    test::section("counts and budget", [] {
        Fixture fx;
        ages_mat_instance full = {}, one = {};
        CHECK(fx.api->instance_create(fx.ctx, test::kPaint, nullptr, &full) == AGES_OK);
        ages_mat_compile_options o = {sizeof(o), AGES_MAT_COMPILE_OPTIONS_VERSION, 1, AGES_MAT_LAYER_ALL};
        CHECK(fx.api->instance_create(fx.ctx, test::kPaint, &o, &one) == AGES_OK);
        const ages_mat_compiled a = fx.compiled(full), b = fx.compiled(one);
        CHECK(a.closure_count == 2 && a.folded_ops == 0 && a.slab_count == 2 && a.blend_count == 0);
        CHECK(a.texture_count == 1 && a.param_f4_count == 2 + 2 * 9);
        // The folded clear coat leaves one closure and needs no blend.
        CHECK(b.closure_count == 1 && b.folded_ops == 1 && b.blend_count == 0);
        CHECK(a.topology_hash != b.topology_hash);
    });

    test::section("parameter edits keep the topology", [] {
        Fixture fx;
        ages_mat_instance i = {};
        CHECK(fx.api->instance_create(fx.ctx, test::kRusted, nullptr, &i) == AGES_OK);
        ages_mat_dirty dirty[4];
        uint32_t n = 0;
        CHECK(fx.api->take_dirty(fx.ctx, dirty, 4, &n) == AGES_OK && n == 1);
        CHECK(dirty[0].flags & AGES_MAT_DIRTY_TOPOLOGY);
        const uint64_t hash = fx.compiled(i).topology_hash;

        const ages_mat_param p = Fixture::attr(0x02, AGES_MAT_ATTR_ROUGHNESS, 0.9f);
        CHECK(fx.api->instance_set_params(fx.ctx, i, &p, 1) == AGES_OK);
        CHECK(fx.api->take_dirty(fx.ctx, dirty, 4, &n) == AGES_OK && n == 1);
        CHECK(dirty[0].flags == AGES_MAT_DIRTY_PARAMS);
        CHECK(fx.compiled(i).topology_hash == hash);
        // Slab 1 (entry 0x02), f0_roughness.w.
        CHECK(fx.block(i)[2 + 9 + 1].w == 0.9f);

        const ages_mat_texture_override t = {test::kTexMask, 900};
        CHECK(fx.api->instance_set_textures(fx.ctx, i, &t, 1) == AGES_OK);
        CHECK(fx.api->take_dirty(fx.ctx, dirty, 4, &n) == AGES_OK && n == 1);
        CHECK(dirty[0].flags == AGES_MAT_DIRTY_TEXTURES);
        CHECK(fx.compiled(i).topology_hash == hash);

        CHECK(fx.api->instance_set_layer(fx.ctx, i, 0x02, 0) == AGES_OK);
        CHECK(fx.compiled(i).topology_hash != hash);
        CHECK(fx.compiled(i).slab_count == 1);
    });

    test::section("sub-materials, cycles and errors", [] {
        Fixture fx;
        const ages_mat_entry outer[2] = {{test::kRust, 0, 0, 0},
                                         {test::kPaint, 0, AGES_MAT_OP_BLEND, AGES_MAT_ENTRY_SUBMATERIAL}};
        CHECK(fx.material(200, outer, 2) == AGES_OK);
        ages_mat_instance i = {};
        CHECK(fx.api->instance_create(fx.ctx, 200, nullptr, &i) == AGES_OK);
        // A blend of two closures becomes horizontal.
        CHECK(fx.compiled(i).closure_count == 3 && fx.compiled(i).slab_count == 3);

        const ages_mat_entry loop[1] = {{201, 0, 0, AGES_MAT_ENTRY_SUBMATERIAL}};
        CHECK(fx.material(201, loop, 1) == AGES_OK);
        ages_mat_instance bad = {};
        CHECK(fx.api->instance_create(fx.ctx, 201, nullptr, &bad) == AGES_MAT_ERR_CYCLE);
        CHECK(bad.id == 0);
        CHECK(fx.api->instance_create(fx.ctx, 999, nullptr, &bad) == AGES_MAT_ERR_MISSING_ASSET);

        // Removing a layer keeps the last block and reports the failure.
        const std::vector<ages_mat_f4> before = fx.block(i);
        CHECK(fx.api->layer_remove(fx.ctx, test::kRust) == AGES_OK);
        ages_mat_dirty dirty[4];
        uint32_t n = 0;
        CHECK(fx.api->take_dirty(fx.ctx, dirty, 4, &n) == AGES_OK && n == 1);
        CHECK((dirty[0].flags & AGES_MAT_DIRTY_FAILED) && dirty[0].error == AGES_MAT_ERR_MISSING_ASSET);
        const std::vector<ages_mat_f4> after = fx.block(i);
        CHECK(after.size() == before.size() && !memcmp(after.data(), before.data(), before.size() * sizeof(before[0])));
    });

    CHECK(test::g_live == 0);
    return test::done();
}
