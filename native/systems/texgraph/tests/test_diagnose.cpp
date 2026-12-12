// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Broken graphs are reported with the right code and are never registered.
#include "tg_test.hpp"

namespace {

bool reports(test::Fixture& fx, const test::Graph& g, int32_t code)
{
    const std::vector<uint8_t> blob = g.build();
    ages_tg_diagnostic diags[16];
    uint32_t count = 0;
    CHECK(fx.api->graph_diagnose(fx.ctx, test::view(blob), diags, 16, &count) == AGES_OK);
    CHECK(fx.api->graph_register(fx.ctx, 9, test::view(blob)) != AGES_OK);
    for (uint32_t i = 0; i < count && i < 16; ++i)
        if (diags[i].code == code) return true;
    return false;
}

}  // namespace

int main()
{
    test::section("diagnose", [] {
        test::Fixture fx;
        {
            test::Graph g;
            const uint32_t a = g.node("invert"), b = g.node("invert");
            g.edge(a, 0, b);
            g.edge(b, 0, a);
            g.output("Out", a);
            CHECK(reports(fx, g, AGES_TG_ERR_CYCLE));
        }
        {
            test::Graph g;
            g.output("Out", g.node("no_such_node"));
            CHECK(reports(fx, g, AGES_TG_ERR_UNKNOWN_OP));
        }
        {
            test::Graph g;
            const uint32_t c = g.node("constant"), l = g.node("blur");
            g.edge(l, 1, c);  // pin 1 is the radius parameter
            g.output("Out", l);
            CHECK(reports(fx, g, AGES_TG_ERR_TYPE_MISMATCH));
        }
    });
    CHECK(test::g_live == 0);
    return test::done();
}
