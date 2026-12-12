// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: a copy loaded at any frame must behave as the original does, and
// damaged blobs must be refused or load into something safe.
// GCC 15 reports a false out-of-bounds fill inside std::vector::resize (shared mutate helper).
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Warray-bounds"
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif
#include <vector>

#include "../../sobj/tests/test_host.hpp"
#include "uiflow_fixture.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

const ages_plugin_desc* g_desc;
const ages_uiflow_api* g_api;

void record(void* user, const void* data, uint64_t size)
{
    std::vector<uint8_t>& bytes = *static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    bytes.insert(bytes.end(), p, p + size);
}

ages_plugin_ctx* make(bool with_catalog = true)
{
    ages_plugin_ctx* ctx = nullptr;
    CHECK(g_desc->init(test::host(), &ctx) == AGES_OK);
    if (with_catalog) CHECK(fix_register(g_api, ctx) == AGES_OK);
    return ctx;
}

void test_round_trip()
{
    // 8, 93, 135: mid transition. 35, 60: mid hold. 42: rolling back.
    const uint32_t cuts[] = { 1, 8, 35, 42, 60, 93, 135, 149 };
    for (uint32_t cut : cuts) {
        ages_plugin_ctx* a = make();
        fix_session s;
        std::vector<uint8_t> skip, from_a, from_b;
        CHECK(fix_setup(g_api, a, &s) == AGES_OK);
        for (uint32_t f = 0; f < cut; ++f) CHECK(fix_frame(g_api, a, &s, f, &skip, record) == AGES_OK);
        const test::Bytes blob = test::save_state(g_desc, a);
        ages_plugin_ctx* b = make();
        CHECK(g_desc->state_load(b, blob.data(), blob.size()) == AGES_OK);
        fix_session copy = s;
        for (uint32_t f = cut; f < cut + 160; ++f) {
            CHECK(fix_frame(g_api, a, &s, f, &from_a, record) == AGES_OK);
            CHECK(fix_frame(g_api, b, &copy, f, &from_b, record) == AGES_OK);
        }
        CHECK(from_a == from_b);
        g_desc->shutdown(a);
        g_desc->shutdown(b);
    }
}

void test_refused()
{
    ages_plugin_ctx* a = make();
    fix_session s;
    std::vector<uint8_t> skip;
    CHECK(fix_setup(g_api, a, &s) == AGES_OK);
    for (uint32_t f = 0; f < 50; ++f) CHECK(fix_frame(g_api, a, &s, f, &skip, record) == AGES_OK);
    const test::Bytes blob = test::save_state(g_desc, a);

    ages_plugin_ctx* empty = make(false);
    CHECK(g_desc->state_load(empty, blob.data(), blob.size()) == AGES_ERR_NOT_FOUND);

    ages_plugin_ctx* b = make();
    test::Random rng(7);
    for (uint32_t i = 0; i < 10000; ++i) {
        test::Bytes bad = test::mutate(blob, rng);
        if (i & 1) test::reseal(bad);
        if (g_desc->state_load(b, bad.data(), bad.size()) == AGES_OK) CHECK(g_api->tick(b, FIX_DT) >= 0);
    }
    CHECK(g_desc->state_load(b, blob.data(), blob.size()) == AGES_OK);
    g_desc->shutdown(a);
    g_desc->shutdown(b);
    g_desc->shutdown(empty);
}

}  // namespace

int main()
{
    g_desc = ages_plugin_get(AGES_ABI_MAJOR);
    if (!g_desc) return 1;
    g_api = static_cast<const ages_uiflow_api*>(g_desc->api);
    test::g_quiet = true;
    test::section("uiflow.state_round_trip", test_round_trip);
    test::section("uiflow.state_refused", test_refused);
    test::section("uiflow.leaks", [] { CHECK(test::g_live == 0); });
    return test::g_failures ? 1 : 0;
}
