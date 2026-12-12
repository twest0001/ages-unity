// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The C ABI of ages_motion: assets, instances, errors, state round trip.
#include <stdio.h>
#include <string.h>

#include "tests/motion_test.hpp"

using namespace motiontest;

namespace {

constexpr uint32_t kBones = 20;
constexpr uint32_t kCharacters = 6;
constexpr ages_asset_id kSkeleton = 7;

struct Crowd {
    ages_inertializer ids[kCharacters] = {};
    uint32_t offsets[kCharacters] = {};
    uint32_t curve_offsets[kCharacters] = {};
    ages_transform poses[kCharacters * kBones] = {};
    float curves[kCharacters * 2] = {};
    uint32_t blending[kCharacters] = {};

    void create(Library& lib)
    {
        const uint32_t names[2] = {ages_name_id("a"), ages_name_id("b")};
        float scale[kBones];
        for (uint32_t i = 0; i < kBones; ++i) scale[i] = 1.0f + float(i % 3) * 0.5f;
        const int32_t filtered[1] = {5};
        for (uint32_t c = 0; c < kCharacters; ++c) {
            ages_inertializer_desc d = {};
            d.size = sizeof d;
            d.version = AGES_INERTIALIZER_DESC_VERSION;
            d.skeleton = kSkeleton;
            const ages_inertializer_settings settings = inertial_settings(int32_t(c % 2));
            d.settings = &settings;
            d.bone_duration_scale = scale;
            d.filtered_bones = filtered;
            d.filtered_bone_count = 1;
            d.curve_count = 2;
            d.curve_name_ids = names;
            CHECK(lib.api->inertializer_create(lib.ctx, &d, &ids[c]) == AGES_OK);
            offsets[c] = c * kBones;
            curve_offsets[c] = c * 2;
        }
    }

