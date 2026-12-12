// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The scripted session of uiflow_fixture.h: it must run clean, be deterministic
// and leak nothing.
#include <vector>

#include "../../sobj/tests/test_host.hpp"
#include "uiflow_fixture.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

const ages_plugin_desc* g_desc;
const ages_uiflow_api* g_api;

struct Trace {
    std::vector<uint8_t> bytes;
    uint32_t types[32] = {};
};

void record(void* user, const void* data, uint64_t size)
{
    Trace& t = *static_cast<Trace*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    t.bytes.insert(t.bytes.end(), p, p + size);
    if (size == sizeof(ages_uiflow_event)) {
        ages_uiflow_event e;
        memcpy(&e, data, sizeof(e));
        if (e.type > 0 && e.type < 32) ++t.types[e.type];
    }
}

Trace run(uint32_t frames)
{
    Trace t;
    ages_plugin_ctx* ctx = nullptr;
    CHECK(g_desc->init(test::host(), &ctx) == AGES_OK);
    CHECK(fix_register(g_api, ctx) == AGES_OK);
    fix_session s;
    CHECK(fix_setup(g_api, ctx, &s) == AGES_OK);
    for (uint32_t f = 0; f < frames; ++f) CHECK(fix_frame(g_api, ctx, &s, f, &t, record) == AGES_OK);
    g_desc->shutdown(ctx);
    return t;
}

void test_session()
{
    const Trace a = run(600);
    const int32_t expected[] = {
        AGES_UIFLOW_EV_SCREEN_ACTIVATED, AGES_UIFLOW_EV_SCREEN_RELEASED,     AGES_UIFLOW_EV_TRANSITION_END,
        AGES_UIFLOW_EV_ACTION_FIRED,     AGES_UIFLOW_EV_HOLD_PRESSED,        AGES_UIFLOW_EV_HOLD_PROGRESS,
        AGES_UIFLOW_EV_HOLD_RELEASED,    AGES_UIFLOW_EV_INPUT_METHOD_CHANGED, AGES_UIFLOW_EV_FAMILY_CHANGED,
        AGES_UIFLOW_EV_ACTION_BAR_CHANGED,
    };
    for (int32_t type : expected) CHECK(a.types[type] > 0);
    const Trace b = run(600);
    CHECK(a.bytes == b.bytes);
}

}  // namespace

int main()
{
    g_desc = ages_plugin_get(AGES_ABI_MAJOR);
    if (!g_desc) return 1;
    g_api = static_cast<const ages_uiflow_api*>(g_desc->api);
    test::section("uiflow.session", test_session);
    test::section("uiflow.leaks", [] { CHECK(test::g_live == 0); });
    return test::g_failures ? 1 : 0;
}
