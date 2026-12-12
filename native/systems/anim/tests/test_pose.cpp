// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// animcore maths, spaces, skeleton and mask blobs, registry, scratch.
#include <math.h>

#include "ages/animcore/asset_blob.hpp"
#include "ages/animcore/pose.hpp"
#include "ages/animcore/registry.hpp"
#include "ages/animcore/scratch.hpp"
#include "anim_test.hpp"

using namespace anim_test;

namespace {

ages_quat test_quat(int i)
{
    return quat_normalize(ages_quat{sinf(1.3f * i), sinf(0.7f * i + 1), sinf(2.1f * i + 2), cosf(0.4f * i)});
}

void check_quat(ages_quat a, ages_quat b, float eps)
{
    b = quat_closest(b, a);
    CHECK_NEAR(a.x, b.x, eps);
    CHECK_NEAR(a.y, b.y, eps);
    CHECK_NEAR(a.z, b.z, eps);
    CHECK_NEAR(a.w, b.w, eps);
}

void check_vec(ages_vec3 a, ages_vec3 b, float eps)
{
    CHECK_NEAR(a.x, b.x, eps);
    CHECK_NEAR(a.y, b.y, eps);
    CHECK_NEAR(a.z, b.z, eps);
}

void test_math()
{
    for (float x = -20.0f; x <= 20.0f; x += 0.173f) {
        CHECK_NEAR(det_exp(x) / expf(x), 1.0f, 1e-5f);
        const float p = fabsf(x) + 0.001f;
        CHECK_NEAR(det_log(p), logf(p), 1e-5f);
    }
    for (float x = -1.0f; x <= 1.0f; x += 0.01f) {
        CHECK_NEAR(det_asin(x), asinf(x), 1e-3f);
        CHECK_NEAR(det_acos(x), acosf(x), 1e-3f);
    }
    for (int32_t k = AGES_EASE_LINEAR; k <= AGES_EASE_EXP_IN_OUT; ++k) {
        CHECK_NEAR(ease(k, 0.0f), 0.0f, 1e-5f);
        CHECK_NEAR(ease(k, 1.0f), 1.0f, 1e-5f);
        float last = 0.0f;
        for (float t = 0.0f; t <= 1.0f; t += 0.02f) {
            const float v = ease(k, t);
            CHECK(v >= last - 1e-5f);
            last = v;
        }
    }
}

void test_quats_and_transforms()
{
    for (int i = 0; i < 200; ++i) {
        const ages_quat a = test_quat(i), b = test_quat(i + 57);
        const ages_vec3 v = {0.3f * (i % 7) - 1, 0.5f, 0.25f * (i % 5)};
        check_vec((a * b) * v, a * (b * v), 1e-5f);
        check_quat(quat_slerp(a, b, 0.0f), a, 1e-4f);
        check_quat(quat_slerp(a, b, 1.0f), b, 1e-4f);
        check_quat(quat_from_rotation_vector(quat_to_rotation_vector(a)), a, 1e-5f);

        const ages_vec3 axis = dmath::normalize(ages_vec3{1.0f, float(i % 3), 0.5f});
        ages_quat swing, twist;
        quat_swing_twist(a, axis, &swing, &twist);
        check_quat(swing * twist, a, 1e-5f);

        float p, y, r;
        quat_to_euler_bone_local(a, &p, &y, &r);
        check_quat(euler_bone_local(p, y, r), a, 2e-3f);

        const Transform child(a, v, ages_vec3{1, 1, 1});
        const Transform parent(b, ages_vec3{1, -2, 3}, ages_vec3{2, 2, 2});
        const Transform model = child * parent;
        check_vec(model.transform_position(v), parent.transform_position(child.transform_position(v)), 1e-4f);
        const Transform back = model.relative_to(parent);
        check_quat(back.q, child.q, 1e-5f);
        check_vec(back.t, child.t, 1e-4f);
        check_vec(back.s, child.s, 1e-5f);
        const Transform id = parent * parent.inverse();
        check_vec(id.t, ages_vec3{0, 0, 0}, 1e-4f);
        check_quat(id.q, quat_identity(), 1e-5f);
    }
}

void test_space()
{
    const ages_space spaces[3] = {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()};
    for (const ages_space& as : spaces) {
        const Space s(as);
        CHECK(s.valid());
        check_vec(s.heading_rotation(kPi / 2) * s.forward(), s.right(), 1e-5f);
        CHECK_NEAR(s.heading(s.right()), kPi / 2, 1e-5f);
        CHECK_NEAR(s.cm(100.0f) * s.meters_per_unit(), 1.0f, 1e-6f);
        CHECK_NEAR(s.vertical(s.up() * 3.0f + s.forward()), 3.0f, 1e-6f);
        for (int i = 0; i < 50; ++i) {
            const ages_quat q = test_quat(i);
            const ages_vec3 f = q * s.forward(), u = q * s.up();
            check_quat(s.make_frame(f, u), q, 1e-5f);
            check_vec(s.yaw_about_up(q) * s.up(), s.up(), 1e-5f);
        }
    }
    ages_space bad = space_y_up_lh_m();
    bad.handedness = AGES_HANDED_RIGHT;
    CHECK(!Space(bad).valid());
}

void test_assets()
{
    AnimHost host;
    const ages::Host h(&host.api);
    const ProceduralSkeleton ps(65);
    Blob skel_blob;
    const ages_writer skel_writer = skel_blob.writer();
    CHECK(skeleton_encode(h, ps.desc(), &skel_writer) == AGES_OK);
    SkeletonView skel;
    CHECK(skeleton_open(skel_blob.data, skel_blob.size, &skel) == AGES_OK);
    CHECK(skel.bone_count == 65 && skel.root_count == 1);
    CHECK(skel.find(ages_name_id("bone_7")) == 7);
    CHECK(strcmp(skel.name(7), "bone_7") == 0);
    CHECK(skel.child_count[0] == 2 && skel.children[skel.child_start[0]] == 1);
    CHECK(skel.is_descendant(7, 1) && !skel.is_descendant(7, 2));

    // local <-> model round trip, including in place.
    ages_transform model[65], local[65];
    local_to_model(skel.parents, 65, skel.ref_local, model);
    model_to_local(skel.parents, 65, model, local);
    for (uint32_t i = 0; i < 65; ++i) {
        check_quat(local[i].rot, skel.ref_local[i].rot, 1e-5f);
        check_vec(local[i].pos, skel.ref_local[i].pos, 1e-5f);
        check_vec(model[i].pos, skel.ref_model[i].pos, 1e-6f);
    }
    model_to_local(skel.parents, 65, model, model);
    for (uint32_t i = 0; i < 65; ++i) check_vec(model[i].pos, local[i].pos, 1e-6f);

    // additive: make then apply gives the pose back; weight 0 gives the base.
    ages_transform pose[65], delta[65], out[65];
    for (uint32_t i = 0; i < 65; ++i)
        pose[i] = Transform(test_quat(int(i)), ages_vec3{float(i), 1, 2}, ages_vec3{1.5f, 1, 1}).to_ages();
    make_additive(pose, skel.ref_local, 65, delta);
    apply_additive(skel.ref_local, delta, 1.0f, nullptr, 65, out);
    for (uint32_t i = 0; i < 65; ++i) {
        check_quat(out[i].rot, pose[i].rot, 1e-5f);
        check_vec(out[i].pos, pose[i].pos, 1e-5f);
        check_vec(out[i].scale, pose[i].scale, 1e-5f);
    }
    apply_additive(skel.ref_local, delta, 0.0f, nullptr, 65, out);
    for (uint32_t i = 0; i < 65; ++i) check_vec(out[i].pos, skel.ref_local[i].pos, 1e-6f);

    float weights[65];
    for (uint32_t i = 0; i < 65; ++i) weights[i] = i % 2 ? 1.0f : 0.0f;
    Blob mask_blob;
    const ages_writer mask_writer = mask_blob.writer();
    CHECK(mask_encode(h, skel, weights, 65, &mask_writer) == AGES_OK);
    {
        Registry reg;
        reg.init(h);
        // A mask needs its skeleton.
        CHECK(reg.add(2, mask_blob.data, mask_blob.size, AGES_ASSET_REG_COPY) == AGES_ERR_NOT_FOUND);
        CHECK(reg.add(1, skel_blob.data, skel_blob.size, AGES_ASSET_REG_RETAIN) == AGES_OK);
        CHECK(reg.add(2, mask_blob.data, mask_blob.size, AGES_ASSET_REG_COPY) == AGES_OK);
        CHECK(reg.add(2, mask_blob.data, mask_blob.size, AGES_ASSET_REG_COPY) == AGES_ERR_STATE);
        MaskView mask;
        CHECK(reg.mask(2, &mask) && mask.weights[1] == 1.0f);
        CHECK(!reg.mask(1, &mask));
        CHECK(reg.add_ref(1));
        CHECK(reg.remove(1) == AGES_ERR_STATE);
        reg.release(1);
        CHECK(reg.remove(1) == AGES_OK);
        CHECK(reg.remove(1) == AGES_ERR_NOT_FOUND);
        skel_blob.data[skel_blob.size - 20] ^= 1;
        CHECK(reg.add(1, skel_blob.data, skel_blob.size, AGES_ASSET_REG_COPY) == AGES_ERR_CORRUPT_DATA);
    }

    Scratch scratch;
    CHECK(scratch.init(h));
    CHECK(scratch.reserve(65, 100));
    ScratchArena arena = scratch.for_worker(0);
    CHECK(arena.alloc<ages_transform>(65) && arena.alloc<float>(100));
    CHECK(!arena.alloc<float>(1u << 20));
    CHECK(scratch.for_worker(1000).capacity() == 0);
    scratch.shutdown();
    CHECK(host.live == 0);
}

}  // namespace

int main()
{
    test_math();
    test_quats_and_transforms();
    test_space();
    test_assets();
    puts("anim test_pose: OK");
    return 0;
}
