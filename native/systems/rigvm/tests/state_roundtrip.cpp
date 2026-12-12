// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "rigvm_test.hpp"

using namespace rv_test;

int main()
{
    Lib lib;
    Blob h, program;
    lib.chain(3, h);
    lib.add(kHierarchy, h);
    CHECK(loop_graph().compile(lib, program) == AGES_OK);
    lib.add(kProgram, program);

    const std::vector<ages_transform> in = rest_pose(3);
    std::vector<ages_transform> out;
    const ages_rigvm_instance inst = lib.instance(kProgram);
    CHECK(lib.run(inst, in, out) == AGES_OK);

    Blob state;
    const ages_writer w = state.writer();
    CHECK(lib.desc->state_save(lib.ctx, &w) == AGES_OK);
    CHECK(lib.run(inst, in, out) == AGES_OK);
    CHECK(read_count(lib, inst) == 10);
    CHECK(lib.desc->state_load(lib.ctx, state.data, state.size) == AGES_OK);
    CHECK(read_count(lib, inst) == 5);  // the handle survives the load
    CHECK(lib.run(inst, in, out) == AGES_OK);
    CHECK(read_count(lib, inst) == 10);

    // Truncated state is refused and leaves no instances.
    CHECK(lib.desc->state_load(lib.ctx, state.data, state.size / 2) < 0);
    CHECK(lib.api->instance_reset(lib.ctx, inst) == AGES_ERR_INVALID_HANDLE);
    return 0;
}
