// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The result does not depend on how items are split or ordered.
#include "hair_test.hpp"

int main()
{
    {
        test::Fixture whole, split;
        for (int i = 0; i < 60; ++i) {
            whole.transform.pos.y = split.transform.pos.y = 2.0f * sinf((float)i * 0.2f);
            whole.step();
            const ages_hair_frame_input in = split.input(1.0f / 60.0f);
            ages_hair_frame_info info = {};
            info.size = sizeof(info);
            info.version = AGES_HAIR_STRUCT_VERSION;
            CHECK(split.api->frame_begin(split.ctx, &in, 1u, &info) == AGES_OK);
            for (uint32_t item = info.item_count; item > 0u; --item)
                CHECK(split.api->simulate_range(split.ctx, item - 1u, item) == AGES_OK);
            CHECK(split.api->frame_end(split.ctx, nullptr) == AGES_OK);
            CHECK(memcmp(whole.deltas.data(), split.deltas.data(),
                         whole.deltas.size() * sizeof(ages_hair_gpu_guide_delta)) == 0);
        }
    }
    return test::done("range_split_invariance");
}
