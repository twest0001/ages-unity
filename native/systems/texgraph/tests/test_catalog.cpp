// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Every op and pin of the catalogue can be queried and is within the ABI limits.
#include "tg_test.hpp"

int main()
{
    test::section("catalogue", [] {
        test::Fixture fx;
        uint32_t count = 0;
        CHECK(fx.api->op_count(fx.ctx, &count) == AGES_OK && count > 20);
        for (uint32_t op = 0; op < count; ++op) {
            ages_tg_op_info info = {};
            info.size = sizeof(info);
            info.version = AGES_TG_OP_INFO_VERSION;
            CHECK(fx.api->op_info(fx.ctx, op, &info) == AGES_OK);
            CHECK(info.input_count <= AGES_TG_MAX_OP_INPUTS && info.param_count <= AGES_TG_MAX_OP_PARAMS);
            CHECK(info.kind_id == ages_name_id(info.name));
            for (uint32_t p = 0; p < info.input_count + info.param_count; ++p) {
                ages_tg_pin_info pin = {};
                pin.size = sizeof(pin);
                pin.version = AGES_TG_PIN_INFO_VERSION;
                CHECK(fx.api->op_pin(fx.ctx, op, p, &pin) == AGES_OK);
                CHECK(pin.name && pin.name[0]);
                CHECK(pin.min_value <= pin.max_value);
                CHECK((pin.pin_class == AGES_TG_PIN_INPUT) == (p < info.input_count));
            }
        }
        ages_tg_op_info bad = {};
        bad.size = sizeof(bad);
        CHECK(fx.api->op_info(fx.ctx, count, &bad) != AGES_OK);
    });
    CHECK(test::g_live == 0);
    return test::done();
}
