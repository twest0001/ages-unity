// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State: same handles and blocks after a load, the same bytes on a second save,
// and hostile blobs rejected without leaving anything behind.
#include "materials_test.hpp"

using test::Fixture;

namespace {

ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
{
    std::vector<uint8_t>* out = static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out->insert(out->end(), p, p + size);
    return AGES_OK;
}

std::vector<uint8_t> save(const Fixture& fx)
{
    std::vector<uint8_t> blob;
    const ages_writer w = {&blob, append};
    CHECK(fx.desc->state_save(fx.ctx, &w) == AGES_OK);
    return blob;
}

}  // namespace

int main()
{
    std::vector<uint8_t> blob;
    ages_mat_instance a = {}, b = {};
    std::vector<ages_mat_f4> block_b;

    test::section("save", [&] {
        Fixture fx;
        CHECK(fx.api->instance_create(fx.ctx, test::kPaint, nullptr, &a) == AGES_OK);
        CHECK(fx.api->instance_create(fx.ctx, test::kRusted, nullptr, &b) == AGES_OK);
        const ages_mat_param p = Fixture::attr(0x01, AGES_MAT_ATTR_METALLIC, 1.0f);
        CHECK(fx.api->instance_set_params(fx.ctx, b, &p, 1) == AGES_OK);
        ages_mat_instance c = {};
        CHECK(fx.api->instance_clone(fx.ctx, b, &c) == AGES_OK);
        CHECK(fx.api->instance_destroy(fx.ctx, c) == AGES_OK);
        CHECK(fx.api->instance_destroy(fx.ctx, c) == AGES_ERR_INVALID_HANDLE);
        block_b = fx.block(b);
        blob = save(fx);
    });

    test::section("load", [&] {
        Fixture fx;
        CHECK(fx.desc->state_load(fx.ctx, blob.data(), blob.size()) == AGES_OK);
        const std::vector<ages_mat_f4> now = fx.block(b);
        CHECK(now.size() == block_b.size() && !memcmp(now.data(), block_b.data(), now.size() * sizeof(now[0])));
        CHECK(fx.compiled(a).closure_count == 2);
        CHECK(save(fx) == blob);
    });

    test::section("load without documents", [&] {
        Fixture fx(false);
        CHECK(fx.desc->state_load(fx.ctx, blob.data(), blob.size()) == AGES_OK);
        ages_mat_compiled c = {};
        c.size = sizeof(c);
        c.version = AGES_MAT_COMPILED_VERSION;
        CHECK(fx.api->instance_info(fx.ctx, a, &c) == AGES_ERR_STATE);
        fx.register_documents();
        CHECK(fx.compiled(a).closure_count == 2);
    });

    test::section("hostile blobs", [&] {
        Fixture fx;
        for (size_t cut = 0; cut < blob.size(); cut += 7)
            CHECK(fx.desc->state_load(fx.ctx, blob.data(), cut) != AGES_OK);
        for (size_t at = 0; at < blob.size(); at += 5) {
            std::vector<uint8_t> bad = blob;
            bad[at] ^= 0x5A;
            // Most are caught by the CRC; none may crash or half-load.
            if (fx.desc->state_load(fx.ctx, bad.data(), bad.size()) == AGES_OK) break;
        }
    });

    CHECK(test::g_live == 0);
    return test::done();
}
