// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The pure ported functions: GTAO rotation cycle, SSS kernels and profile row,
// Bend dispatch limits, settings clamps. Needs no host. Track A adds the plugin,
// coverage, state and fuzz tests (docs/systems/sslight/DESIGN.md section 8).
#include <math.h>
#include <stdio.h>

#include "ages/epic/ages_sslight_epic.h"

static int failures = 0;
#define CHECK(c)                                                  \
    do {                                                          \
        if (!(c)) {                                               \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);   \
            ++failures;                                           \
        }                                                         \
    } while (0)

static void gtao_cycle()
{
    ages_sslight_epic_gtao_input in = {};
    in.dest_width = 640;
    in.dest_height = 360;
    in.num_angles = 2;
    in.thickness_blend = 0.5f;
    in.falloff_end = 2.0f;
    in.falloff_start_ratio = 0.5f;
    in.temporal_weight = 0.1f;
    static const float offsets[4] = {0.1f, 0.6f, 0.35f, 0.85f};
    for (uint32_t frame = 0; frame < 48; ++frame) {
        ages_sslight_f4 p[5];
        in.frame = frame;
        ages_sslight_epic_gtao_params(&in, p);
        CHECK(fabsf(p[0].x * p[0].x + p[0].y * p[0].y - 1.0f) < 1e-5f);
        CHECK(p[0].w == offsets[frame % 4]);
        CHECK(fabsf(p[1].y - 0.75f) < 1e-6f);
        CHECK(fabsf(p[3].x - 1.0f) < 1e-6f && fabsf(p[3].y - 2.0f) < 1e-6f);
    }
}

static void kernels()
{
    const float albedo[3] = {0.91058f, 0.338275f, 0.2718f};
    const float dmfp[3] = {26.7f, 2.4f, 1.9f};
    const uint32_t counts[3] = {13, 9, 6};
    for (uint32_t count : counts) {
        float k[13][4];
        ages_sslight_epic_mirrored_kernel(k, count, albedo, dmfp, 2.7f);
        CHECK(k[0][3] == 0.0f);
        for (int c = 0; c < 3; ++c) {
            float sum = k[0][c];
            for (uint32_t i = 1; i < count; ++i) {
                sum += 2.0f * k[i][c];
                CHECK(k[i][c] >= 0.0f);
                CHECK(k[i][3] > k[i - 1][3]);
            }
            CHECK(fabsf(sum - 1.0f) < 1e-5f);
        }
    }
}

static void profile_row()
{
    ages_sslight_profile_desc p;
    ages_sslight_epic_default_profile(&p);
    float row[AGES_SSLIGHT_PROFILE_ROW_TEXELS][4];
    ages_sslight_epic_profile_row(&p, row);
    for (uint32_t i = 0; i < AGES_SSLIGHT_PROFILE_ROW_TEXELS; ++i)
        for (int c = 0; c < 4; ++c) CHECK(isfinite(row[i][c]));
    CHECK(fabsf(row[AGES_SSLIGHT_ROW_TINT_SCALE][3] - 0.002f) < 1e-7f);
    const float* last = row[AGES_SSLIGHT_ROW_TRANSMISSION_PROFILE + 31];
    CHECK(last[0] == 0.0f && last[1] == 0.0f && last[2] == 0.0f && last[3] == 1.0f);
}

static void bend()
{
    const int32_t sizes[3][2] = {{1280, 720}, {1920, 1080}, {333, 211}};
    const float lights[5][4] = {{0.0f, 0.0f, 0.5f, 1.0f},
                                {5.0f, 3.0f, 0.5f, 1.0f},
                                {0.2f, 0.9f, 0.0f, 0.0f},
                                {-1.0f, -1.0f, 0.1f, -1.0f},
                                {1000.0f, 0.0f, 0.5f, 1e-9f}};
    for (int si = 0; si < 3; ++si) {
        const int32_t* size = sizes[si];
        for (int li = 0; li < 5; ++li) {
            const float* light = lights[li];
            const int32_t min_bounds[2] = {0, 0};
            ages_sslight_light_shadow out = {};
            ages_sslight_epic_bend_dispatch(light, size, min_bounds, size, 0, &out);
            CHECK(out.technique == AGES_SSLIGHT_TECHNIQUE_BEND);
            CHECK(out.dispatch_count > 0 && out.dispatch_count <= AGES_SSLIGHT_MAX_SHADOW_DISPATCHES);
            for (uint32_t i = 0; i < out.dispatch_count; ++i) {
                CHECK(out.dispatches[i].wave_count[0] == 64);
                CHECK(out.dispatches[i].wave_count[1] > 0 && out.dispatches[i].wave_count[2] > 0);
                CHECK(out.dispatches[i].wave_offset[0] % 64 == 0 && out.dispatches[i].wave_offset[1] % 64 == 0);
            }
        }
    }
}

static void settings()
{
    for (int32_t preset = AGES_SSLIGHT_PRESET_LOW; preset <= AGES_SSLIGHT_PRESET_ULTRA; ++preset) {
        ages_sslight_settings s;
        ages_sslight_epic_default_settings(preset, &s);
        ages_sslight_settings clamped = s;
        ages_sslight_epic_clamp_settings(&clamped);
        CHECK(clamped.ao_tap_level == s.ao_tap_level && clamped.ssr_quality == s.ssr_quality);
        CHECK(clamped.ao_radius_m == s.ao_radius_m && clamped.shadow_flags == s.shadow_flags);
    }
    uint32_t steps = 0, rays = 0;
    ages_sslight_epic_ssr_tier(4, &steps, &rays);
    CHECK(steps == 12 && rays == 12);
}

int main()
{
    gtao_cycle();
    kernels();
    profile_row();
    bend();
    settings();
    printf("%s ages_sslight pure_math\n", failures ? "AGES-FAIL" : "AGES-PASS");
    return failures ? 1 : 0;
}
