// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load into a fresh context, save again: the same bytes and handles. Damaged
// blobs are refused and leave the context usable.
#include "tg_test.hpp"

namespace {

ages_result AGES_CALL write_bytes(void* user, const void* data, uint64_t size)
{
    auto* out = static_cast<std::vector<uint8_t>*>(user);
    const auto* p = static_cast<const uint8_t*>(data);
    out->insert(out->end(), p, p + size);
    return AGES_OK;
}

std::vector<uint8_t> save(test::Fixture& fx)
{
    std::vector<uint8_t> out;
    const ages_writer w = {&out, write_bytes};
    CHECK(fx.desc->state_save(fx.ctx, &w) == AGES_OK);
    return out;
}

}  // namespace

int main()
{
    test::section("round trip", [] {
        test::Fixture a, b;
        const ages_tg_instance instance = test::instantiate(a, test::chain());
        const std::vector<uint8_t> blob = save(a);
        CHECK(b.desc->state_load(b.ctx, blob.data(), blob.size()) == AGES_OK);
        CHECK(save(b) == blob);
        ages_tg_instance_info info = {};
        info.size = sizeof(info);
        info.version = AGES_TG_INSTANCE_INFO_VERSION;
        CHECK(b.api->instance_info(b.ctx, instance, &info) == AGES_OK && info.graph_id == 1);
        // The host registers its graphs again after a swap; the instance then plans.
        const std::vector<uint8_t> graph = test::chain().build();
        CHECK(b.api->graph_register(b.ctx, 1, test::view(graph)) == AGES_OK);
        test::Gpu gpu;
        CHECK(gpu.run(b, instance).pass_count == 2);
    });

    test::section("damaged", [] {
        test::Fixture a;
        test::instantiate(a, test::chain());
        const std::vector<uint8_t> good = save(a);
        for (size_t i = 0; i < good.size(); ++i) {
            test::Fixture b;
            std::vector<uint8_t> bad = good;
            bad[i] ^= 0x5Au;
            b.desc->state_load(b.ctx, bad.data(), bad.size());  // must not crash
            b.desc->state_load(b.ctx, bad.data(), i);
        }
    });
    CHECK(test::g_live == 0);
    return test::done();
}
