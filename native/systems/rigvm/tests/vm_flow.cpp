// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include <math.h>
#include "rigvm_test.hpp"

using namespace rv_test;

int main()
{
    Lib lib;
    Blob h, set_blob, loop_blob;
    lib.chain(3, h);
    lib.add(kHierarchy, h);
    CHECK(set_root_graph().compile(lib, set_blob) == AGES_OK);
    CHECK(loop_graph().compile(lib, loop_blob) == AGES_OK);
    lib.add(kProgram, set_blob);
    lib.add(kProgram + 1, loop_blob);

    const std::vector<ages_transform> in = rest_pose(3);
    std::vector<ages_transform> out;

    const ages_rigvm_instance set = lib.instance(kProgram);
    CHECK(lib.run(set, in, out) == AGES_OK);
    CHECK_NEAR(out[0].pos.y, 5.0f, 1e-5f);
    CHECK_NEAR(out[1].pos.x, 10.0f, 1e-5f);

    const ages_rigvm_instance loop = lib.instance(kProgram + 1);
    CHECK(lib.run(loop, in, out) == AGES_OK);
    CHECK(read_count(lib, loop) == 5);
    CHECK(lib.run(loop, in, out) == AGES_OK);
    CHECK(read_count(lib, loop) == 10);

    // The instruction budget fails the item and passes the pose through.
    const ages_rigvm_instance tight = lib.instance(kProgram + 1, 3);
    CHECK(lib.run(tight, in, out) == AGES_ERR_RIGVM_LIMIT);
    CHECK(memcmp(out.data(), in.data(), in.size() * sizeof(ages_transform)) == 0);

    // Switch runs one case; an index without a case runs only "completed".
    for (int32_t index = 2; index <= 7; index += 5) {
        Graph g;
        const uint32_t solve = g.node("event.solve");
        const uint32_t pick = g.node("flow.switch");
        const uint32_t item = g.bone("b0");
        const uint32_t move = g.node("rig.set_transform");
        g.set_int(pick, 1, index);
        g.link(solve, 0, pick, 0);
        g.link(pick, 4, move, 0);  // case2
        g.link(item, 2, move, 1);
        const ages_transform value = transform(0, 3, 0);
        g.set(move, 3, AGES_RIGVM_TYPE_TRANSFORM, &value, sizeof value);
        Blob program;
        CHECK(g.compile(lib, program) == AGES_OK);
        lib.add(100 + static_cast<ages_asset_id>(index), program);
        const ages_rigvm_instance inst = lib.instance(100 + static_cast<ages_asset_id>(index));
        CHECK(lib.run(inst, in, out) == AGES_OK);
        CHECK_NEAR(out[0].pos.y, index == 2 ? 3.0f : 0.0f, 1e-5f);
    }

    // A cycle and an unknown node type are compile errors with a diagnostic.
    Graph cycle;
    const uint32_t a = cycle.node("math.int.add");
    const uint32_t b = cycle.node("math.int.add");
    const uint32_t solve = cycle.node("event.solve");
    const uint32_t sink = cycle.node("var.set", AGES_RIGVM_TYPE_INT, 0);
    cycle.variables.push_back({"count", AGES_RIGVM_TYPE_INT, 0, {}});
    cycle.link(a, 2, b, 0);
    cycle.link(b, 2, a, 0);
    cycle.link(solve, 0, sink, 0);
    cycle.link(a, 2, sink, 1);
    Blob none;
    std::vector<ages_rigvm_diagnostic> diagnostics;
    CHECK(cycle.compile(lib, none, &diagnostics) == AGES_ERR_RIGVM_COMPILE);
    CHECK(!diagnostics.empty() && diagnostics[0].code == AGES_RIGVM_DIAG_CYCLE);
    CHECK(none.size == 0);

    Graph unknown;
    unknown.node("event.solve");
    unknown.node("no.such.node");
    CHECK(unknown.compile(lib, none, &diagnostics) == AGES_ERR_RIGVM_COMPILE);
    CHECK(!diagnostics.empty() && diagnostics[0].code == AGES_RIGVM_DIAG_UNKNOWN_NODE);
    return 0;
}
