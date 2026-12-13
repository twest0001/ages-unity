// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Descriptor validation, handles, state save and load (hot swap), damaged blobs, allocation failures.
#include <initializer_list>

#include "tests/ik_test.hpp"

using namespace ik_test;

namespace {

void scene(Frame& fr, const Humanoid& hum, int step)
{
    fr.reset_pose(hum);
    fr.goal_count = 0;
    const Space& sp = hum.sp;
    ages_ikx_goal& a = fr.add(AGES_IKX_GOAL_FOOT, 0);
    a.position = sp.up() * hum.m(0.05f * float(step % 5));
    a.axis = sp.up();
    a.flags = AGES_IKX_GF_GROUND;
    ages_ikx_goal& b = fr.add(AGES_IKX_GOAL_FOOT, 1);
    b.position = sp.up() * hum.m(-0.04f);
    b.axis = sp.up();
    b.flags = AGES_IKX_GF_GROUND;
    ages_ikx_goal& g = fr.add(AGES_IKX_GOAL_GRIP, 1);
    g.position = hum.pos(0.2f, 1.25f + 0.01f * float(step % 3), 0.32f);
    g.axis = sp.forward();
    g.radius = hum.m(0.018f);
    g.curl = 1.0f;
}

void test_descriptor_validation(const ages_space& space)
{
    Lib lib(space);
    Humanoid hum(lib.space());
    ages_ikx_character h = {};
    CHECK(lib.api->character_create(lib.ctx, nullptr, &h) == AGES_ERR_INVALID_ARG);
    CHECK(lib.api->character_create(lib.ctx, &hum.desc, nullptr) == AGES_ERR_INVALID_ARG);
    {
        Humanoid bad(lib.space());
        bad.desc.version = 9;
        CHECK(lib.api->character_create(lib.ctx, &bad.desc, &h) == AGES_ERR_VERSION);
        CHECK(h.id == 0);
    }
    struct Case { const char* name; void (*mutate)(Humanoid&); };
    const Case cases[] = {
        {"parent after child", [](Humanoid& x) { x.parents[3] = 7; }},
        {"parent out of range", [](Humanoid& x) { x.parents[3] = -5; }},
        {"nan reference pose", [](Humanoid& x) { x.ref[10].pos.x = NAN; }},
        {"limb not a chain", [](Humanoid& x) { x.desc.limbs[0].mid = kLowerArmR; }},
        {"limb bone out of range", [](Humanoid& x) { x.desc.limbs[0].end = 400; }},
        {"too many bones", [](Humanoid& x) { x.desc.bone_count = 300; }},
        {"hand limb missing", [](Humanoid& x) { x.desc.hands[0].limb = 9; }},
        {"finger not below the hand", [](Humanoid& x) { x.desc.hands[0].fingers[3] = kFingersR; }},
        {"finger gap", [](Humanoid& x) { x.desc.hands[0].fingers[4] = -1; }},
        {"foot without a limb", [](Humanoid& x) { x.desc.feet[0].limb = -1; }},
        {"aim without bones", [](Humanoid& x) { x.desc.aims[0].bones[0] = -1; }},
        {"fbik bones unordered", [](Humanoid& x) { x.desc.fbik_bones[2] = 1; }},
        {"pelvis out of range", [](Humanoid& x) { x.desc.pelvis_bone = 99; }},
    };
    for (const Case& c : cases) {
        Humanoid copy(lib.space());
        c.mutate(copy);
        const ages_result r = lib.api->character_create(lib.ctx, &copy.desc, &h);
        if (r == AGES_OK) { fprintf(stderr, "accepted: %s\n", c.name); CHECK(false); }
        CHECK(h.id == 0);
    }
    int64_t count = -1;
    CHECK(lib.desc->query(lib.ctx, "characters", &count) == AGES_OK && count == 0);
}

void test_handles(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    ages_ikx_character a = {}, b = {};
    CHECK(lib.api->character_create(lib.ctx, &hum.desc, &a) == AGES_OK && a.id);
    CHECK(lib.api->character_create(lib.ctx, &hum.desc, &b) == AGES_OK && b.id != a.id);
    CHECK(lib.api->character_destroy(lib.ctx, a) == AGES_OK);
    CHECK(lib.api->character_destroy(lib.ctx, a) == AGES_ERR_INVALID_HANDLE);
    CHECK(lib.api->character_reset(lib.ctx, a) == AGES_ERR_INVALID_HANDLE);
    float up = 0, lo = 0;
    CHECK(lib.api->limb_lengths(lib.ctx, a, 0, &up, &lo) == AGES_ERR_INVALID_HANDLE);
    CHECK(lib.api->limb_lengths(lib.ctx, b, 9, &up, &lo) == AGES_ERR_INVALID_ARG);
    CHECK(lib.api->limb_lengths(lib.ctx, b, 0, &up, &lo) == AGES_OK && up > 0 && lo > 0);
    ages_ikx_params p;
    CHECK(lib.api->params_default(lib.ctx, &p) == AGES_OK);
    p.max_pelvis_drop = NAN;
    CHECK(lib.api->character_set_params(lib.ctx, b, &p) == AGES_ERR_INVALID_ARG);
    p.max_pelvis_drop = 0.3f;
    p.version = 7;
    CHECK(lib.api->character_set_params(lib.ctx, b, &p) == AGES_ERR_VERSION);
    // A frame naming a destroyed character is skipped, not a crash.
    Frame fr(lib, hum);
    fr.h = a;
    scene(fr, hum, 0);
    fr.solve();
    for (int i = 0; i < kBoneCount; ++i) CHECK(dist(fr.p(i), hum.at(i)) < 1e-6f);
    fr.h = ages_ikx_character{};  // keep the destructor harmless
    CHECK(lib.api->character_destroy(lib.ctx, b) == AGES_OK);
}

void test_state_round_trip(const ages_space& space)
{
    Lib a(space);
    const Humanoid hum(a.space());
    Frame fa(a, hum);
    for (int step = 0; step < 12; ++step) {
        scene(fa, hum, step);
        fa.solve(1.0f / 60.0f);
    }
    Blob blob;
    ages_writer w = blob.writer();
    CHECK(a.desc->state_save(a.ctx, &w) == AGES_OK);
    CHECK(blob.size > 0);

    Lib b(space);
    CHECK(b.desc->state_load(b.ctx, blob.data, blob.size) == AGES_OK);
    int64_t count = 0;
    CHECK(b.desc->query(b.ctx, "characters", &count) == AGES_OK && count == 1);
    // The same handle id works in the new library and gives the same result, history included.
    Frame fb(b, hum);
    CHECK(b.api->character_destroy(b.ctx, fb.h) == AGES_OK);  // drop the one the helper made
    fb.h = fa.h;
    for (int step = 12; step < 16; ++step) {
        scene(fa, hum, step);
        scene(fb, hum, step);
        fa.solve(1.0f / 60.0f);
        fb.solve(1.0f / 60.0f);
        CHECK(memcmp(fa.pose, fb.pose, sizeof fa.pose) == 0);
    }
    fb.h = ages_ikx_character{};
    // Saved twice, the blob is the same.
    Blob again;
    ages_writer w2 = again.writer();
    CHECK(a.desc->state_save(a.ctx, &w2) == AGES_OK);
    // (a took more steps since; only the size is compared)
    CHECK(again.size == blob.size);
}

void test_damaged_state(const ages_space& space)
{
    Lib a(space);
    const Humanoid hum(a.space());
    Frame fa(a, hum);
    scene(fa, hum, 1);
    fa.solve(0.016f);
    Blob blob;
    ages_writer w = blob.writer();
    CHECK(a.desc->state_save(a.ctx, &w) == AGES_OK);
    Lib b(space);
    for (uint64_t cut : {uint64_t(0), uint64_t(7), uint64_t(40), blob.size / 2, blob.size - 8}) {
        const ages_result r = b.desc->state_load(b.ctx, blob.data, cut);
        CHECK(r != AGES_OK);
        int64_t count = -1;
        CHECK(b.desc->query(b.ctx, "characters", &count) == AGES_OK && count == 0);
    }
    uint32_t seed = 12345;
    uint8_t* copy = static_cast<uint8_t*>(malloc(blob.size));
    for (int i = 0; i < 400; ++i) {
        memcpy(copy, blob.data, blob.size);
        for (int k = 0; k < 3; ++k) {
            seed = seed * 1664525u + 1013904223u;
            copy[(seed >> 8) % blob.size] ^= uint8_t(1u << (seed & 7));
        }
        b.desc->state_load(b.ctx, copy, blob.size);  // an error or a (CRC-checked) success; never a crash or a leak
    }
    free(copy);
    CHECK(b.desc->state_load(b.ctx, blob.data, blob.size) == AGES_OK);
}

void test_allocation_failures(const ages_space& space)
{
    Lib lib(space);
    const Humanoid hum(lib.space());
    for (long fail = 0; fail < 12; ++fail) {
        lib.host.fail_after = fail;
        ages_ikx_character h = {};
        const ages_result r = lib.api->character_create(lib.ctx, &hum.desc, &h);
        lib.host.fail_after = -1;
        if (r == AGES_OK) CHECK(lib.api->character_destroy(lib.ctx, h) == AGES_OK);
        else CHECK(h.id == 0);
    }
}

}  // namespace

int main()
{
    for (const ages_space& s : {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()}) {
        test_descriptor_validation(s);
        test_handles(s);
        test_state_round_trip(s);
        test_damaged_state(s);
        test_allocation_failures(s);
    }
    printf("ik state: ok\n");
    return 0;
}
