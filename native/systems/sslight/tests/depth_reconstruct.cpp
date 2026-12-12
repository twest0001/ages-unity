// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The constant block's depth and unprojection must invert the host's projection,
// whatever its clip convention.
#include <math.h>

#include "sslight_test_host.hpp"

namespace {

// Column-major perspective, view space +z forward.
void perspective(float m[16], float p00, float p11, float near_z, float far_z, bool zero_to_one, bool reversed)
{
    for (int i = 0; i < 16; ++i) m[i] = 0.0f;
    // ndc_z = a + b / view_z; its value at near and far.
    const float at_near = reversed ? 1.0f : (zero_to_one ? 0.0f : -1.0f);
    const float at_far = reversed ? (zero_to_one ? 0.0f : -1.0f) : 1.0f;
    const float b = (at_near - at_far) / (1.0f / near_z - 1.0f / far_z);
    m[0] = p00;
    m[5] = p11;
    m[10] = at_near - b / near_z;
    m[11] = 1.0f;
    m[14] = b;
}

void orthographic(float m[16], float half_w, float half_h, float near_z, float far_z, bool reversed)
{
    for (int i = 0; i < 16; ++i) m[i] = 0.0f;
    const float at_near = reversed ? 1.0f : 0.0f;
    const float at_far = reversed ? 0.0f : 1.0f;
    m[0] = 1.0f / half_w;
    m[5] = 1.0f / half_h;
    m[10] = (at_far - at_near) / (far_z - near_z);
    m[14] = at_near - m[10] * near_z;
    m[15] = 1.0f;
}

void check(const ages_sslight_frame_input& in, const char* name)
{
    sslight_test::Host host(1.0f);
    ages_sslight_frame_output out = {};
    out.size = sizeof(out);
    out.version = AGES_SSLIGHT_FRAME_OUTPUT_VERSION;
    ages_sslight_gpu_constants c;
    SSL_CHECK(host.api->build_frame(host.ctx, host.view, &in, &out, &c) == AGES_OK);
    const bool ortho = (in.clip_flags & AGES_SSLIGHT_CLIP_ORTHOGRAPHIC) != 0u;
    const bool zto = (in.clip_flags & AGES_SSLIGHT_CLIP_DEPTH_ZERO_TO_ONE) != 0u;
    const float* m = in.view_to_clip;
    float worst = 0.0f;
    const float depths[4] = {0.2f, 1.0f, 7.5f, 60.0f};
    const float xs[3] = {-0.8f, 0.0f, 0.5f};
    for (float z : depths) {
        for (float x : xs) {
            const float y = 0.3f * x + 0.1f;
            const float clip_x = m[0] * x + m[8] * z + m[12];
            const float clip_y = m[5] * y + m[9] * z + m[13];
            const float clip_z = m[10] * z + m[14];
            const float w = m[11] * z + m[15];
            const float device = zto ? clip_z / w : clip_z / w * 0.5f + 0.5f;
            const float v = device * c.view.depth.x + c.view.depth.y;
            const float view_z = ortho ? v : 1.0f / v;
            const float scale = ortho ? 1.0f : view_z;
            const float rx = (clip_x / w * c.view.unproject.x + c.view.unproject.z) * scale;
            const float ry = (clip_y / w * c.view.unproject.y + c.view.unproject.w) * scale;
            const float error = fmaxf(fabsf(view_z - z), fmaxf(fabsf(rx - x), fabsf(ry - y))) / z;
            worst = fmaxf(worst, error);
        }
    }
    printf("%s: worst relative error %g\n", name, double(worst));
    SSL_CHECK(worst < 1e-3f);
}

}  // namespace

int main()
{
    const uint32_t zto = AGES_SSLIGHT_CLIP_DEPTH_ZERO_TO_ONE;
    const uint32_t rev = AGES_SSLIGHT_CLIP_REVERSED_Z;
    ages_sslight_frame_input in = sslight_test::input(zto | rev | AGES_SSLIGHT_CLIP_UV_Y_DOWN);
    perspective(in.view_to_clip, 0.75f, 1.333f, 0.1f, 500.0f, true, true);
    check(in, "D3D reversed");
    in = sslight_test::input(zto);
    perspective(in.view_to_clip, 0.75f, 1.333f, 0.1f, 500.0f, true, false);
    check(in, "forward [0,1]");
    in = sslight_test::input(0u);
    perspective(in.view_to_clip, 0.75f, 1.333f, 0.1f, 500.0f, false, false);
    check(in, "GL [-1,1]");
    in = sslight_test::input(zto | rev | AGES_SSLIGHT_CLIP_ORTHOGRAPHIC);
    orthographic(in.view_to_clip, 8.0f, 4.5f, 0.1f, 500.0f, true);
    check(in, "orthographic");
    printf("%s sslight depth reconstruction\n", sslight_test::g_failures ? "AGES-FAIL" : "AGES-PASS");
    return sslight_test::g_failures ? 1 : 0;
}