    void frame(Library& lib, uint32_t f)
    {
        // a different "clip" every 13 frames, per character, with a request
        for (uint32_t c = 0; c < kCharacters; ++c) {
            const uint32_t clip = (f + c * 5) / 13;
            if ((f + c * 5) % 13 == 0) {
                ages_inertialize_request q = {};
                q.inst = ids[c];
                q.duration = c == 2 ? -1.0f : 0.2f;
                q.space = int32_t(c % 3);
                q.ease = -1;
                CHECK(lib.api->inertialize_request(lib.ctx, &q, 1) == AGES_OK);
            }
            for (uint32_t i = 0; i < kBones; ++i) {
                ages_transform& t = poses[c * kBones + i];
                const float a = float(f) * 0.05f + float(clip) * 1.7f + float(i) * 0.3f;
                t = {};
                t.rot = ages::dmath::quat_axis_angle(ages_vec3{0.6f, 0.8f, 0.0f}, ages::dmath::sin(a));
                t.pos = ages_vec3{0.1f * ages::dmath::sin(a), 0.1f, 0.05f * ages::dmath::cos(a)};
                t.scale = ages_vec3{1.0f, 1.0f, 1.0f};
            }
            curves[c * 2] = ages::dmath::sin(float(clip));
            curves[c * 2 + 1] = float(f) * 0.01f;
        }
        ages_inertialize_frame in = {};
        in.size = sizeof in;
        in.version = AGES_INERTIALIZE_FRAME_VERSION;
        in.dt = 1.0f / 60.0f;
        in.instances = ids;
        in.instance_count = kCharacters;
        in.poses = poses;
        in.pose_offsets = offsets;
        in.curves = curves;
        in.curve_offsets = curve_offsets;
        in.blending = blending;
        lib.api->inertialize_range(lib.ctx, &in, 0, kCharacters / 2, 0);
        lib.api->inertialize_range(lib.ctx, &in, kCharacters / 2, kCharacters, 0);
    }
};

void test_errors()
{
    Library lib;
    ages_inertializer_desc d = {};
    d.size = sizeof d;
    d.version = AGES_INERTIALIZER_DESC_VERSION;
    d.skeleton = 99;
    ages_inertializer inst = {};
    CHECK(lib.api->inertializer_create(lib.ctx, &d, &inst) == AGES_ERR_NOT_FOUND);
    register_skeleton(lib, kSkeleton, kBones);
    d.skeleton = kSkeleton;
    ages_inertializer_settings settings = inertial_settings(7);
    d.settings = &settings;
    CHECK(lib.api->inertializer_create(lib.ctx, &d, &inst) == AGES_ERR_INVALID_ARG);
    settings.method = 0;
    CHECK(lib.api->inertializer_create(lib.ctx, &d, &inst) == AGES_OK);
    CHECK(lib.api->asset_unregister(lib.ctx, kSkeleton) == AGES_ERR_STATE);  // in use
    ages_inertialize_request q = {};
    q.inst.id = inst.id + 1;
    CHECK(lib.api->inertialize_request(lib.ctx, &q, 1) == AGES_ERR_INVALID_HANDLE);
    lib.api->inertialize_range(lib.ctx, nullptr, 0, 1, 0);
    CHECK(lib.api->inertializer_destroy(lib.ctx, inst) == AGES_OK);
    CHECK(lib.api->inertializer_destroy(lib.ctx, inst) == AGES_ERR_INVALID_HANDLE);
    CHECK(lib.api->asset_unregister(lib.ctx, kSkeleton) == AGES_OK);
}

// settings_default fills the 5.9 defaults; a shorter struct gets its prefix; a
// null settings pointer means the defaults and a wrong version is refused.
void test_settings()
{
    Library lib;
    ages_inertializer_settings in = {};
    in.size = sizeof in;
    CHECK(lib.api->settings_default(lib.ctx, AGES_MOTION_SETTINGS_INERTIALIZER, &in) == AGES_OK);
    CHECK(in.size == sizeof in && in.version == AGES_INERTIALIZER_SETTINGS_VERSION);
    CHECK(in.default_duration == 0.25f && in.method == AGES_INERTIAL_METHOD_INERTIALIZE);
    CHECK(in.max_scale_velocity == 4.0f && in.blend_time_multiplier == 1.0f);

    ages_mm_character_settings mm;
    memset(&mm, 0xab, sizeof mm);
    mm.size = 12;  // an older caller: size, version and blend_time only
    CHECK(lib.api->settings_default(lib.ctx, AGES_MOTION_SETTINGS_MM_CHARACTER, &mm) == AGES_OK);
    CHECK(mm.size == 12 && mm.version == AGES_MM_CHARACTER_SETTINGS_VERSION && mm.blend_time == 0.2f);
    uint32_t untouched;
    memcpy(&untouched, &mm.max_active_blends, sizeof untouched);
    CHECK(untouched == 0xababababu);

    ages_orientation_warp_settings o = {};
    o.size = sizeof o;
    CHECK(lib.api->settings_default(lib.ctx, AGES_MOTION_SETTINGS_ORIENTATION_WARP, &o) == AGES_OK);
    CHECK(o.rotation_interp_speed == 10.0f && o.flags == AGES_ORIENT_COUNTER_COMPENSATE_BY_ROOT_MOTION);
    ages_stride_warp_settings st = {};
    st.size = sizeof st;
    CHECK(lib.api->settings_default(lib.ctx, AGES_MOTION_SETTINGS_STRIDE_WARP, &st) == AGES_OK);
    CHECK(st.stride_scale_max == 10.0f);
    ages_mm_schema_desc schema = {};
    schema.size = sizeof schema;
    CHECK(lib.api->settings_default(lib.ctx, AGES_MOTION_SETTINGS_MM_SCHEMA, &schema) == AGES_OK);
    CHECK(schema.sample_rate == 30.0f && !schema.channels && schema.mirror_axis == AGES_AXIS_RIGHT);
    ages_mm_database_desc db = {};
    db.size = sizeof db;
    CHECK(lib.api->settings_default(lib.ctx, AGES_MOTION_SETTINGS_MM_DATABASE, &db) == AGES_OK);
    CHECK(db.search_mode == AGES_MM_SEARCH_PCA_KDTREE && db.kdtree_query_neighbors == 200 && !db.entries);
    CHECK(lib.api->settings_default(lib.ctx, 99, &db) == AGES_ERR_INVALID_ARG);
    uint32_t tiny = 4;
    CHECK(lib.api->settings_default(lib.ctx, AGES_MOTION_SETTINGS_STRIDE_WARP, &tiny) == AGES_ERR_INVALID_ARG);

    register_skeleton(lib, kSkeleton, kBones);
    ages_inertializer_desc d = {};
    d.size = sizeof d;
    d.version = AGES_INERTIALIZER_DESC_VERSION;
    d.skeleton = kSkeleton;
    ages_inertializer inst = {};
    CHECK(lib.api->inertializer_create(lib.ctx, &d, &inst) == AGES_OK);  // null settings
    CHECK(lib.api->inertializer_destroy(lib.ctx, inst) == AGES_OK);
    in.version = 99;
    d.settings = &in;
    CHECK(lib.api->inertializer_create(lib.ctx, &d, &inst) == AGES_ERR_VERSION);
    CHECK(lib.api->asset_unregister(lib.ctx, kSkeleton) == AGES_OK);
}

void test_state()
{
    static Crowd a, b;
    Library one, two;
    register_skeleton(one, kSkeleton, kBones);
    register_skeleton(two, kSkeleton, kBones);
    a.create(one);
    for (uint32_t f = 0; f < 31; ++f) a.frame(one, f);

    const ages::Host host(&one.host.api);
    {
        Bytes saved(host), again(host);
        const ages_writer w1 = saved.writer(), w2 = again.writer();
        CHECK(one.desc->state_save(one.ctx, &w1) == AGES_OK);
        CHECK(two.desc->state_load(two.ctx, saved.data.data(), saved.data.size()) == AGES_OK);
        CHECK(two.desc->state_save(two.ctx, &w2) == AGES_OK);
        CHECK(saved.data.size() == again.data.size());
        CHECK(memcmp(saved.data.data(), again.data.data(), saved.data.size()) == 0);

        // the loaded library continues bit for bit
        memcpy(b.ids, a.ids, sizeof b.ids);
        memcpy(b.offsets, a.offsets, sizeof b.offsets);
        memcpy(b.curve_offsets, a.curve_offsets, sizeof b.curve_offsets);
        for (uint32_t f = 31; f < 80; ++f) {
            a.frame(one, f);
            b.frame(two, f);
            CHECK(memcmp(a.poses, b.poses, sizeof a.poses) == 0);
            CHECK(memcmp(a.curves, b.curves, sizeof a.curves) == 0);
            CHECK(memcmp(a.blending, b.blending, sizeof a.blending) == 0);
        }

        // damaged blobs are refused and leave the context empty
        for (uint32_t cut = 0; cut < saved.data.size(); cut += 97)
            CHECK(two.desc->state_load(two.ctx, saved.data.data(), cut) < 0);
        for (uint32_t at = 0; at < saved.data.size(); at += 131) {
            saved.data[at] ^= 0x40;
            two.desc->state_load(two.ctx, saved.data.data(), saved.data.size());
            saved.data[at] ^= 0x40;
        }
        CHECK(two.desc->state_load(two.ctx, saved.data.data(), saved.data.size()) == AGES_OK);
    }
}

}  // namespace

int main()
{
    test_errors();
    test_settings();
    test_state();
    puts("motion api: ok");
    return 0;
}
