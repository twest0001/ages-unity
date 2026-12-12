// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The library from outside: descriptor, bad arguments and stale handles, and
// that a failed allocation leaves a usable context that frees everything.
#include "materials_test.hpp"

using test::Fixture;

namespace {

int g_budget = -1;  // allocations left; -1 = unlimited

ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    static_cast<std::vector<uint8_t>*>(user)->insert(static_cast<std::vector<uint8_t>*>(user)->end(), p, p + size);
    return AGES_OK;
}

void* AGES_CALL limited_alloc(void* user, uint64_t size, uint64_t align, uint32_t tag)
{
    if (g_budget == 0) return nullptr;
    if (g_budget > 0) --g_budget;
    return test::mem_alloc(user, size, align, tag);
}

}  // namespace

int main()
{
    test::section("descriptor", [] {
        Fixture fx;
        CHECK(!strcmp(fx.desc->name, "materials"));
        CHECK(fx.desc->abi_major == AGES_ABI_MAJOR);
        CHECK(fx.api->version == AGES_MAT_API_MINOR && fx.api->size == sizeof(ages_materials_api));
        int64_t v = 0;
        CHECK(fx.desc->query(fx.ctx, "max_closures", &v) == AGES_OK && v == AGES_MAT_MAX_CLOSURES);
        CHECK(fx.desc->query(fx.ctx, "gpu_layout", &v) == AGES_OK && v == int64_t(sizeof(ages_mat_gpu_slab)));
        CHECK(fx.desc->query(fx.ctx, "nothing", &v) == AGES_ERR_NOT_FOUND);
    });

    test::section("bad arguments and stale handles", [] {
        Fixture fx;
        ages_mat_instance i = {}, none = {};
        CHECK(fx.api->instance_create(nullptr, test::kPaint, nullptr, &i) == AGES_ERR_INVALID_ARG);
        CHECK(fx.api->instance_create(fx.ctx, test::kPaint, nullptr, nullptr) == AGES_ERR_INVALID_ARG);
        CHECK(fx.api->layer_set(fx.ctx, 0, nullptr) == AGES_ERR_INVALID_ARG);
        CHECK(fx.api->blend_set(fx.ctx, 11, nullptr) == AGES_ERR_INVALID_ARG);
        CHECK(fx.api->material_set(fx.ctx, 102, nullptr) == AGES_ERR_INVALID_ARG);
        CHECK(fx.api->instance_set_params(fx.ctx, none, nullptr, 0) == AGES_ERR_INVALID_HANDLE);

        CHECK(fx.api->instance_create(fx.ctx, test::kPaint, nullptr, &i) == AGES_OK);
        CHECK(fx.api->instance_destroy(fx.ctx, i) == AGES_OK);
        ages_mat_compiled c = {};
        c.size = sizeof(c);
        c.version = AGES_MAT_COMPILED_VERSION;
        CHECK(fx.api->instance_info(fx.ctx, i, &c) == AGES_ERR_INVALID_HANDLE);
        uint32_t n = 0;
        ages_mat_f4 one;
        CHECK(fx.api->instance_write_params(fx.ctx, i, &one, 1, &n) == AGES_ERR_INVALID_HANDLE);
        CHECK(fx.api->instance_reset(fx.ctx, i) == AGES_ERR_INVALID_HANDLE);

        // A batch skips the stale item and applies the rest.
        ages_mat_instance live = {};
        CHECK(fx.api->instance_create(fx.ctx, test::kPaint, nullptr, &live) == AGES_OK);
        const ages_mat_instance two[2] = {i, live};
        const ages_mat_param p[2] = {Fixture::attr(0x01, AGES_MAT_ATTR_ROUGHNESS, 0.2f),
                                     Fixture::attr(0x01, AGES_MAT_ATTR_ROUGHNESS, 0.7f)};
        uint32_t skipped = 0;
        CHECK(fx.api->set_params_batch(fx.ctx, two, p, 2, &skipped) == AGES_OK && skipped == 1);
        CHECK(fx.block(live)[2 + 1].w == 0.7f);
    });

    test::section("the up axis changes only the block header", [] {
        std::vector<ages_mat_f4> blocks[2];
        std::vector<uint8_t> states[2];
        for (int y_up = 0; y_up < 2; ++y_up) {
            Fixture fx;
            if (y_up) fx.space.up = {0, 1, 0};  // read when the block is written
            ages_mat_instance i = {};
            CHECK(fx.api->instance_create(fx.ctx, test::kRusted, nullptr, &i) == AGES_OK);
            blocks[y_up] = fx.block(i);
            const ages_writer w = {&states[y_up], append};
            CHECK(fx.desc->state_save(fx.ctx, &w) == AGES_OK);
        }
        CHECK(states[0] == states[1]);
        CHECK(blocks[0].size() == blocks[1].size());
        CHECK(blocks[0][1].z == 1.0f && blocks[1][1].y == 1.0f);
        for (size_t k = 0; k < blocks[0].size(); ++k)
            if (k != 1) CHECK(!memcmp(&blocks[0][k], &blocks[1][k], sizeof(blocks[0][k])));
    });

    // Fail the k-th allocation after init, for every k until the script succeeds.
    test::section("allocation failure", [] {
        bool finished = false;
        for (int k = 0; k < 400 && !finished; ++k) {
            const long before = test::g_live;
            {
                Fixture fx(false);
                fx.host.mem_alloc = limited_alloc;  // the context keeps a pointer to fx.host
                g_budget = k;
                ages_mat_layer_desc l = {};
                l.size = sizeof(l);
                l.version = AGES_MAT_LAYER_DESC_VERSION;
                l.uv_scale[0] = l.uv_scale[1] = 1;
                const ages_mat_entry e = {test::kBase, 0, 0, 0};
                ages_mat_instance i = {};
                ages_result r = fx.api->layer_set(fx.ctx, test::kBase, &l);
                if (r == AGES_OK) r = fx.material(test::kPaint, &e, 1);
                if (r == AGES_OK) r = fx.api->instance_create(fx.ctx, test::kPaint, nullptr, &i);
                if (r == AGES_OK) {
                    const ages_mat_param p = Fixture::attr(0x01, AGES_MAT_ATTR_ROUGHNESS, 0.3f);
                    r = fx.api->instance_set_params(fx.ctx, i, &p, 1);
                }
                CHECK(r == AGES_OK || r == AGES_ERR_OUT_OF_MEMORY);
                finished = r == AGES_OK;
                g_budget = -1;
                ages_mat_stats s = {};
                s.size = sizeof(s);
                s.version = AGES_MAT_STATS_VERSION;
                CHECK(fx.api->stats(fx.ctx, &s) == AGES_OK);
            }
            CHECK(test::g_live == before);
        }
        CHECK(finished);
    });

    CHECK(test::g_live == 0);
    return test::done();
}
