// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bad arguments are refused and change nothing.
#include "hair_test.hpp"

int main()
{
    {
        test::Fixture fx;
        ages_hair_params p = fx.params();
        const ages_hair_params before = p;
        p.air_drag = NAN;
        CHECK(fx.api->instance_set_params(fx.ctx, fx.inst, &p) == AGES_ERR_INVALID_ARG);
        p = before;
        p.solver = AGES_HAIR_SOLVER_RODS;
        CHECK(fx.api->instance_set_params(fx.ctx, fx.inst, &p) == AGES_ERR_UNSUPPORTED);
        const ages_hair_params after = fx.params();
        CHECK(memcmp(&before, &after, sizeof(before)) == 0);

        CHECK(fx.api->asset_unregister(fx.ctx, 1u) == AGES_ERR_STATE); // in use
        CHECK(fx.api->asset_register(fx.ctx, 1u, fx.blob.data(), fx.blob.size()) == AGES_ERR_STATE);
        CHECK(fx.api->asset_register(fx.ctx, 2u, fx.blob.data(), fx.blob.size() - 1u) != AGES_OK);

        ages_hair_frame_info info = {};
        info.size = sizeof(info);
        info.version = AGES_HAIR_STRUCT_VERSION;
        ages_hair_frame_input in = fx.input(1.0f / 60.0f);
        in.out_deltas.count -= 1u;
        CHECK(fx.api->frame_begin(fx.ctx, &in, 1u, &info) == AGES_ERR_INVALID_ARG);
        in = fx.input(-1.0f);
        CHECK(fx.api->frame_begin(fx.ctx, &in, 1u, &info) == AGES_ERR_INVALID_ARG);
        const ages_hair_frame_input twice[2] = {fx.input(0.01f), fx.input(0.01f)};
        CHECK(fx.api->frame_begin(fx.ctx, twice, 2u, &info) == AGES_ERR_INVALID_ARG);
        CHECK(fx.api->simulate_range(fx.ctx, 0u, 1u) == AGES_ERR_STATE);
        CHECK(fx.api->frame_end(fx.ctx, nullptr) == AGES_ERR_STATE);

        CHECK(fx.api->instance_destroy(fx.ctx, fx.inst) == AGES_OK);
        CHECK(fx.api->instance_destroy(fx.ctx, fx.inst) == AGES_ERR_INVALID_HANDLE);
        CHECK(fx.api->asset_unregister(fx.ctx, 1u) == AGES_OK);
    }
    return test::done("validation");
}
