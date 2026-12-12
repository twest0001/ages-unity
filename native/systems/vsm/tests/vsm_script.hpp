// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A repeatable random session: cameras and lights that move, casters that are
// created, moved and destroyed. Everything is derived from the frame number, so
// a copy loaded from a state blob can carry on with the same script.
#pragma once

#include "tests/vsm_test.hpp"

namespace test {

struct Script {
    std::vector<ages_vsm_view> views;
    std::vector<ages_vsm_light> lights;
    std::vector<ages_vsm_caster> casters;
    uint32_t next_instance = 0;

    void setup(Vsm& vsm)
    {
        ages_vsm_config c = vsm.config();
        c.frames_static_threshold = 6;
        c.max_light_age_frames = 3;
        vsm.configure(c);
        views.push_back(vsm.view(camera(0, 0, 2)));
        views.push_back(vsm.view(camera(4, 4, 3, 2.0f)));
        lights.push_back(vsm.light(directional(0.3f, 0.1f, -1)));
        lights.push_back(vsm.light(spot_light(3, 0, 4, 12)));
        lights.push_back(vsm.light(spot_light(-4, 2, 5, 15)));
        lights.push_back(vsm.light(point_light(1, -3, 3, 9)));
        lights.push_back(vsm.light(point_light(900, 0, 3, 5)));  // distant
        for (int i = 0; i < 40; ++i) add_caster(vsm, uint32_t(i));
    }

    void add_caster(Vsm& vsm, uint32_t seed)
    {
        Random r(seed * 977 + 5);
        const uint32_t flags = r.below(4) == 0 ? AGES_VSM_CASTER_OFTEN_MOVING : 0;
        const uint32_t count = 1 + r.below(200);
        casters.push_back(vsm.cast(caster(r.range(-20, 20), r.range(-20, 20), r.range(0, 6), next_instance, count,
                                          flags | (r.below(8) == 0 ? AGES_VSM_CASTER_DEFORMABLE : 0))));
        next_instance += count;
    }

    // The host's calls before frame `f`.
    void mutate(Vsm& vsm, uint32_t f)
    {
        Random r(f * 7919ull + 3);
        for (int k = 0; k < 6 && !casters.empty(); ++k) {
            const uint32_t at = r.below(static_cast<uint32_t>(casters.size()));
            const uint32_t what = r.below(10);
            if (what < 5) {
                const ages_vsm_caster_desc d = caster(r.range(-20, 20), r.range(-20, 20), r.range(0, 6),
                                                      r.below(1000) * 200, 1 + r.below(150));
                CHECK_OK(vsm.api->caster_update(vsm.ctx, &casters[at], &d, 1));
            } else if (what < 7) {
                const ages_vsm_caster_event e = { casters[at], int32_t(1 + r.below(3)), 0 };
                CHECK_OK(vsm.api->caster_notify(vsm.ctx, &e, 1));
            } else if (what == 7) {
                CHECK_OK(vsm.api->caster_destroy(vsm.ctx, &casters[at], 1));
                casters.erase(casters.begin() + at);
            } else if (what == 8) {
                add_caster(vsm, f * 100 + uint32_t(k));
            }
        }
        const ages_vsm_view_desc d = camera(f * 0.35, sin(f * 0.1) * 3, 2);
        CHECK_OK(vsm.api->view_update(vsm.ctx, views[0], &d));
        if (f % 13 == 5) {
            const ages_vsm_light_desc l = spot_light(3 + (f % 5) * 0.2, 0, 4, 12);
            CHECK_OK(vsm.api->light_update(vsm.ctx, lights[1], &l));
        }
        if (f % 9 == 4) {
            ages_vsm_gpu_feedback fb = {};
            fb.size = sizeof fb;
            fb.version = AGES_VSM_GPU_FEEDBACK_VERSION;
            fb.frame_number = f - 2;
            fb.free_physical_pages = int32_t(r.below(900)) - 300;
            fb.stat_count = AGES_VSM_STAT_COUNT;
            for (int i = 0; i < AGES_VSM_STAT_COUNT; ++i) fb.stats[i] = r.below(10000);
            CHECK_OK(vsm.api->submit_feedback(vsm.ctx, &fb));
        }
    }

    std::vector<ages_vsm_view_light> pairs(uint32_t f) const
    {
        std::vector<ages_vsm_view_light> out;
        for (size_t v = 0; v < views.size(); ++v) {
            if (v == 1 && f % 4 == 3) continue;
            for (size_t l = 0; l < lights.size(); ++l)
                if (l == 0 || (f / 6 + l) % 5 != 0) out.push_back({ views[v], lights[l] });
        }
        return out;
    }

    FrameOut step(Vsm& vsm, uint32_t split = 0)
    {
        const uint32_t f = vsm.frame_number + 1;
        mutate(vsm, f);
        return vsm.frame(pairs(f), split);
    }
};

}  // namespace test
