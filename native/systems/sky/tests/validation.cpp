// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Every exported function against null pointers, stale handles, wrong
// size/version, NaN, infinities and out-of-range values.
#include "sky_test.hpp"

#include <math.h>

namespace {

const float kNaN = NAN;
const float kInf = INFINITY;

template <class T>
T block(uint32_t version)
{
    T t = {};
    t.size = sizeof(t);
    t.version = version;
    return t;
}

void entry_and_defaults()
{
    CHECK(ages_plugin_get(AGES_ABI_MAJOR + 1) == nullptr);
    test::Fixture fx;
    const ages_plugin_desc* desc = fx.desc;
    const ages_sky_api* api = fx.api;

    ages_plugin_ctx* ctx = nullptr;
    CHECK(desc->init(nullptr, &ctx) == AGES_ERR_INVALID_ARG);
    CHECK(desc->init(&fx.host.api, nullptr) == AGES_ERR_INVALID_ARG);
    ages_host_api small = fx.host.api;
    small.size = 4;
    CHECK(desc->init(&small, &ctx) == AGES_ERR_INVALID_ARG);
    ages_space space = fx.host.space;
    ages_host_api bad = fx.host.api;
    bad.space = &space;
    for (float mpu : {0.0f, -1.0f, kNaN, kInf}) {
        space.meters_per_unit = mpu;
        CHECK(desc->init(&bad, &ctx) == AGES_ERR_INVALID_ARG);
    }
    bad.space = nullptr;
    CHECK(desc->init(&bad, &ctx) == AGES_ERR_INVALID_ARG);
    desc->shutdown(nullptr);

    int64_t value = 0;
    CHECK(desc->query(fx.ctx, "gpu_layout", &value) == AGES_OK && value == int64_t(sizeof(ages_sky_gpu_constants)));
    CHECK(desc->query(fx.ctx, "nothing", &value) == AGES_ERR_NOT_FOUND);
    CHECK(desc->query(nullptr, "max_skies", &value) == AGES_ERR_INVALID_ARG);
    CHECK(desc->query(fx.ctx, nullptr, &value) == AGES_ERR_INVALID_ARG);
    CHECK(desc->query(fx.ctx, "max_skies", nullptr) == AGES_ERR_INVALID_ARG);

    auto q = block<ages_sky_quality>(AGES_SKY_QUALITY_VERSION);
    CHECK(api->quality_preset(nullptr, 0, &q) == AGES_ERR_INVALID_ARG);
    CHECK(api->quality_preset(fx.ctx, -1, &q) == AGES_ERR_INVALID_ARG);
    CHECK(api->quality_preset(fx.ctx, 99, &q) == AGES_ERR_INVALID_ARG);
    CHECK(api->quality_preset(fx.ctx, 0, nullptr) == AGES_ERR_INVALID_ARG);
    q.size = 4;
    CHECK(api->quality_preset(fx.ctx, 0, &q) == AGES_ERR_INVALID_ARG);
    q.size = sizeof(q);
    q.version = AGES_SKY_QUALITY_VERSION + 1;
    CHECK(api->quality_preset(fx.ctx, 0, &q) == AGES_ERR_VERSION);
    // A shorter block from an older host gets only the fields it has.
    q = block<ages_sky_quality>(AGES_SKY_QUALITY_VERSION);
    q.size = 16;
    q.transmittance_lut_width = 7;
    CHECK(api->quality_preset(fx.ctx, 0, &q) == AGES_OK && q.transmittance_lut_width == 7);

    CHECK(api->default_atmosphere(nullptr, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(api->default_atmosphere(fx.ctx, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(api->default_height_fog(fx.ctx, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(api->default_clouds(fx.ctx, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(api->default_light(fx.ctx, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(api->default_fog_volume(fx.ctx, nullptr) == AGES_ERR_INVALID_ARG);
    ages_sky_light light = {};
    ages_sky_fog_volume_desc volume = {};
    CHECK(api->default_light(nullptr, &light) == AGES_ERR_INVALID_ARG);
    CHECK(api->default_fog_volume(nullptr, &volume) == AGES_ERR_INVALID_ARG);
}

// One parameter block: set and get against every bad argument.
template <class T, class Set, class Get>
void parameter_block(test::Fixture& fx, uint32_t version, T good, Set set, Get get, float T::*field)
{
    const ages_sky stale = {fx.sky.id ^ (1ull << 32)};
    CHECK(set(fx.ctx, fx.sky, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(set(nullptr, fx.sky, &good) == AGES_ERR_INVALID_ARG);
    CHECK(set(fx.ctx, ages_sky{}, &good) == AGES_ERR_INVALID_HANDLE);
    CHECK(set(fx.ctx, stale, &good) == AGES_ERR_INVALID_HANDLE);
    T bad = good;
    bad.size = 4;
    CHECK(set(fx.ctx, fx.sky, &bad) == AGES_ERR_INVALID_ARG);
    bad = good;
    bad.version = 0;
    CHECK(set(fx.ctx, fx.sky, &bad) == AGES_ERR_VERSION);
    bad.version = version + 1;
    CHECK(set(fx.ctx, fx.sky, &bad) == AGES_ERR_VERSION);
    for (float v : {kNaN, kInf, -kInf}) {
        bad = good;
        bad.*field = v;
        CHECK(set(fx.ctx, fx.sky, &bad) == AGES_ERR_INVALID_ARG);
    }
    // Absurd finite values are clamped, not refused.
    for (float v : {-3e38f, 3e38f}) {
        bad = good;
        bad.*field = v;
        CHECK(set(fx.ctx, fx.sky, &bad) == AGES_OK);
        T back = block<T>(version);
        CHECK(get(fx.ctx, fx.sky, &back) == AGES_OK);
        CHECK(back.*field != v && isfinite(back.*field));
    }
    CHECK(set(fx.ctx, fx.sky, &good) == AGES_OK);

    T back = block<T>(version);
    CHECK(get(nullptr, fx.sky, &back) == AGES_ERR_INVALID_ARG);
    CHECK(get(fx.ctx, fx.sky, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(get(fx.ctx, stale, &back) == AGES_ERR_INVALID_HANDLE);
    back.version = version + 1;
    CHECK(get(fx.ctx, fx.sky, &back) == AGES_ERR_VERSION);
}

void parameter_blocks()
{
    test::Fixture fx;
    const ages_sky_api* api = fx.api;
    parameter_block(fx, AGES_SKY_QUALITY_VERSION, fx.quality(), api->set_quality, api->get_quality,
                    &ages_sky_quality::ap_volume_depth_km);
    parameter_block(fx, AGES_SKY_ATMOSPHERE_VERSION, fx.atmosphere(), api->set_atmosphere, api->get_atmosphere,
                    &ages_sky_atmosphere::ground_radius_km);
    parameter_block(fx, AGES_SKY_HEIGHT_FOG_VERSION, fx.fog(), api->set_height_fog, api->get_height_fog,
                    &ages_sky_height_fog::density_per_m);
    parameter_block(fx, AGES_SKY_CLOUDS_VERSION, fx.clouds(), api->set_clouds, api->get_clouds,
                    &ages_sky_clouds::layer_height_km);

    ages_sky_light lights[3] = {fx.sun(10), fx.sun(20), fx.sun(30)};
    CHECK(api->set_lights(nullptr, fx.sky, lights, 1) == AGES_ERR_INVALID_ARG);
    CHECK(api->set_lights(fx.ctx, fx.sky, nullptr, 1) == AGES_ERR_INVALID_ARG);
    CHECK(api->set_lights(fx.ctx, fx.sky, lights, 3) == AGES_ERR_INVALID_ARG);
    CHECK(api->set_lights(fx.ctx, ages_sky{}, lights, 1) == AGES_ERR_INVALID_HANDLE);
    lights[0].direction_to_light = {0, 0, 0};
    CHECK(api->set_lights(fx.ctx, fx.sky, lights, 1) == AGES_ERR_INVALID_ARG);
    lights[0] = fx.sun(10);
    lights[0].illuminance_lux = kNaN;
    CHECK(api->set_lights(fx.ctx, fx.sky, lights, 1) == AGES_ERR_INVALID_ARG);
    CHECK(api->set_lights(fx.ctx, fx.sky, nullptr, 0) == AGES_OK);

    ages_sky_light_result results[2] = {};
    CHECK(api->lights_evaluate(nullptr, fx.sky, results, 1) == AGES_ERR_INVALID_ARG);
    CHECK(api->lights_evaluate(fx.ctx, fx.sky, nullptr, 1) == AGES_ERR_INVALID_ARG);
    CHECK(api->lights_evaluate(fx.ctx, fx.sky, results, 3) == AGES_ERR_INVALID_ARG);
    CHECK(api->lights_evaluate(fx.ctx, ages_sky{}, results, 1) == AGES_ERR_INVALID_HANDLE);
    CHECK(api->lights_evaluate(fx.ctx, fx.sky, results, 2) == AGES_OK);

    ages_vec3 directions[3] = {fx.host.dir({0, 0, 1}), {0, 0, 0}, {kNaN, 0, 0}};
    ages_sky_rgb t[3] = {};
    CHECK(api->light_transmittance(nullptr, fx.sky, directions, t, 1) == AGES_ERR_INVALID_ARG);
    CHECK(api->light_transmittance(fx.ctx, fx.sky, nullptr, t, 1) == AGES_ERR_INVALID_ARG);
    CHECK(api->light_transmittance(fx.ctx, fx.sky, directions, nullptr, 1) == AGES_ERR_INVALID_ARG);
    CHECK(api->light_transmittance(fx.ctx, ages_sky{}, directions, t, 1) == AGES_ERR_INVALID_HANDLE);
    CHECK(api->light_transmittance(fx.ctx, fx.sky, nullptr, nullptr, 0) == AGES_OK);
    CHECK(api->light_transmittance(fx.ctx, fx.sky, directions, t, 3) == AGES_ERR_INVALID_ARG);
    CHECK(t[0].g > 0.0f && t[0].g < 1.0f && t[1].g == 1.0f && t[2].g == 1.0f);
}

void handles_and_limits()
{
    test::Fixture fx;
    const ages_sky_api* api = fx.api;
    auto sd = block<ages_sky_desc>(AGES_SKY_DESC_VERSION);
    ages_sky sky = {123};
    CHECK(api->sky_create(nullptr, &sd, &sky) == AGES_ERR_INVALID_ARG);
    CHECK(api->sky_create(fx.ctx, nullptr, &sky) == AGES_ERR_INVALID_ARG);
    CHECK(api->sky_create(fx.ctx, &sd, nullptr) == AGES_ERR_INVALID_ARG);
    sd.size = 8;
    CHECK(api->sky_create(fx.ctx, &sd, &sky) == AGES_ERR_INVALID_ARG && sky.id == AGES_NULL_ID);
    sd.size = sizeof(sd);
    sd.version = 9;
    CHECK(api->sky_create(fx.ctx, &sd, &sky) == AGES_ERR_VERSION);
    sd.version = AGES_SKY_DESC_VERSION;
    sd.quality_preset = 99;
    CHECK(api->sky_create(fx.ctx, &sd, &sky) == AGES_ERR_INVALID_ARG);
    sd.quality_preset = 0;
    sd.view_capacity = 0xFFFFFFFFu;
    sd.fog_volume_capacity = 0xFFFFFFFFu;
    for (uint32_t i = 1; i < AGES_SKY_MAX_SKIES; ++i) CHECK(api->sky_create(fx.ctx, &sd, &sky) == AGES_OK);
    ages_sky extra = {};
    CHECK(api->sky_create(fx.ctx, &sd, &extra) == AGES_ERR_STATE);
    CHECK(api->sky_destroy(nullptr, sky) == AGES_ERR_INVALID_ARG);
    CHECK(api->sky_destroy(fx.ctx, sky) == AGES_OK);
    CHECK(api->sky_destroy(fx.ctx, sky) == AGES_ERR_INVALID_HANDLE);

    auto info = block<ages_sky_info>(AGES_SKY_INFO_VERSION);
    CHECK(api->sky_info(nullptr, fx.sky, &info) == AGES_ERR_INVALID_ARG);
    CHECK(api->sky_info(fx.ctx, fx.sky, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(api->sky_info(fx.ctx, sky, &info) == AGES_ERR_INVALID_HANDLE);
    info.version = 7;
    CHECK(api->sky_info(fx.ctx, fx.sky, &info) == AGES_ERR_VERSION);

    // Views.
    auto vd = block<ages_sky_view_desc>(AGES_SKY_VIEW_DESC_VERSION);
    ages_sky_view view = {};
    CHECK(api->view_create(nullptr, fx.sky, &vd, &view) == AGES_ERR_INVALID_ARG);
    CHECK(api->view_create(fx.ctx, fx.sky, nullptr, &view) == AGES_ERR_INVALID_ARG);
    CHECK(api->view_create(fx.ctx, fx.sky, &vd, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(api->view_create(fx.ctx, sky, &vd, &view) == AGES_ERR_INVALID_HANDLE);
    vd.kind = 3;
    CHECK(api->view_create(fx.ctx, fx.sky, &vd, &view) == AGES_ERR_INVALID_ARG);
    vd.kind = AGES_SKY_VIEW_MAIN;
    vd.size = 4;
    CHECK(api->view_create(fx.ctx, fx.sky, &vd, &view) == AGES_ERR_INVALID_ARG);
    vd.size = sizeof(vd);
    vd.version = 2;
    CHECK(api->view_create(fx.ctx, fx.sky, &vd, &view) == AGES_ERR_VERSION);
    vd.version = AGES_SKY_VIEW_DESC_VERSION;
    for (uint32_t i = 1; i < AGES_SKY_MAX_VIEWS; ++i) CHECK(api->view_create(fx.ctx, fx.sky, &vd, &view) == AGES_OK);
    CHECK(api->view_create(fx.ctx, fx.sky, &vd, &view) == AGES_ERR_STATE);
    CHECK(api->view_destroy(nullptr, fx.sky, view) == AGES_ERR_INVALID_ARG);
    CHECK(api->view_destroy(fx.ctx, fx.sky, ages_sky_view{}) == AGES_ERR_INVALID_HANDLE);
}

void fog_volumes()
{
    test::Fixture fx;
    const ages_sky_api* api = fx.api;
    ages_sky_fog_volume_desc good = {};
    CHECK(api->default_fog_volume(fx.ctx, &good) == AGES_OK);
    ages_sky_fog_volume id = {};
    CHECK(api->fog_volume_create(nullptr, fx.sky, &good, &id) == AGES_ERR_INVALID_ARG);
    CHECK(api->fog_volume_create(fx.ctx, fx.sky, nullptr, &id) == AGES_ERR_INVALID_ARG);
    CHECK(api->fog_volume_create(fx.ctx, fx.sky, &good, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(api->fog_volume_create(fx.ctx, ages_sky{}, &good, &id) == AGES_ERR_INVALID_HANDLE);
    ages_sky_fog_volume_desc bad = good;
    bad.transform.pos.x = kNaN; // AGES-AXIS-OK: any component
    CHECK(api->fog_volume_create(fx.ctx, fx.sky, &bad, &id) == AGES_ERR_INVALID_ARG && id.id == AGES_NULL_ID);
    bad = good;
    bad.transform.rot = {0, 0, 0, 0};
    CHECK(api->fog_volume_create(fx.ctx, fx.sky, &bad, &id) == AGES_ERR_INVALID_ARG);
    bad = good;
    bad.height_falloff = kInf;
    CHECK(api->fog_volume_create(fx.ctx, fx.sky, &bad, &id) == AGES_ERR_INVALID_ARG);

    // Absurd finite values are clamped.
    bad = good;
    bad.transform.scale = {3e38f, -3e38f, 0.0f};
    bad.transform.pos = {3e38f, -3e38f, 0.0f};
    bad.radial_density = 1e30f;
    bad.sort_priority = 100000;
    bad.enabled = 7;
    CHECK(api->fog_volume_create(fx.ctx, fx.sky, &bad, &id) == AGES_OK);
    test::Frame f;
    CHECK(f.build(fx, test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0})) == AGES_OK);

    ages_sky_fog_volume ids[2] = {{999}, id};
    ages_sky_fog_volume_desc descs[2] = {good, good};
    CHECK(api->fog_volumes_update(nullptr, fx.sky, ids, descs, 2) == AGES_ERR_INVALID_ARG);
    CHECK(api->fog_volumes_update(fx.ctx, fx.sky, nullptr, descs, 2) == AGES_ERR_INVALID_ARG);
    CHECK(api->fog_volumes_update(fx.ctx, fx.sky, ids, nullptr, 2) == AGES_ERR_INVALID_ARG);
    CHECK(api->fog_volumes_update(fx.ctx, ages_sky{}, ids, descs, 2) == AGES_ERR_INVALID_HANDLE);
    CHECK(api->fog_volumes_update(fx.ctx, fx.sky, nullptr, nullptr, 0) == AGES_OK);
    // The stale first entry is skipped, the second still applied.
    CHECK(api->fog_volumes_update(fx.ctx, fx.sky, ids, descs, 2) == AGES_ERR_INVALID_HANDLE);
    CHECK(f.build(fx, test::frame_input(fx.host, {-20, 0, 0}, {1, 0, 0}, 1)) == AGES_OK);
    CHECK(f.out.fog_volume_count == 1);

    // A volume belongs to its sky.
    auto sd = block<ages_sky_desc>(AGES_SKY_DESC_VERSION);
    ages_sky other = {};
    CHECK(api->sky_create(fx.ctx, &sd, &other) == AGES_OK);
    CHECK(api->fog_volume_destroy(fx.ctx, other, id) == AGES_ERR_INVALID_HANDLE);
    CHECK(api->fog_volume_destroy(nullptr, fx.sky, id) == AGES_ERR_INVALID_ARG);
    CHECK(api->fog_volume_destroy(fx.ctx, fx.sky, id) == AGES_OK);
    CHECK(api->fog_volume_destroy(fx.ctx, fx.sky, id) == AGES_ERR_INVALID_HANDLE);

    for (uint32_t i = 0; i < AGES_SKY_MAX_FOG_VOLUMES; ++i)
        CHECK(api->fog_volume_create(fx.ctx, fx.sky, &good, &id) == AGES_OK);
    CHECK(api->fog_volume_create(fx.ctx, fx.sky, &good, &id) == AGES_ERR_STATE);
    CHECK(f.build(fx, test::frame_input(fx.host, {-20, 0, 0}, {1, 0, 0}, 2)) == AGES_OK);
    CHECK(f.out.fog_volume_count == fx.quality().local_fog_tile_max_instance_count);
}

void build_frame_arguments()
{
    test::Fixture fx;
    const ages_sky_api* api = fx.api;
    const ages_sky_frame_input good = test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0});
    auto out = block<ages_sky_frame_output>(AGES_SKY_FRAME_OUTPUT_VERSION);
    ages_sky_gpu_constants constants;
    CHECK(api->build_frame(nullptr, fx.sky, fx.view, &good, &out, &constants, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(api->build_frame(fx.ctx, fx.sky, fx.view, nullptr, &out, &constants, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(api->build_frame(fx.ctx, fx.sky, fx.view, &good, nullptr, &constants, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(api->build_frame(fx.ctx, fx.sky, fx.view, &good, &out, nullptr, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(api->build_frame(fx.ctx, ages_sky{}, fx.view, &good, &out, &constants, nullptr) == AGES_ERR_INVALID_HANDLE);
    CHECK(api->build_frame(fx.ctx, fx.sky, ages_sky_view{}, &good, &out, &constants, nullptr) ==
          AGES_ERR_INVALID_HANDLE);
    out.size = 8;
    CHECK(api->build_frame(fx.ctx, fx.sky, fx.view, &good, &out, &constants, nullptr) == AGES_ERR_INVALID_ARG);
    out.size = sizeof(out);
    out.version = 5;
    CHECK(api->build_frame(fx.ctx, fx.sky, fx.view, &good, &out, &constants, nullptr) == AGES_ERR_VERSION);
    out.version = AGES_SKY_FRAME_OUTPUT_VERSION;
    ages_sky_gpu_fog_volume record;
    ages_view view = {nullptr, 1, sizeof(record), 0};
    CHECK(api->build_frame(fx.ctx, fx.sky, fx.view, &good, &out, &constants, &view) == AGES_ERR_INVALID_ARG);
    view = {&record, 1, 8, 0};
    CHECK(api->build_frame(fx.ctx, fx.sky, fx.view, &good, &out, &constants, &view) == AGES_ERR_INVALID_ARG);

    const test::Bytes before = test::save_state(fx.desc, fx.ctx);
    auto refused = [&](void (*damage)(ages_sky_frame_input&), ages_result expect) {
        ages_sky_frame_input in = good;
        damage(in);
        CHECK(api->build_frame(fx.ctx, fx.sky, fx.view, &in, &out, &constants, nullptr) == expect);
    };
#define REFUSED(statement) refused([](ages_sky_frame_input& in) { statement; }, AGES_ERR_INVALID_ARG)
    refused([](ages_sky_frame_input& in) { in.version = 2; }, AGES_ERR_VERSION);
    REFUSED(in.size = 8);
    REFUSED(in.camera_position[0] = NAN);
    REFUSED(in.camera_position[1] = INFINITY);
    REFUSED(in.camera_position[2] = 1e300);
    REFUSED(in.camera_forward.x = NAN);                        // AGES-AXIS-OK: any component
    REFUSED(in.camera_forward = (ages_vec3{0.0f, 0.0f, 0.0f}));
    REFUSED(in.camera_relative_to_clip[5] = NAN);
    REFUSED(memset(in.camera_relative_to_clip, 0, sizeof(in.camera_relative_to_clip)));
    REFUSED(in.jitter_pixels.y = INFINITY);                    // AGES-AXIS-OK: any component
    REFUSED(in.near_plane = 0.0f);
    REFUSED(in.near_plane = NAN);
    REFUSED(in.viewport_width = 0);
    REFUSED(in.viewport_height = 20000);
    REFUSED(in.buffer_width = 100);
    REFUSED(in.buffer_height = 20000);
    REFUSED(in.delta_time = -1.0f);
    REFUSED(in.delta_time = INFINITY);
    REFUSED(in.pre_exposure = 0.0f);
    REFUSED(in.pre_exposure = NAN);
#undef REFUSED
    // A refused frame changes nothing.
    CHECK(test::save_state(fx.desc, fx.ctx) == before);
    CHECK(api->build_frame(fx.ctx, fx.sky, fx.view, &good, &out, &constants, nullptr) == AGES_OK);
}

void state_arguments()
{
    test::Fixture fx;
    ages_writer w = {nullptr, nullptr};
    CHECK(fx.desc->state_save(nullptr, &w) == AGES_ERR_INVALID_ARG);
    CHECK(fx.desc->state_save(fx.ctx, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(fx.desc->state_save(fx.ctx, &w) == AGES_ERR_INVALID_ARG);
    CHECK(fx.desc->state_load(nullptr, "x", 1) == AGES_ERR_INVALID_ARG);
    CHECK(fx.desc->state_load(fx.ctx, nullptr, 1) == AGES_ERR_INVALID_ARG);
    CHECK(fx.api->sky_destroy(fx.ctx, fx.sky) == AGES_OK);
    const char junk[64] = "not a state blob";
    CHECK(fx.desc->state_load(fx.ctx, junk, sizeof(junk)) != AGES_OK);
    CHECK(fx.desc->state_load(fx.ctx, junk, 0) != AGES_OK);
}

} // namespace

int main()
{
    test::section("validation entry and defaults", entry_and_defaults);
    test::section("validation parameter blocks", parameter_blocks);
    test::section("validation handles and limits", handles_and_limits);
    test::section("validation fog volumes", fog_volumes);
    test::section("validation build_frame", build_frame_arguments);
    test::section("validation state", state_arguments);
    CHECK(test::g_live == 0);
    return test::done();
}
