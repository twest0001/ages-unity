// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Dynamic resolution: the global bias rises under pool pressure and decays once
// it is gone, following a reference curve computed here.
#include "tests/vsm_test.hpp"

using namespace test;

namespace {

constexpr int kPoolPages = 2048;

struct Reference {
    double bias = 0.0;
    uint32_t last_over = 0;
    void step(uint32_t frame, int free_pages, float frame_bias)
    {
        const double max_load = 0.85f, max_bias = 2.0;
        const double allocation = 1.0 - double(free_pages) / kPoolPages;
        const double target = allocation > 0 ? fmax(0.0, frame_bias + log2(allocation / max_load)) : 0.0;
        if (allocation > max_load) {
            last_over = frame;
            bias += (target - bias) * 0.5;
        } else if (frame - last_over > 10) {
            bias += (target - bias) * 0.1;
        }
        bias = fmin(fmax(bias, 0.0), max_bias);
    }
};

ages_vsm_gpu_feedback feedback(uint32_t frame, int free_pages, float bias)
{
    ages_vsm_gpu_feedback f = {};
    f.size = sizeof f;
    f.version = AGES_VSM_GPU_FEEDBACK_VERSION;
    f.frame_number = frame;
    f.free_physical_pages = free_pages;
    f.global_resolution_lod_bias = bias;
    f.overflow_flags = free_pages < 0 ? AGES_VSM_OVERFLOW_PAGE_POOL : 0;
    f.stat_count = AGES_VSM_STAT_COUNT;
    f.stats[AGES_VSM_STAT_REQUESTED_PAGES] = uint32_t(kPoolPages - free_pages);
    return f;
}

void curve()
{
    Vsm vsm;
    const ages_vsm_view view = vsm.view(camera(0, 0, 2));
    const std::vector<ages_vsm_view_light> pairs = { { view, vsm.light(directional(0, 0, -1)) } };
    Reference ref;
    float used[400] = {};
    double peak = 0.0;
    int first_decay = -1;
    for (uint32_t i = 0; i < 160; ++i) {
        const FrameOut o = vsm.frame(pairs);
        const uint32_t f = vsm.frame_number;
        // The bias of this frame's constants (word 37).
        memcpy(&used[f], &o.constants.words[37], 4);
        CHECK_NEAR(used[f], ref.bias, 1e-5);
        if (f < 3) continue;
        // Heavy overflow for 30 frames, a lull, a mild overload, then idle.
        int free_pages = 1500;
        if (f < 33) free_pages = -900;
        else if (f >= 60 && f < 70) free_pages = 100;
        const float frame_bias = used[f - 2];
        const ages_vsm_gpu_feedback fb = feedback(f - 2, free_pages, frame_bias);
        CHECK_OK(vsm.api->submit_feedback(vsm.ctx, &fb));
        const double before = ref.bias;
        ref.step(f, free_pages, frame_bias);
        const ages_vsm_stats s = vsm.stats();
        CHECK_NEAR(s.global_resolution_lod_bias, ref.bias, 1e-5);
        CHECK(s.last_free_physical_pages == free_pages && s.last_feedback_frame == f - 2);
        CHECK(s.last_stats[AGES_VSM_STAT_REQUESTED_PAGES] == uint32_t(kPoolPages - free_pages));
        if (ref.bias > peak) peak = ref.bias;
        if (f > 33 && first_decay < 0 && ref.bias < before) first_decay = int(f);
    }
    CHECK(peak > 1.0 && peak <= 2.0);   // pressure raised the bias, within its limit
    CHECK(first_decay == 43);           // resolution returns only after 10 quiet frames
    CHECK(ref.bias < 0.05);             // and the bias decays away
}

void disabled()
{
    Vsm vsm;
    ages_vsm_config c = vsm.config();
    c.flags &= ~AGES_VSM_CFG_DYNAMIC_RESOLUTION;
    vsm.configure(c);
    const ages_vsm_gpu_feedback fb = feedback(1, -4000, 0.0f);
    CHECK_OK(vsm.api->submit_feedback(vsm.ctx, &fb));
    CHECK(vsm.stats().global_resolution_lod_bias == 0.0f);
    CHECK(vsm.stats().last_overflow_flags == AGES_VSM_OVERFLOW_PAGE_POOL);
    ages_vsm_gpu_feedback bad = fb;
    bad.stat_count = 33;
    CHECK(vsm.api->submit_feedback(vsm.ctx, &bad) == AGES_ERR_INVALID_ARG);
}

}  // namespace

int main()
{
    section("dynamic resolution follows the reference curve", curve);
    section("dynamic resolution off", disabled);
    return finish();
}
