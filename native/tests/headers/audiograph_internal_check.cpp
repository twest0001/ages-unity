// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Compile check of the audiograph internal C++ contracts (op framework, trigger).
#include "src/ag_op.hpp"
#include "ag/trigger.hpp"

namespace {
int count_spans()
{
    ages::ag::Trigger t;
    t.init(480, true);
    t.trigger_frame(100);
    t.trigger_frame(1000);
    int spans = 0;
    t.execute_block([&](int32_t, int32_t) { ++spans; }, [&](int32_t, int32_t) { ++spans; });
    t.advance_block();
    ages::ag::Carver c{nullptr, 0, 0};
    (void)c.take<float>(480);
    return spans + t.num() + (c.ok() ? 0 : 100);
}
} // namespace

int ages_audiograph_internal_check();
int ages_audiograph_internal_check() { return count_spans(); }
