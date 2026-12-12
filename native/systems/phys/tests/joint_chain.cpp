// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Acceptance 3: a chain of 12 links on a world anchor, released horizontally, holds
// its joints within 0.5% of the link length for 10 s.
#include "joint_common.hpp"

using namespace test;

int main()
{
    constexpr int kLinks = 12;
    constexpr float kLength = 0.4f;
    constexpr uint32_t kSubsteps = 4;
    Phys p(space_unity());
    const ages_phys_world w = p.world();

    // Capsules lying along the chain.
    ages_phys_shape_desc capsule = p.capsule(0.1f, 0.15f);
    capsule.p0 = v3(-0.15f, 0, 0);
    capsule.p1 = v3(0.15f, 0, 0);
    ages_phys_body links[kLinks];
    for (int i = 0; i < kLinks; ++i) {
        ages_phys_body_desc bd =
            p.body_desc(AGES_PHYS_BODY_DYNAMIC, v3(kLength * (float(i) + 0.5f), 10, 0), &capsule, 1);
        bd.flags = AGES_PHYS_BODY_EXPLICIT_MASS;
        bd.mass = 1;
        links[i] = p.create(w, bd);
    }
    for (int i = 0; i < kLinks; ++i) {
        ages_phys_joint_desc d = joint_desc(links[i], i ? links[i - 1] : ages_phys_body{AGES_NULL_ID});
        d.frame0.pos = v3(-kLength / 2, 0, 0);
        d.frame1.pos = i ? v3(kLength / 2, 0, 0) : v3(0, 10, 0);
        free_angular(d);
        d.flags |= AGES_PHYS_JOINT_PROJECTION;
        d.linear_projection = 1;
        make_joint(p, w, d);
    }

    float worst = 0, lowest = 10;
    for (int frame = 0; frame < 600; ++frame) {
        p.step(w, 1, 1.0f / 60.0f, kSubsteps);
        ages_vec3 parent_end = v3(0, 10, 0);
        for (int i = 0; i < kLinks; ++i) {
            const ages_phys_body_state s = p.state(w, links[i]);
            const ages_vec3 near = add(s.transform.pos, rotate(s.transform.rot, v3(-kLength / 2, 0, 0)));
            const float gap = distance(near, parent_end) / kLength;
            if (gap > worst) worst = gap;
            if (s.transform.pos.y < lowest) lowest = s.transform.pos.y;
            parent_end = add(s.transform.pos, rotate(s.transform.rot, v3(kLength / 2, 0, 0)));
        }
    }
    printf("  worst joint gap %.4f%% of the link length, lowest link at %.2f m\n", double(worst) * 100,
           double(lowest));
    CHECK(worst <= 0.005f);
    CHECK(lowest < 6);   // it really swung down
    printf("AGES-PASS ages_phys_joint_chain\n");
    return 0;
}
