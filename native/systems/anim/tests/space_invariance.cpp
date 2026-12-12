// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same players run in the three host spaces of DESIGN section 8 give the
// same result after mapping the outputs back.
#include <math.h>

#include "anim_plugin_test.hpp"

using namespace anim_test;

namespace {

constexpr uint32_t kBones = 16, kFrames = 31, kSteps = 40;

// The change of basis from one ages_space to another.
struct Basis {
    ages_space from, to;
    float det;

    Basis(const ages_space& a, const ages_space& b) : from(a), to(b)
    {
        det = a.handedness == b.handedness ? 1.0f : -1.0f;
    }
    ages_vec3 axis(ages_vec3 v) const
    {
        return to.right * dmath::dot(v, from.right) + to.up * dmath::dot(v, from.up) +
               to.forward * dmath::dot(v, from.forward);
    }
    ages_transform operator()(const ages_transform& t) const
    {
        const ages_vec3 v = axis(ages_vec3{t.rot.x, t.rot.y, t.rot.z}) * det;
        Transform out(ages_quat{v.x, v.y, v.z, t.rot.w},
                      axis(t.pos) * (from.meters_per_unit / to.meters_per_unit));
        return out.to_ages();  // the data below has unit scale
    }
};

struct Result {
    ages_transform pose[kSteps][kBones];
    ages_transform root[kSteps];
    ages_transform sampled[kBones];
};

void run(const ages_space& space, Result* out)
{
    // Content is authored in the canonical space and mapped into the host's.
    const ages_space canonical = space_y_up_lh_m();
    const Basis in(canonical, space), back(space, canonical);
    const Space cs(canonical);
    Plugin p(space);
    ProceduralSkeleton ps(kBones);
    for (uint32_t i = 0; i < kBones; ++i) ps.local[i] = in(ps.local[i]);
    Blob skel, clip_a, clip_b;
    p.skeleton(1, ps.desc(), &skel);
    const ProceduralSkeleton plain(kBones);
    for (int c = 0; c < 2; ++c) {
        ProceduralClip clip(plain, kFrames, 30.0f, cs, c ? 0.8f : 0.4f, c ? 200.0f : 100.0f, c ? 0.7f : -0.2f);
        for (uint32_t f = 0; f < kFrames; ++f) {
            ages_transform& root = clip.data[f * kBones];
            root.pos += cs.right() * 0.3f + cs.up() * 0.9f;  // off the origin and above the ground
        }
        for (uint32_t i = 0; i < kFrames * kBones; ++i) clip.data[i] = in(clip.data[i]);
        ages_clip_desc d = clip.desc();
        d.compression = AGES_CLIP_COMPRESS_RAW;
        if (c) d.root_motion_mode = AGES_ROOT_MOTION_KEEP;
        p.clip(2 + c, 1, d, c ? &clip_b : &clip_a);
    }
    const ages_anim_player player = p.player(1, 1);
    p.play(player, 2);
    Frame f(&player, 1, kBones);
    for (uint32_t step = 0; step < kSteps; ++step) {
        if (step == 10) p.play(player, 3, 0.3f);
        if (step == 30) p.param(player, AGES_ANIM_PARAM_RATE, -1.5f);
        f.run(p, 0.06f);
        for (uint32_t i = 0; i < kBones; ++i) out->pose[step][i] = back(f.poses[i]);
        out->root[step] = back(f.root[0]);
    }
    // KEEP clip sampled in place (ground projection in sample_range).
    ages_transform pose[kBones];
    const ages_anim_sample_job job = {3, 0.6f, AGES_ANIM_SAMPLE_NO_ROOT_MOTION | AGES_ANIM_SAMPLE_OUT_MODEL, pose,
                                      nullptr};
    p.api->sample_range(p.ctx, &job, 0, 1, 0);
    for (uint32_t i = 0; i < kBones; ++i) out->sampled[i] = back(pose[i]);
}

void check(const ages_transform& a, const ages_transform& b)
{
    const ages_quat q = quat_closest(b.rot, a.rot);
    CHECK_NEAR(a.rot.x, q.x, 1e-4f);
    CHECK_NEAR(a.rot.y, q.y, 1e-4f);
    CHECK_NEAR(a.rot.z, q.z, 1e-4f);
    CHECK_NEAR(a.rot.w, q.w, 1e-4f);
    const float scale = maxf(1.0f, dmath::length(a.pos));
    CHECK_NEAR(dmath::distance(a.pos, b.pos) / scale, 0.0f, 1e-4f);
}

}  // namespace

int main()
{
    static Result results[3];
    const ages_space spaces[3] = {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()};
    for (int i = 0; i < 3; ++i) run(spaces[i], &results[i]);
    for (int i = 1; i < 3; ++i) {
        for (uint32_t s = 0; s < kSteps; ++s) {
            for (uint32_t b = 0; b < kBones; ++b) check(results[0].pose[s][b], results[i].pose[s][b]);
            check(results[0].root[s], results[i].root[s]);
        }
        for (uint32_t b = 0; b < kBones; ++b) check(results[0].sampled[b], results[i].sampled[b]);
    }
    // The run actually moved.
    CHECK(dmath::length(results[0].root[5].pos) > 0.01f);
    puts("anim space_invariance: OK");
    return 0;
}
