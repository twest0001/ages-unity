// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A procedural biped and looping locomotion clips, a schema over them and the
// calls that cook them. Data is written as (right, up, forward) metres and
// mapped into whatever host space the library under test uses.
#ifndef AGES_MOTION_MM_CONTENT_HPP
#define AGES_MOTION_MM_CONTENT_HPP

#include "ages/animcore/clip.hpp"
#include "ages/core/rng.hpp"
#include "tests/motion_test.hpp"

namespace motiontest {

namespace dmath = ages::dmath;

constexpr uint32_t kBones = 10;
constexpr int32_t kRoot = 0, kPelvis = 1, kThighL = 2, kCalfL = 3, kFootL = 4, kThighR = 5, kCalfR = 6,
                  kFootR = 7, kSpine = 8, kHead = 9;
constexpr float kRate = 30.0f;
constexpr float kTau = 6.28318530717959f;

constexpr ages_asset_id kSkeletonId = 1;
constexpr ages_asset_id kSchemaId = 2;
constexpr ages_asset_id kClipBase = 100;
constexpr ages_asset_id kDatabaseBase = 1000;

struct Gait {
    float right, forward;  // m/s
    float turn;            // rad/s, positive turns right
    float period;          // s per stride cycle
    float swing;           // thigh swing, radians
};

// idle, walk F/B/L/R, run F, turning walks and runs, turns in place.
inline const Gait kGaits[12] = {
    {0.0f, 0.0f, 0.0f, 2.0f, 0.02f}, {0.0f, 1.5f, 0.0f, 1.0f, 0.45f},  {0.0f, -1.2f, 0.0f, 1.0f, 0.35f},
    {-1.2f, 0.0f, 0.0f, 1.0f, 0.3f}, {1.2f, 0.0f, 0.0f, 1.0f, 0.3f},   {0.0f, 4.0f, 0.0f, 2.0f / 3.0f, 0.8f},
    {0.0f, 1.5f, -1.5f, 1.0f, 0.4f}, {0.0f, 1.5f, 1.5f, 1.0f, 0.4f},   {0.0f, 4.0f, -1.5f, 2.0f / 3.0f, 0.7f},
    {0.0f, 4.0f, 1.5f, 2.0f / 3.0f, 0.7f}, {0.0f, 0.0f, -2.0f, 1.0f, 0.2f}, {0.0f, 0.0f, 2.0f, 1.0f, 0.2f},
};

inline ages_quat axis_angle(float x, float y, float z, float radians)
{
    return dmath::quat_axis_angle(ages_vec3{x, y, z}, radians);
}

// Rest pose offsets, (right, up, forward) metres.
inline ages_vec3 rest_offset(int32_t bone)
{
    static const ages_vec3 offsets[kBones] = {{0, 0, 0},      {0, 1.0f, 0},    {-0.1f, 0, 0}, {0, -0.45f, 0},
                                              {0, -0.45f, 0}, {0.1f, 0, 0},    {0, -0.45f, 0}, {0, -0.45f, 0},
                                              {0, 0.3f, 0},   {0, 0.4f, 0}};
    return offsets[bone];
}
inline const int32_t kParents[kBones] = {-1, 0, 1, 2, 3, 1, 5, 6, 1, 8};
inline const int32_t kMirrorBones[kBones] = {-1, -1, 5, 6, 7, 2, 3, 4, -1, -1};

// One frame of a gait in data space. `cycle` is the stride phase in [0, 1).
inline void gait_pose(const Gait& g, float time, float cycle, ages_transform* out)
{
    const float speed = dmath::sqrt(g.right * g.right + g.forward * g.forward);
    const float fr = speed > 0.0f ? g.right / speed : 0.0f;
    const float ff = speed > 0.0f ? g.forward / speed : 1.0f;
    for (uint32_t b = 0; b < kBones; ++b) {
        out[b] = ages_transform{};
        out[b].rot = dmath::quat_identity();
        out[b].pos = rest_offset(int32_t(b));
        out[b].scale = ages_vec3{1.0f, 1.0f, 1.0f};
    }
    // Both legs swing along the direction of travel, half a cycle apart.
    for (int side = 0; side < 2; ++side) {
        const float p = (cycle + (side ? 0.5f : 0.0f)) * kTau;
        const float swing = g.swing * dmath::sin(p);
        const int32_t thigh = side ? kThighR : kThighL, calf = side ? kCalfR : kCalfL;
        out[thigh].rot = dmath::quat_mul(axis_angle(1, 0, 0, -swing * ff), axis_angle(0, 0, 1, swing * fr));
        const float knee = g.swing * (0.6f + 0.6f * dmath::cos(p));
        out[calf].rot = axis_angle(1, 0, 0, knee);
    }
    out[kPelvis].pos.y += 0.03f * g.swing * dmath::cos(2.0f * cycle * kTau);

    // Root: constant velocity in a frame turning at a constant rate.
    const float angle = g.turn * time;
    float s, c;
    dmath::sincos(angle, &s, &c);
    ages_vec3 at = {g.right * time, 0.0f, g.forward * time};
    if (g.turn != 0.0f) {
        at.x = (g.right * s + g.forward * (1.0f - c)) / g.turn;
        at.z = (-g.right * (1.0f - c) + g.forward * s) / g.turn;
    }
    out[kRoot].pos = at;
    out[kRoot].rot = axis_angle(0, 1, 0, angle);
}

struct ClipSpec {
    Gait gait;
    uint32_t cycles = 2;
    uint32_t flags = AGES_CLIP_LOOPING;
    const ages_clip_event* events = nullptr;  // added to the contact events
    uint32_t event_count = 0;
};

inline void encode_rig(Library& lib, const Basis& basis, Bytes& blob)
{
    ages_transform ref[kBones];
    for (uint32_t b = 0; b < kBones; ++b) {
        ages_transform rest = {};
        rest.rot = dmath::quat_identity();
        rest.pos = rest_offset(int32_t(b));
        rest.scale = ages_vec3{1.0f, 1.0f, 1.0f};
        ref[b] = basis.transform(rest);
    }
    const char* names[kBones] = {"root",    "pelvis", "thigh_l", "calf_l", "foot_l",
                                 "thigh_r", "calf_r", "foot_r",  "spine",  "head"};
    ages_skeleton_desc d = {};
    d.size = sizeof d;
    d.version = AGES_SKELETON_DESC_VERSION;
    d.bone_count = kBones;
    d.parents = kParents;
    d.names = names;
    d.ref_local = ref;
    const ages_writer w = blob.writer();
    CHECK(ages::anim::skeleton_encode(ages::Host(&lib.host.api), d, &w) == AGES_OK);
}

inline void register_rig(Library& lib, const Basis& basis)
{
    Bytes blob{ages::Host(&lib.host.api)};
    encode_rig(lib, basis, blob);
    CHECK(lib.api->asset_register(lib.ctx, kSkeletonId, blob.data.data(), blob.data.size(),
                                  AGES_ASSET_REG_COPY) == AGES_OK);
}

inline void register_clip(Library& lib, const Basis& basis, ages_asset_id id, const ClipSpec& spec)
{
    const ages::Host host(&lib.host.api);
    const Gait& g = spec.gait;
    const uint32_t per_cycle = uint32_t(g.period * kRate + 0.5f);
    const uint32_t frames = per_cycle * spec.cycles + 1;
    const float duration = float(frames - 1) / kRate;
    ages::Array<ages_transform> data(host);
    CHECK(data.resize(frames * kBones));
    for (uint32_t f = 0; f < frames; ++f) {
        ages_transform pose[kBones];
        gait_pose(g, float(f) / kRate, float(f % per_cycle) / float(per_cycle), pose);
        for (uint32_t b = 0; b < kBones; ++b) data[f * kBones + b] = basis.transform(pose[b]);
    }
    ages::Array<ages_clip_event> events(host);
    for (uint32_t c = 0; c < spec.cycles; ++c) {
        for (int side = 0; side < 2; ++side) {
            ages_clip_event e = {};
            e.start_time = (float(c) + 0.5f * float(side)) * float(per_cycle) / kRate;
            e.end_time = e.start_time + 0.3f * float(per_cycle) / kRate;
            if (e.end_time > duration) e.end_time = duration;
            e.kind = AGES_CLIP_EVENT_CONTACT;
            e.params[0] = float(side ? kFootR : kFootL);
            CHECK(events.push(e));
        }
    }
    for (uint32_t i = 0; i < spec.event_count; ++i) CHECK(events.push(spec.events[i]));

    ages_clip_desc d = {};
    d.size = sizeof d;
    d.version = AGES_CLIP_DESC_VERSION;
    d.frame_count = frames;
    d.track_count = kBones;
    d.sample_rate = kRate;
    d.flags = spec.flags;
    d.frames = data.data();
    d.events = events.data();
    d.event_count = events.size();
    d.root_motion_bone = kRoot;
    d.root_motion_mode = AGES_ROOT_MOTION_EXTRACT;
    d.compression = AGES_CLIP_COMPRESS_RAW;

    // The cooker needs the skeleton view; encode the same rig again.
    ages::anim::SkeletonView skeleton;
    Bytes rig(host);
    encode_rig(lib, basis, rig);
    CHECK(ages::anim::skeleton_open(rig.data.data(), rig.data.size(), &skeleton) == AGES_OK);
    Bytes blob(host);
    const ages_writer w = blob.writer();
    CHECK(ages::anim::clip_encode(host, skeleton, d, &w) == AGES_OK);
    CHECK(lib.api->asset_register(lib.ctx, id, blob.data.data(), blob.data.size(), AGES_ASSET_REG_COPY) ==
          AGES_OK);
}

// Trajectory at -0.33/0.33/0.67/1 s (position, direction, facing on the ground
// plane) and the feet and pelvis.
inline void register_schema(Library& lib, ages_asset_id id = kSchemaId)
{
    ages_mm_traj_sample samples[4] = {};
    const float offsets[4] = {-10.0f / 30.0f, 10.0f / 30.0f, 20.0f / 30.0f, 1.0f};
    for (int i = 0; i < 4; ++i)
        samples[i] = ages_mm_traj_sample{offsets[i],
                                         AGES_MM_TRAJ_POSITION_HORIZONTAL | AGES_MM_TRAJ_VELOCITY_DIR_HORIZONTAL |
                                             AGES_MM_TRAJ_FACING_HORIZONTAL,
                                         1.0f, 0};
    const ages_mm_bone bones[3] = {{kFootL, AGES_MM_BONE_POSITION | AGES_MM_BONE_VELOCITY, 1.0f, 0},
                                   {kFootR, AGES_MM_BONE_POSITION | AGES_MM_BONE_VELOCITY, 1.0f, 0},
                                   {kPelvis, AGES_MM_BONE_VELOCITY, 0.5f, 0}};
    ages_mm_channel_desc channels[2] = {};
    for (auto& c : channels) {
        c.parent = -1;
        c.bone = AGES_ANIM_NO_BONE;
        c.origin_bone = AGES_ANIM_NO_BONE;
    }
    channels[0].kind = AGES_MM_CH_TRAJECTORY;
    channels[0].weight = 2.0f;
    channels[0].input_query_pose = AGES_MM_QUERY_CHARACTER_POSE;
    channels[0].samples = samples;
    channels[0].count = 4;
    channels[1].kind = AGES_MM_CH_POSE;
    channels[1].weight = 1.0f;
    channels[1].input_query_pose = AGES_MM_QUERY_CONTINUING_POSE;
    channels[1].bones = bones;
    channels[1].count = 3;

    ages_mm_schema_desc d = {};
    d.size = sizeof d;
    d.version = AGES_MM_SCHEMA_DESC_VERSION;
    d.sample_rate = kRate;
    d.preprocessor = AGES_MM_PREPROCESS_NORMALIZE;
    d.channels = channels;
    d.channel_count = 2;
    d.mirror_axis = AGES_AXIS_RIGHT;
    d.mirror_bones = kMirrorBones;
    Bytes blob{ages::Host(&lib.host.api)};
    const ages_writer w = blob.writer();
    CHECK(lib.api->schema_cook(lib.ctx, kSkeletonId, &d, &w) == AGES_OK);
    CHECK(lib.api->asset_register(lib.ctx, id, blob.data.data(), blob.data.size(), AGES_ASSET_REG_COPY) ==
          AGES_OK);
}

inline ages_mm_database_desc database_desc(const ages_mm_db_entry* entries, uint32_t count, int32_t mode)
{
    ages_mm_database_desc d = {};
    d.size = sizeof d;
    d.version = AGES_MM_DATABASE_DESC_VERSION;
    d.schema = kSchemaId;
    d.entries = entries;
    d.entry_count = count;
    d.search_mode = mode;
    d.pca_components = 4;
    d.kdtree_leaf_size = 16;
    d.kdtree_query_neighbors = 200;
    d.continuing_pose_cost_bias = -0.01f;
    d.looping_cost_bias = -0.005f;
    return d;
}

inline ages_mm_db_entry entry(ages_asset_id clip, int32_t mirror = AGES_MM_MIRROR_ORIGINAL)
{
    ages_mm_db_entry e = {};
    e.clip = clip;
    e.mirror = mirror;
    return e;
}

// The 12 gaits as clips kClipBase.. and one entry each.
inline void register_gaits(Library& lib, const Basis& basis, ages_mm_db_entry (&entries)[12])
{
    for (uint32_t i = 0; i < 12; ++i) {
        ClipSpec spec;
        spec.gait = kGaits[i];
        spec.cycles = i == 0 ? 1 : 2;
        register_clip(lib, basis, kClipBase + i, spec);
        entries[i] = entry(kClipBase + i);
    }
}

// A database of about 20k poses with random gaits.
inline uint32_t register_variants(Library& lib, const Basis& basis, ages_mm_db_entry* entries, uint32_t count)
{
    ages::Rng rng(11);
    for (uint32_t i = 0; i < count; ++i) {
        ClipSpec spec;
        spec.gait = kGaits[1 + i % 11];
        spec.gait.right += (rng.next_float() - 0.5f) * 2.0f;
        spec.gait.forward += (rng.next_float() - 0.5f) * 2.0f;
        spec.gait.turn += (rng.next_float() - 0.5f) * 2.0f;
        spec.gait.period = 0.6f + rng.next_float() * 0.6f;
        spec.gait.swing *= 0.6f + rng.next_float() * 0.8f;
        spec.cycles = uint32_t(10.0f / spec.gait.period);
        register_clip(lib, basis, kClipBase + 20 + i, spec);
        entries[i] = entry(kClipBase + 20 + i);
    }
    return count;
}

}  // namespace motiontest

#endif
