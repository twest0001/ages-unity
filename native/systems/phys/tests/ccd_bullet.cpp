// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Swept CCD acceptance: a 1 cm sphere at 300 m/s never tunnels through a 1 cm wall
// with CCD and does without it; two fast bodies and a thin dynamic plate as well.
#include "solver_common.hpp"

using namespace test;

namespace {

constexpr float kRadius = 0.005f;
constexpr float kSpeed = 300;

ages_phys_body bullet(const Phys& p, ages_phys_world w, float right, float up, float forward, float speed,
                      uint32_t flags)
{
    const ages_phys_shape_desc s = p.sphere(kRadius);
    ages_phys_body_desc d = p.body_desc(AGES_PHYS_BODY_DYNAMIC, p.ruf(right, up, forward), &s, 1);
    d.flags = flags;
    const ages_phys_body b = p.create(w, d);
    ages_phys_body_cmd c = p.cmd(b, AGES_PHYS_CMD_SET_LINEAR_VELOCITY);
    c.v = p.ruf(0, 0, speed);
    p.apply(w, c);
    return b;
}

// Shots from many distances, so that the wall falls anywhere inside a step.
// Returns how many ended up behind the wall.
int shoot_wall(const ages_space& space, uint32_t flags, uint32_t world_flags, uint32_t substeps)
{
    Phys p(space);
    const ages_phys_world w = p.world(world_flags);
    p.body(w, AGES_PHYS_BODY_STATIC, p.ruf(0, 0, 0), p.box(4, 4, 0.005f));
    constexpr int kShots = 40;
    ages_phys_body shots[kShots];
    for (int i = 0; i < kShots; ++i) {
        const float right = float(i % 8) * 0.4f - 1.4f, up = float(i / 8) * 0.4f - 0.8f;
        shots[i] = bullet(p, w, right, up, -3.0f - 0.131f * float(i), kSpeed, flags);
    }
    int through = 0;
    bool behind[kShots] = {};
    for (int frame = 0; frame < 90; ++frame) {
        p.step(w, 1, 1.0f / 60.0f, substeps);
        for (int i = 0; i < kShots; ++i)
            if (!behind[i] && p.forward_of(p.state(w, shots[i]).transform.pos) > 0) {
                behind[i] = true;
                ++through;
            }
    }
    return through;
}

void head_on(uint32_t flags, bool expect_pass)
{
    Phys p(space_unity());
    const ages_phys_world w = p.world();
    ages_phys_body a = bullet(p, w, 0, 10, -4.1f, kSpeed, flags);
    ages_phys_body b = bullet(p, w, 0, 10, 4.37f, -kSpeed, flags);
    p.step(w, 20);
    const bool passed = p.forward_of(p.state(w, a).transform.pos) > p.forward_of(p.state(w, b).transform.pos);
    CHECK(passed == expect_pass);
}

// A bullet into a free 1 cm plate: the plate is pushed, the bullet stays in front.
void thin_plate()
{
    Phys p(space_unity());
    const ages_phys_world w = p.world();
    const ages_phys_shape_desc s = p.box(0.5f, 0.5f, 0.005f);
    ages_phys_body_desc d = p.body_desc(AGES_PHYS_BODY_DYNAMIC, p.ruf(0, 10, 0), &s, 1);
    const ages_phys_body plate = p.create(w, d);
    const ages_phys_body shot = bullet(p, w, 0, 10, -3.3f, kSpeed, AGES_PHYS_BODY_CCD);
    p.step(w, 30);
    CHECK(p.forward_of(p.state(w, shot).transform.pos) < p.forward_of(p.state(w, plate).transform.pos));
    CHECK(p.forward_of(p.state(w, plate).transform.pos) > 0.002f);
}

}  // namespace

int main()
{
    const ages_space spaces[3] = {space_unity(), space_ue(), space_godot()};
    for (const ages_space& space : spaces) {
        for (uint32_t substeps = 1; substeps <= 2; ++substeps) {
            const int with = shoot_wall(space, AGES_PHYS_BODY_CCD, 0, substeps);
            if (with) fprintf(stderr, "substeps %u: %d of 40 tunnelled with CCD\n", substeps, with);
            CHECK(with == 0);
        }
        CHECK(shoot_wall(space, 0, 0, 1) > 30);
    }
    CHECK(shoot_wall(space_unity(), AGES_PHYS_BODY_CCD, AGES_PHYS_WORLD_NO_CCD, 1) > 30);
    head_on(AGES_PHYS_BODY_CCD, false);
    head_on(0, true);
    thin_plate();
    printf("AGES-PASS ccd\n");
    return 0;
}
