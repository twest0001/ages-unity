// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Clipmap placement: snapping and page offsets under camera motion, the depth
// guard band, depth range and resolution bias against the formulas.
#include "tests/vsm_test.hpp"

using namespace test;

namespace {

constexpr int kFirst = -1, kLast = 15, kCount = kLast - kFirst + 1;

double radius_of(int level) { return pow(2.0, level + 1.0); }

// A light shining straight down: in light view space x = -world X, y = -world Y,
// z = -world Z (up = forward = +X, right = -Y).
struct Pan {
    Vsm vsm;
    ages_vsm_light sun;
    ages_vsm_view view;
    double x = 0, y = 0, z = 0;
    FrameOut last;

    Pan()
    {
        sun = vsm.light(directional(0, 0, -1));
        view = vsm.view(camera(0, 0, 0));
        // Uncached, then the first cached frame; from the third on pages are kept.
        for (int i = 0; i < 3; ++i) step(0, 0, 0);
    }
    void step(double nx, double ny, double nz)
    {
        const ages_vsm_view_desc d = camera(nx, ny, nz);
        CHECK_OK(vsm.api->view_update(vsm.ctx, view, &d));
        last = vsm.frame({{view, sun}});
        x = nx, y = ny, z = nz;
    }
};

void panning()
{
    Pan p;
    CHECK(p.last.bindings.size() == 1 && p.last.bindings[0].map_count == uint32_t(kCount));
    CHECK(p.last.bindings[0].flags == (AGES_VSM_BINDING_RENDER | AGES_VSM_BINDING_DIRECTIONAL));
    CHECK(p.last.views.size() == size_t(kCount));

    const double r0 = radius_of(kFirst), page = r0 / 32.0, texel = page / 128.0;
    // One texel, one page, ten pages, one snap, ten snaps, a diagonal, back again.
    const double moves[][2] = {{texel, 0},      {page, 0},        {10 * page, 0},     {40 * page, 0},
                               {320 * page, 0}, {320 * page, -75 * page}, {0, 0},     {-1000.25, 513.5}};
    for (const auto& m : moves) {
        const double px = p.x, py = p.y;
        p.step(m[0], m[1], 0);
        const int32_t id = p.last.bindings[0].vsm_id;
        for (int i = 0; i < kCount; ++i) {
            const double r = radius_of(kFirst + i);
            // corner = (-round(view.x / r) + 2, round(view.y / r) + 2), 32 pages each.
            const double ux0 = floor(-px / r + 0.5), uy0 = floor(-py / r + 0.5);
            const double ux1 = floor(-m[0] / r + 0.5), uy1 = floor(-m[1] / r + 0.5);
            const ages_vsm_next_data& n = p.last.next[id + i];
            CHECK(n.flags == (AGES_VSM_NEXT_KEEP_PAGE | AGES_VSM_NEXT_ID_VALID));
            CHECK(n.next_id == id + i);
            CHECK(n.page_offset_x == int32_t(-(ux1 - ux0) * 32));
            CHECK(n.page_offset_y == int32_t((uy1 - uy0) * 32));
        }
    }
    // Texel and page moves stayed inside the snap: no level panned at all.
    p.step(0, 0, 0);
    p.step(page * 10, 0, 0);
    for (int i = 0; i < kCount; ++i) {
        const ages_vsm_next_data& n = p.last.next[p.last.bindings[0].vsm_id + i];
        CHECK(n.page_offset_x == 0 && n.page_offset_y == 0);
    }
}

void guard_band()
{
    const double r0 = radius_of(kFirst);
    const double range = r0 * 1000.0;  // z range scale
    for (int inside = 0; inside < 2; ++inside) {
        Pan p;
        // The cached level is kept while |dz| + radius <= 0.9 * range.
        const double dz = 0.9 * range - r0 + (inside ? -0.25 : 0.25);
        p.step(0, 0, dz);
        const int32_t id = p.last.bindings[0].vsm_id;
        CHECK(((p.last.next[id].flags & AGES_VSM_NEXT_KEEP_PAGE) != 0) == (inside != 0));
        for (int i = 1; i < kCount; ++i) CHECK(p.last.next[id + i].flags & AGES_VSM_NEXT_KEEP_PAGE);
    }
}

// ShadowViewToClip of level i against the reversed-Z ortho formula, and the
// resolution bias against log2(0.5 / P00 * 16384 / width) plus the ramp.
void depth_and_bias()
{
    const struct {
        double x, y, z;
        float fov;
        int width;
        float light_bias;
    } cases[3] = {{0, 0, 0, 1.5707963f, 1920, 0.0f}, {12.5, -3, 40, 1.0f, 1280, 0.5f}, {-800, 90, -15, 2.0f, 640, -1.0f}};
    for (const auto& c : cases) {
        Vsm vsm;
        ages_vsm_config cfg = vsm.config();
        cfg.resolution_lod_bias_directional = 0.25f;
        cfg.resolution_lod_bias_directional_moving = 1.25f;
        vsm.configure(cfg);
        ages_vsm_light_desc sun_desc = directional(0, 0, -1);
        sun_desc.resolution_lod_bias = c.light_bias;
        const ages_vsm_light sun = vsm.light(sun_desc);
        const ages_vsm_view view = vsm.view(camera(c.x, c.y, c.z, 0, c.fov, c.width, 720));

        const double p00 = 1.0 / tan(c.fov * 0.5);
        const double lod = log2(0.5 / p00 * 16384.0 / c.width);
        // The light counts as moving, ramping to still over 10 frames.
        for (int f = 0; f < 13; ++f) {
            const FrameOut o = vsm.frame({{view, sun}});
            const double mobility = f < 10 ? 1.0 - f / 10.0 : 0.0;
            const double bias = fmax(0.0, 0.25 + mobility * 1.0 + lod + c.light_bias);
            const int32_t id = o.bindings[0].vsm_id;
            for (int i = 0; i < kCount; ++i) {
                const Record* r = vsm.record(o, id + i);
                CHECK(r != nullptr);
                if (!r) continue;
                CHECK_NEAR(r->f(kRecResolutionLodBias), bias, 1e-5);
                const double radius = radius_of(kFirst + i);
                const double range_z = radius * 1000.0;
                // Camera still: the cached centre is the current one.
                CHECK_NEAR(r->f(kRecViewToClip + 0), 1.0 / (2.0 * radius), 1e-6 / radius);
                CHECK_NEAR(r->f(kRecViewToClip + 5 * 4), 1.0 / (2.0 * radius), 1e-6 / radius);
                CHECK_NEAR(r->f(kRecViewToClip + 10 * 4), -0.5 / range_z, 1e-9 / radius);
                CHECK_NEAR(r->f(kRecViewToClip + 14 * 4), 1.0 - range_z * 0.5 / range_z, 1e-6);
                CHECK(r->i(kRecLightType) == AGES_VSM_LIGHT_DIRECTIONAL);
                const uint32_t packed = static_cast<uint32_t>(r->i(kRecClipLevel));
                CHECK((packed >> 16) == uint32_t(kFirst + i + 1024) && ((packed >> 8) & 255u) == uint32_t(i) &&
                      (packed & 255u) == uint32_t(kCount - i));
            }
        }
        // Raising the camera along the light shifts the depth centre by the same amount.
        const ages_vsm_view_desc up = camera(c.x, c.y, c.z + 5.0, 0, c.fov, c.width, 720);
        CHECK_OK(vsm.api->view_update(vsm.ctx, view, &up));
        const FrameOut o = vsm.frame({{view, sun}});
        for (int i = 0; i < kCount; ++i) {
            const Record* r = vsm.record(o, o.bindings[0].vsm_id + i);
            const double range_z = radius_of(kFirst + i) * 1000.0;
            const double delta = -5.0;  // view z = -world z
            if (r) CHECK_NEAR(r->f(kRecViewToClip + 14 * 4), 1.0 - (range_z + delta) * 0.5 / range_z, 1e-6);
        }
    }
}

// A point keeps its place in the shadow map when the camera pans: the same
// world point projects to the same virtual texel after offsetting by the pages.
void stable_projection()
{
    Pan p;
    auto texel = [&](const FrameOut& o, int level, double wx, double wy, double* u, double* v) {
        const ages_vsm_raster_view& r = o.views[level];
        const double t[3] = {wx + r.pre_view_translation_high[0] + double(r.pre_view_translation_low[0]),
                             wy + r.pre_view_translation_high[1] + double(r.pre_view_translation_low[1]),
                             0.0 + r.pre_view_translation_high[2] + double(r.pre_view_translation_low[2])};
        const float* m = r.translated_world_to_clip;
        const double cx = m[0] * t[0] + m[1] * t[1] + m[2] * t[2] + m[3];
        const double cy = m[4] * t[0] + m[5] * t[1] + m[6] * t[2] + m[7];
        *u = (0.5 + 0.5 * cx) * 16384.0;
        *v = (0.5 - 0.5 * cy) * 16384.0;
    };
    const FrameOut before = p.last;
    p.step(97.0, -33.0, 0);
    const int32_t id = p.last.bindings[0].vsm_id;
    for (int i = 4; i < kCount; ++i) {
        double u0, v0, u1, v1;
        texel(before, i, 1.0, 2.0, &u0, &v0);
        texel(p.last, i, 1.0, 2.0, &u1, &v1);
        const ages_vsm_next_data& n = p.last.next[id + i];
        // A cached page moves by +offset into the new address space.
        CHECK_NEAR(u1, u0 + n.page_offset_x * 128.0, 0.05);
        CHECK_NEAR(v1, v0 + n.page_offset_y * 128.0, 0.05);
    }
}

}  // namespace

int main()
{
    section("clipmap panning: exact page offsets, no re-render", panning);
    section("clipmap depth guard band", guard_band);
    section("clipmap depth range and resolution bias, 3 views", depth_and_bias);
    section("clipmap texels follow the page offsets", stable_projection);
    return finish();
}
