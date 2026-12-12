// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A looped and a one-shot render of a four-sample table.
#include "tests/am_fixture.hpp"

int main()
{
    Plugin p;
    const float samples[4] = {0.0f, 1.0f, 0.0f, -1.0f};
    CHECK(p.api->table_register(p.ctx, 7u, samples, 4u) == AGES_OK);

    float out[8] = {};
    ages_am_table_state state = {};
    ages_am_table_render render = {};
    render.size = sizeof render;
    render.version = 1;
    render.table_id = 7u;
    render.interpolation = AGES_AM_INTERP_LINEAR;
    render.frames = 8u;
    render.frequency = 1.0f; /* half a table sample per output sample */
    render.sample_rate = 8.0f;
    render.amplitude = 2.0f;
    render.offset = 1.0f;
    render.out = out;
    render.state = &state;
    CHECK(p.api->table_render(p.ctx, &render) == AGES_OK);
    const float looped[8] = {1.0f, 2.0f, 3.0f, 2.0f, 1.0f, 0.0f, -1.0f, 0.0f};
    for (int i = 0; i < 8; ++i) CHECK_NEAR(out[i], looped[i], 1e-5);
    CHECK_NEAR(state.index, 0.0f, 1e-5);

    state = ages_am_table_state{};
    render.flags = AGES_AM_TABLE_FLAG_ONE_SHOT;
    render.frequency = 2.0f; /* one table sample per output sample */
    CHECK(p.api->table_render(p.ctx, &render) == AGES_OK);
    CHECK(state.flags & AGES_AM_TABLE_STATE_FINISHED);
    CHECK_NEAR(out[3], -1.0f, 1e-5);
    CHECK_NEAR(out[4], 1.0f, 1e-5); /* the offset */

    CHECK(p.api->table_unregister(p.ctx, 7u) == AGES_OK);
    CHECK(p.api->table_render(p.ctx, &render) == AGES_ERR_NOT_FOUND);
    return 0;
}
