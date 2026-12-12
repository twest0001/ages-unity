// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A host in centimetres and a host in metres must describe the same scene: every
// length in the constant block scales by 100, everything else is unchanged.
#include <math.h>

#include "sslight_test_host.hpp"

namespace {

bool near_equal(float a, float b) { return fabsf(a - b) <= 1e-4f * fmaxf(1.0f, fabsf(a)); }

ages_sslight_gpu_constants constants(float meters_per_unit)
{
    sslight_test::Host host(meters_per_unit);
    ages_sslight_settings s = {};
    s.size = sizeof(s);
    s.version = AGES_SSLIGHT_SETTINGS_VERSION;
    SSL_CHECK(host.api->get_settings(host.ctx, host.view, &s) == AGES_OK);
    s.effects = AGES_SSLIGHT_EFFECT_AO | AGES_SSLIGHT_EFFECT_SHADOWS;
    SSL_CHECK(host.api->set_settings(host.ctx, host.view, &s) == AGES_OK);

    ages_sslight_frame_input in = sslight_test::input(AGES_SSLIGHT_CLIP_DEPTH_ZERO_TO_ONE |
                                                      AGES_SSLIGHT_CLIP_REVERSED_Z);
    const float near_z = 0.1f / meters_per_unit;
    in.view_to_clip[0] = 0.5625f;
    in.view_to_clip[5] = 1.0f;
    in.view_to_clip[11] = 1.0f;
    in.view_to_clip[14] = near_z;
    in.light_count = 1;
    in.lights[0].kind = AGES_SSLIGHT_LIGHT_DIRECTIONAL;
    in.lights[0].vector = {0.0f, 0.6f, 0.8f};
    in.lights[0].intensity = 1.0f;

    ages_sslight_frame_output out = {};
    out.size = sizeof(out);
    out.version = AGES_SSLIGHT_FRAME_OUTPUT_VERSION;
    ages_sslight_gpu_constants c;
    SSL_CHECK(host.api->build_frame(host.ctx, host.view, &in, &out, &c) == AGES_OK);
    return c;
}

}  // namespace

int main()
{
    const ages_sslight_gpu_constants m = constants(1.0f);
    const ages_sslight_gpu_constants cm = constants(0.01f);
    SSL_CHECK(near_equal(cm.ao.params.x, m.ao.params.x));          // intensity
    SSL_CHECK(near_equal(cm.ao.params.z, m.ao.params.z * 100.0f)); // bias
    SSL_CHECK(near_equal(cm.ao.params.w, m.ao.params.w * 100.0f)); // radius
    SSL_CHECK(near_equal(cm.ao.fade.x * 100.0f, m.ao.fade.x));     // 1 / fade radius
    SSL_CHECK(near_equal(cm.ao.fade.y, m.ao.fade.y));
    SSL_CHECK(near_equal(cm.ao.fade.w, m.ao.fade.w));              // pixels, not length
    SSL_CHECK(near_equal(cm.shadow.intensity.z, m.shadow.intensity.z * 100.0f));
    SSL_CHECK(near_equal(cm.shadow.intensity.w * 100.0f, m.shadow.intensity.w));
    SSL_CHECK(near_equal(cm.shadow.lights[0].w, m.shadow.lights[0].w)); // screen fraction
    SSL_CHECK(near_equal(cm.view.scales.w, m.view.scales.w * 100.0f));
    printf("%s sslight space invariance\n", sslight_test::g_failures ? "AGES-FAIL" : "AGES-PASS");
    return sslight_test::g_failures ? 1 : 0;
}
