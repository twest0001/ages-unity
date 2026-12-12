// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// CCDIK reaches a target in range without changing bone lengths.
#include <math.h>
#include <stdio.h>

#include "rigvm_test.hpp"

using namespace rv_test;

// A longer chain, target well inside the reach: the tip arrives and no bone changes length.
static void reaches_without_stretching(const char* solver)
{
    Lib lib;
    Blob h, program;
    const uint32_t bones = 6;
    lib.chain(bones, h);
    lib.add(kHierarchy, h);

    Graph g;
    const uint32_t solve = g.node("event.solve");
    const uint32_t root = g.bone("b0");
    const uint32_t tip = g.bone("b5");
    const uint32_t ik = g.node(solver);
    g.link(solve, 0, ik, 0);
    g.link(root, 2, ik, 1);
    g.link(tip, 2, ik, 2);
    const ages_transform effector = transform(20, 15, 10);
    g.set(ik, 3, AGES_RIGVM_TYPE_TRANSFORM, &effector, sizeof effector);
    const float precision = 0.01f;  // 0 would mean 1 unit, as big as the error this checks
    g.set(ik, 4, AGES_RIGVM_TYPE_FLOAT, &precision, 4);
    CHECK(g.compile(lib, program) == AGES_OK);
    lib.add(kProgram, program);

    const ages_rigvm_instance inst = lib.instance(kProgram);
    std::vector<ages_transform> out;
    CHECK(lib.run(inst, rest_pose(bones), out) == AGES_OK);

    ages_rigvm_item_ref refs[bones];
    ages_transform model[bones];
    for (uint32_t i = 0; i < bones; ++i) {
        char name[8];
        snprintf(name, sizeof name, "b%u", i);
        refs[i] = {AGES_RIGVM_ELEMENT_BONE, ages_name_id(name)};
    }
    CHECK(lib.api->get_transforms(lib.ctx, inst, AGES_RIGVM_SPACE_MODEL, refs, bones, model) == AGES_OK);
    for (uint32_t i = 1; i < bones; ++i) {
        const float dx = model[i].pos.x - model[i - 1].pos.x, dy = model[i].pos.y - model[i - 1].pos.y,
                    dz = model[i].pos.z - model[i - 1].pos.z;
        if (fabsf(sqrtf(dx * dx + dy * dy + dz * dz) - 10.0f) > 0.2f)
            fprintf(stderr, "%s: bone %u length %g\n", solver, i, sqrtf(dx * dx + dy * dy + dz * dz));
        CHECK_NEAR(sqrtf(dx * dx + dy * dy + dz * dz), 10.0f, 0.2f);
    }
    CHECK_NEAR(model[bones - 1].pos.x, 20.0f, 0.5f);
    CHECK_NEAR(model[bones - 1].pos.y, 15.0f, 0.5f);
    CHECK_NEAR(model[bones - 1].pos.z, 10.0f, 0.5f);
}

int main()
{
    reaches_without_stretching("rig.fabrik");
    reaches_without_stretching("rig.ccdik");
    Lib lib;
    Blob h, program;
    lib.chain(3, h);
    lib.add(kHierarchy, h);

    Graph g;
    const uint32_t solve = g.node("event.solve");
    const uint32_t root = g.bone("b0");
    const uint32_t tip = g.bone("b2");
    const uint32_t ik = g.node("rig.ccdik");
    g.link(solve, 0, ik, 0);
    g.link(root, 2, ik, 1);
    g.link(tip, 2, ik, 2);
    const ages_transform effector = transform(10, 10, 0);
    g.set(ik, 3, AGES_RIGVM_TYPE_TRANSFORM, &effector, sizeof effector);
    CHECK(g.compile(lib, program) == AGES_OK);
    lib.add(kProgram, program);

    const ages_rigvm_instance inst = lib.instance(kProgram);
    std::vector<ages_transform> out;
    CHECK(lib.run(inst, rest_pose(3), out) == AGES_OK);

    const ages_rigvm_item_ref refs[2] = {{AGES_RIGVM_ELEMENT_BONE, ages_name_id("b1")},
                                         {AGES_RIGVM_ELEMENT_BONE, ages_name_id("b2")}};
    ages_transform model[2];
    CHECK(lib.api->get_transforms(lib.ctx, inst, AGES_RIGVM_SPACE_MODEL, refs, 2, model) == AGES_OK);
    CHECK_NEAR(model[1].pos.x, 10.0f, 1e-3f);
    CHECK_NEAR(model[1].pos.y, 10.0f, 1e-3f);
    CHECK_NEAR(sqrtf(model[0].pos.x * model[0].pos.x + model[0].pos.y * model[0].pos.y), 10.0f, 1e-3f);
    // The elbow ends one bone from the target, within the 1 cm precision.
    const float dx = model[1].pos.x - model[0].pos.x, dy = model[1].pos.y - model[0].pos.y;
    CHECK_NEAR(sqrtf(dx * dx + dy * dy), 10.0f, 1.5f);
    return 0;
}
