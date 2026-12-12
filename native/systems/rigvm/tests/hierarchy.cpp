// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "rigvm_test.hpp"

using namespace rv_test;

int main()
{
    Lib lib;
    Blob h;
    lib.chain(4, h);
    lib.add(kHierarchy, h);

    ages_rigvm_element_info info[4];
    uint32_t count = 0;
    CHECK(lib.api->hierarchy_elements(lib.ctx, kHierarchy, info, 4, &count) == AGES_OK);
    CHECK(count == 4);
    for (uint32_t i = 0; i < 4; ++i) {
        CHECK(info[i].parent == static_cast<int32_t>(i) - 1);
        CHECK(info[i].bone_index == static_cast<int32_t>(i));
    }

    // A parent that is not an earlier element is refused.
    ages_rigvm_element_desc bad = {};
    bad.name = "a";
    bad.kind = AGES_RIGVM_ELEMENT_BONE;
    bad.parent = 0;
    bad.initial_local = transform(0, 0, 0);
    bad.initial_value = transform(0, 0, 0);
    ages_rigvm_hierarchy_desc d = {sizeof d, AGES_RIGVM_HIERARCHY_DESC_VERSION, 1, 0, &bad};
    Blob out;
    const ages_writer w = out.writer();
    CHECK(lib.api->hierarchy_cook(lib.ctx, &d, &w) < 0);
    CHECK(lib.api->asset_unregister(lib.ctx, kHierarchy) == AGES_OK);
    return 0;
}
