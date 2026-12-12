// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load into a fresh plugin, save again: the same bytes, the same handles,
// and the same frames from then on.
#include "sky_test.hpp"

using test::Vec;

namespace {

struct World {
    test::Fixture fx;
    ages_sky second = {};
    ages_sky_view views[3] = {};
    ages_sky_view second_view = {};
    std::vector<ages_sky_fog_volume> volumes;

    explicit World(test::SpaceKind kind) : fx(kind)
    {
        views[0] = fx.view;
        views[1] = fx.create_view(AGES_SKY_VIEW_REFLECTION);
        views[2] = fx.create_view(AGES_SKY_VIEW_SKY_CAPTURE);

        ages_sky_desc sd = {};
        sd.size = sizeof(sd);
        sd.version = AGES_SKY_DESC_VERSION;
        sd.quality_preset = AGES_SKY_PRESET_LOW_END;
        sd.user = 0x1234567890ABCDEFull;
        CHECK(fx.api->sky_create(fx.ctx, &sd, &second) == AGES_OK);
        ages_sky_view_desc vd = {};
        vd.size = sizeof(vd);
        vd.version = AGES_SKY_VIEW_DESC_VERSION;
        vd.user = 42;
        CHECK(fx.api->view_create(fx.ctx, second, &vd, &second_view) == AGES_OK);

        ages_sky_light lights[2] = {fx.sun(35), fx.sun(-4, 200)};
        lights[1].illuminance_lux = 0.2f;
        lights[1].flags = AGES_SKY_LIGHT_ENABLED;
        CHECK(fx.api->set_lights(fx.ctx, fx.sky, lights, 2) == AGES_OK);

        ages_sky_atmosphere a = fx.atmosphere();
        a.mie_scattering_scale_per_km = 0.01f;
        CHECK(fx.api->set_atmosphere(fx.ctx, fx.sky, &a) == AGES_OK);
        ages_sky_height_fog f = fx.fog();
        f.second_density_per_m = 0.001f;
        f.volumetric_distance_m = 90.0f;
        CHECK(fx.api->set_height_fog(fx.ctx, fx.sky, &f) == AGES_OK);
        ages_sky_clouds c = fx.clouds();
        c.model.wind_velocity_m_per_s = fx.host.dir({12, -3, 0.5});
        c.model.seed = 99;
        CHECK(fx.api->set_clouds(fx.ctx, fx.sky, &c) == AGES_OK);

        for (int i = 0; i < 6; ++i) {
            ages_sky_fog_volume_desc d = {};
            CHECK(fx.api->default_fog_volume(fx.ctx, &d) == AGES_OK);
            double p[3];
            fx.host.point({5.0 + 7.0 * i, 1.0 * i, 1.0}, p);
            d.transform.pos = {float(p[0]), float(p[1]), float(p[2])};
            d.transform.rot = {0.1f * float(i), 0.2f, -0.3f, 0.9f};
            d.sort_priority = i - 3;
            ages_sky_fog_volume id = {};
            CHECK(fx.api->fog_volume_create(fx.ctx, fx.sky, &d, &id) == AGES_OK);
            volumes.push_back(id);
        }
        // Leave holes in the pools.
        CHECK(fx.api->fog_volume_destroy(fx.ctx, fx.sky, volumes[2]) == AGES_OK);
        const ages_sky_view spare = fx.create_view(AGES_SKY_VIEW_REFLECTION);
        const ages_sky_view kept = fx.create_view(AGES_SKY_VIEW_REFLECTION);
        CHECK(fx.api->view_destroy(fx.ctx, fx.sky, spare) == AGES_OK);
        CHECK(fx.api->view_destroy(fx.ctx, fx.sky, kept) == AGES_OK);
    }
};

ages_sky_frame_input camera(const test::Host& host, uint32_t frame)
{
    const double t = frame * 0.05;
    ages_sky_frame_input in = test::frame_input(host, {t * 3.0, t, 2.0 + t * 0.2}, {1, 0.1 * sin(t), 0.05}, frame);
    in.jitter_pixels = {frame % 2 ? 0.25f : -0.25f, frame % 3 ? 0.125f : -0.375f, 0.0f};
    return in;
}

// Every view of both skies for one host frame; `mask` removes dirty bits.
void frames_match(World& w, const test::Fixture& other, uint32_t frame, uint32_t mask)
{
    const ages_sky_frame_input in = camera(w.fx.host, frame);
    const struct {
        ages_sky sky;
        ages_sky_view view;
    } all[4] = {{w.fx.sky, w.views[0]}, {w.fx.sky, w.views[1]}, {w.fx.sky, w.views[2]}, {w.second, w.second_view}};
    for (const auto& target : all) {
        test::Frame a, b;
        for (test::Frame* f : {&a, &b}) {
            f->out.size = sizeof(f->out);
            f->out.version = AGES_SKY_FRAME_OUTPUT_VERSION;
        }
        const ages_view ra = {a.volumes, AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW, sizeof(a.volumes[0]), 0};
        const ages_view rb = {b.volumes, AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW, sizeof(b.volumes[0]), 0};
        CHECK(w.fx.api->build_frame(w.fx.ctx, target.sky, target.view, &in, &a.out, &a.constants, &ra) == AGES_OK);
        CHECK(other.api->build_frame(other.ctx, target.sky, target.view, &in, &b.out, &b.constants, &rb) == AGES_OK);
        a.out.dirty &= ~mask;
        b.out.dirty &= ~mask;
        CHECK(memcmp(&a.out, &b.out, sizeof(a.out)) == 0);
        CHECK(memcmp(&a.constants, &b.constants, sizeof(a.constants)) == 0);
        CHECK(memcmp(a.volumes, b.volumes, sizeof(a.volumes)) == 0);
    }
}

void roundtrip()
{
    for (int kind = 0; kind < 3; ++kind) {
        World w{test::SpaceKind(kind)};
        // Views that have not built a frame yet are state too.
        for (uint32_t frame = 0; frame < 40; ++frame) {
            test::Frame f;
            CHECK(f.build(w.fx, camera(w.fx.host, frame), w.views[0]) == AGES_OK);
            if (frame < 5) CHECK(f.build(w.fx, camera(w.fx.host, frame), w.views[1]) == AGES_OK);
        }
        const test::Bytes saved = test::save_state(w.fx.desc, w.fx.ctx);
        CHECK(!saved.empty());

        // A loaded context starts from a freshly initialised plugin.
        test::Fixture other{test::SpaceKind(kind)};
        CHECK(other.desc->state_load(other.ctx, saved.data(), saved.size()) == AGES_ERR_STATE);
        CHECK(other.api->sky_destroy(other.ctx, other.sky) == AGES_OK);
        CHECK(other.desc->state_load(other.ctx, saved.data(), saved.size() - 1) != AGES_OK);
        CHECK(other.desc->state_load(other.ctx, saved.data(), saved.size()) == AGES_OK);
        const test::Bytes again = test::save_state(other.desc, other.ctx);
        CHECK(again == saved);

        ages_sky_info info = {};
        info.size = sizeof(info);
        info.version = AGES_SKY_INFO_VERSION;
        CHECK(other.api->sky_info(other.ctx, w.second, &info) == AGES_OK);
        CHECK(info.user == 0x1234567890ABCDEFull && info.view_count == 1);
        CHECK(other.api->sky_info(other.ctx, w.fx.sky, &info) == AGES_OK);
        CHECK(info.view_count == 3 && info.fog_volume_count == 5);
        // A volume destroyed before the save stays destroyed.
        CHECK(other.api->fog_volume_destroy(other.ctx, w.fx.sky, w.volumes[2]) == AGES_ERR_INVALID_HANDLE);

        // The LUTs are rebuilt once after a load; histories carry over.
        const uint32_t luts =
            AGES_SKY_DIRTY_TRANSMITTANCE_LUT | AGES_SKY_DIRTY_MULTI_SCATTERING | AGES_SKY_DIRTY_DISTANT_SKY_LIGHT;
        frames_match(w, other, 40, luts);
        for (uint32_t frame = 41; frame < 60; ++frame) frames_match(w, other, frame, 0);

        // The same ids are handed out afterwards.
        ages_sky_view va = w.fx.create_view(AGES_SKY_VIEW_MAIN), vb = {};
        ages_sky_view_desc vd = {};
        vd.size = sizeof(vd);
        vd.version = AGES_SKY_VIEW_DESC_VERSION;
        CHECK(other.api->view_create(other.ctx, w.fx.sky, &vd, &vb) == AGES_OK);
        CHECK(va.id == vb.id);
    }
}

void empty_roundtrip()
{
    test::Fixture a;
    CHECK(a.api->sky_destroy(a.ctx, a.sky) == AGES_OK);
    const test::Bytes saved = test::save_state(a.desc, a.ctx);
    test::Fixture b;
    CHECK(b.api->sky_destroy(b.ctx, b.sky) == AGES_OK);
    CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size()) == AGES_OK);
    CHECK(test::save_state(b.desc, b.ctx) == saved);
}

} // namespace

int main()
{
    test::section("state roundtrip in three spaces", roundtrip);
    test::section("state roundtrip with nothing alive", empty_roundtrip);
    CHECK(test::g_live == 0);
    return test::done();
}
