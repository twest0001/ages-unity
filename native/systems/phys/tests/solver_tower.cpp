// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A 20-box tower stands for 10 s at 60 Hz, drifts under 0.5 cm, and sleeps.
// Sleep is off while it stands, so the drift is the solver's own.
//
// The frames use 16 substeps. A 10 m column on a 0.5 m base buckles if the
// contacts keep any give, and the 5.9 position solver at its default 8
// iterations needs the smaller step to converge over 20 contacts in a row.
#include "solver_common.hpp"

using namespace test;

static void tower(const ages_space& space)
{
    Phys p(space);
    const ages_phys_world w = p.world();
    p.body(w, AGES_PHYS_BODY_STATIC, p.ruf(0, -0.5f, 0), p.box(10, 0.5f, 10));
    constexpr int kBoxes = 20;
    ages_phys_body boxes[kBoxes];
    for (int i = 0; i < kBoxes; ++i) {
        const ages_phys_shape_desc shape = p.box(0.25f, 0.25f, 0.25f);
        ages_phys_body_desc d = p.body_desc(AGES_PHYS_BODY_DYNAMIC, p.ruf(0, 0.25f + 0.5f * float(i), 0), &shape, 1);
        d.flags = AGES_PHYS_BODY_NEVER_SLEEP;
        boxes[i] = p.create(w, d);
    }

    double side = 0, height = 0;
    auto measure = [&]() {
        int asleep = 0;
        for (int i = 0; i < kBoxes; ++i) {
            const ages_phys_body_state s = p.state(w, boxes[i]);
            const double x = p.right_of(s.transform.pos), z = p.forward_of(s.transform.pos);
            const double d = sqrt(x * x + z * z);
            if (d > side) side = d;
            const double h = fabs(p.up_of(s.transform.pos) - (0.25 + 0.5 * i));
            if (h > height) height = h;
            if (s.flags & AGES_PHYS_STATE_SLEEPING) ++asleep;
        }
        return asleep;
    };
    for (int frame = 0; frame < 600; ++frame) {
        p.step(w, 1, 1.0f / 60.0f, 16);
        CHECK(measure() == 0);
    }

    for (int i = 0; i < kBoxes; ++i) {
        ages_phys_body_cmd c = p.cmd(boxes[i], AGES_PHYS_CMD_SET_FLAGS);
        c.mask = AGES_PHYS_BODY_NEVER_SLEEP;
        p.apply(w, c);
    }
    int asleep_after = -1;
    for (int frame = 0; frame < 120 && asleep_after < 0; ++frame) {
        p.step(w, 1, 1.0f / 60.0f, 16);
        if (measure() == kBoxes) asleep_after = frame;
    }
    fprintf(stderr, "tower: sideways %.4f cm, height %.4f cm, asleep %d frames after allowing it\n", side * 100,
            height * 100, asleep_after);
    CHECK(side < 0.005);
    CHECK(height < 0.005);
    CHECK(asleep_after >= 0);
}

int main()
{
    tower(space_ue());
    tower(space_unity());
    tower(space_godot());
    printf("AGES-PASS ages_phys_solver_tower\n");
    return 0;
}
