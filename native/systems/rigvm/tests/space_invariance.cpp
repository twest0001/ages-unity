// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same IK graph under three host spaces gives the same pose: nothing assumes
// an up axis, a handedness or a unit once the tolerances are given.
#include "rigvm_test.hpp"

using namespace rv_test;

namespace {

std::vector<ages_transform> solve_under(const ages_space& space)
{
    Lib lib(space);
    Blob h, program;
    lib.chain(3, h);
    lib.add(kHierarchy, h);

    Graph g;
    const uint32_t solve = g.node("event.solve");
    const uint32_t root = g.bone("b0");
    const uint32_t tip = g.bone("b2");
    const uint32_t ik = g.node("rig.fabrik");
    g.link(solve, 0, ik, 0);
    g.link(root, 2, ik, 1);
    g.link(tip, 2, ik, 2);
    const ages_transform effector = transform(8, 9, 3);
    g.set(ik, 3, AGES_RIGVM_TYPE_TRANSFORM, &effector, sizeof effector);
    const float precision = 0.001f;  // 0 would mean 1 cm, which differs in host units
    g.set(ik, 4, AGES_RIGVM_TYPE_FLOAT, &precision, 4);
    CHECK(g.compile(lib, program) == AGES_OK);
    lib.add(kProgram, program);

    const ages_rigvm_instance inst = lib.instance(kProgram);
    std::vector<ages_transform> out;
    CHECK(lib.run(inst, rest_pose(3), out) == AGES_OK);
    return out;
}

}  // namespace

int main()
{
    const std::vector<ages_transform> first = solve_under(anim_test::space_z_up_lh_cm());
    const ages_space others[] = {anim_test::space_y_up_lh_m(), anim_test::space_y_up_rh_m()};
    for (const ages_space& space : others) {
        const std::vector<ages_transform> out = solve_under(space);
        for (size_t i = 0; i < first.size(); ++i) {
            CHECK(memcmp(&out[i].pos, &first[i].pos, sizeof out[i].pos) == 0);
            CHECK(memcmp(&out[i].rot, &first[i].rot, sizeof out[i].rot) == 0);
        }
    }
    return 0;
}
