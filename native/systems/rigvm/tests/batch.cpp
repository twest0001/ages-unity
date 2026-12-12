// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Splitting a frame into ranges gives the same poses; an instance listed twice
// is refused.
#include "rigvm_test.hpp"

using namespace rv_test;

int main()
{
    Lib lib;
    Blob h, program;
    lib.chain(3, h);
    lib.add(kHierarchy, h);
    CHECK(set_root_graph().compile(lib, program) == AGES_OK);
    lib.add(kProgram, program);

    constexpr uint32_t kCount = 8;
    const std::vector<ages_transform> in = rest_pose(3);
    std::vector<ages_transform> out(kCount * 3);
    ages_rigvm_item items[kCount] = {};
    for (uint32_t i = 0; i < kCount; ++i) {
        items[i].inst = lib.instance(kProgram);
        items[i].in_local = in.data();
        items[i].out_local = &out[i * 3];
        items[i].root_to_world = transform(0, 0, 0);
        items[i].bone_count = 3;
    }
    ages_rigvm_frame frame = {sizeof frame, AGES_RIGVM_FRAME_VERSION, kCount, 0, items};
    CHECK(lib.api->frame_begin(lib.ctx, &frame) == AGES_OK);
    for (uint32_t i = kCount; i > 0; --i) lib.api->evaluate_range(lib.ctx, &frame, i - 1, i, 0);
    CHECK(lib.api->frame_end(lib.ctx, &frame) == AGES_OK);
    for (uint32_t i = 0; i < kCount; ++i) {
        CHECK(items[i].result == AGES_OK);
        CHECK(memcmp(&out[0], &out[i * 3], 3 * sizeof(ages_transform)) == 0);
    }
    items[1].inst = items[0].inst;
    CHECK(lib.api->frame_begin(lib.ctx, &frame) == AGES_ERR_INVALID_ARG);
    return 0;
}
