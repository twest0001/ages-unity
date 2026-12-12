// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Motion-matching characters on scripted trajectories, through the C ABI.
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <time.h>

#include "tests/mm_content.hpp"

using namespace motiontest;

namespace {

constexpr float kDt = 1.0f / 30.0f;
constexpr int kSegmentFrames = 90;  // 3 s

// Desired velocity (right, forward) in the facing frame and turn rate, each
// matching one gait of the procedural set.
struct Segment {
    float right, forward, turn;
    uint32_t gait;
};
const Segment kScript[7] = {
    {0.0f, 0.0f, 0.0f, 0},  {0.0f, 1.5f, 0.0f, 1},   {0.0f, 4.0f, 0.0f, 5}, {0.0f, 4.0f, 1.5f, 9},
    {-1.2f, 0.0f, 0.0f, 3}, {0.0f, -1.2f, 0.0f, 2},  {0.0f, 0.0f, 0.0f, 0},
};
constexpr int kFrames = 7 * kSegmentFrames;

// The script's path in data space, tabulated; velocity changes are instant.
struct Path {
    static constexpr int kSteps = 4;  // per frame
    static constexpr int kCount = (kFrames + 60) * kSteps;
    float x[kCount], z[kCount], yaw[kCount];

    Path()
    {
        float px = 0.0f, pz = 0.0f, a = 0.0f;
        const float h = kDt / kSteps;
        for (int i = 0; i < kCount; ++i) {
            x[i] = px, z[i] = pz, yaw[i] = a;
            int s = i / (kSteps * kSegmentFrames);
            if (s > 6) s = 6;
            const Segment& seg = kScript[s];
            const float mid = a + 0.5f * seg.turn * h;
            const float sn = sinf(mid), cs = cosf(mid);
            px += (seg.right * cs + seg.forward * sn) * h;
            pz += (-seg.right * sn + seg.forward * cs) * h;
            a += seg.turn * h;
        }
    }
    // Position and yaw at a time; before the start the character stands still.
    void at(float t, ages_vec3* p, float* a) const
    {
        float f = t / kDt * kSteps;
        if (f < 0.0f) f = 0.0f;
        if (f > float(kCount - 2)) f = float(kCount - 2);
        const int i = int(f);
        const float w = f - float(i);
        *p = ages_vec3{x[i] + (x[i + 1] - x[i]) * w, 0.0f, z[i] + (z[i + 1] - z[i]) * w};
        *a = yaw[i] + (yaw[i + 1] - yaw[i]) * w;
    }
};
const Path& path()
{
    static Path p;
    return p;
}

struct Drive {
    ages_trajectory_sample samples[5];
    ages_mm_input input;

    void set(const Basis& basis, int frame, uint32_t flags = 0)
    {
        const float now = float(frame) * kDt;
        const float offsets[4] = {-1.0f / 3.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f};
        for (int i = 0; i < 4; ++i) {
            ages_vec3 p;
            float a;
            path().at(now + offsets[i], &p, &a);
            samples[i] = ages_trajectory_sample{};
            samples[i].position = basis.point(p);
            samples[i].time = offsets[i];
            samples[i].facing = basis.rot(axis_angle(0, 1, 0, a));
        }
        ages_vec3 p;
        float a;
        path().at(now, &p, &a);
        input = ages_mm_input{};
        ages_transform world = {};
        world.rot = axis_angle(0, 1, 0, a);
        world.pos = p;
        world.scale = ages_vec3{1, 1, 1};
        input.world_from_model = basis.transform(world);
        input.trajectory = samples;
        input.trajectory_count = 4;
        input.flags = flags;
        input.play_rate_multiplier = 1.0f;
    }
};

struct Output {
    ages_transform pose[kBones];
    ages_transform root;
    ages_mm_result result;
    ages_anim_event events[4];
    uint32_t event_count;
};

// A library with the rig, the 12 gaits and one database of them.
struct World {
    Library lib;
    Basis basis;
    Bytes database;

    explicit World(int32_t mode = AGES_MM_SEARCH_PCA_KDTREE, const SpaceDef& space = kSpaces[1])
        : lib(space), basis{space}, database{ages::Host(&lib.host.api)}
    {
        register_rig(lib, basis);
        register_schema(lib);
        ages_mm_db_entry entries[12];
        register_gaits(lib, basis, entries);
        cook(kDatabaseBase, entries, 12, mode);
    }
    void cook(ages_asset_id id, const ages_mm_db_entry* entries, uint32_t count, int32_t mode)
    {
        const ages_mm_database_desc desc = database_desc(entries, count, mode);
        database.data.clear();
        const ages_writer w = database.writer();
        CHECK(lib.api->database_cook(lib.ctx, &desc, &w) == AGES_OK);
        CHECK(lib.api->asset_register(lib.ctx, id, database.data.data(), database.data.size(),
                                      AGES_ASSET_REG_COPY) == AGES_OK);
    }
};

// A character desc with its own settings; a copy points at its own copy.
struct CharDesc : ages_mm_character_desc {
    ages_mm_character_settings s;
    CharDesc() : ages_mm_character_desc{}, s{} { settings = &s; }
    CharDesc(const CharDesc& o) : ages_mm_character_desc(o), s(o.s) { settings = &s; }
    CharDesc& operator=(const CharDesc& o)
    {
        ages_mm_character_desc::operator=(o);
        s = o.s;
        settings = &s;
        return *this;
    }
};

CharDesc character_desc(const ages_asset_id* databases, uint32_t count)
{
    CharDesc d;
    d.size = sizeof(ages_mm_character_desc);
    d.version = AGES_MM_CHARACTER_DESC_VERSION;
    d.skeleton = kSkeletonId;
    d.databases = databases;
    d.database_count = count;
    d.s.size = sizeof d.s;
    d.s.version = AGES_MM_CHARACTER_SETTINGS_VERSION;
    d.s.blend_time = 0.2f;
    d.s.max_active_blends = 4;
    d.s.pose_reselect_history = 0.3f;
    d.s.play_rate_min = 1.0f;
    d.s.play_rate_max = 1.0f;
    d.user_data = 77;
    return d;
}

ages_mm_character create(World& w, const ages_mm_character_desc& d)
{
    ages_mm_character c = {};
    CHECK(w.lib.api->mm_create(w.lib.ctx, &d, &c) == AGES_OK);
    CHECK(c.id != AGES_NULL_ID);
    return c;
}

void step(World& w, ages_mm_character c, const ages_mm_input& input, Output* out)
{
    const uint32_t offset = 0;
    ages_mm_frame f = {};
    f.size = sizeof f;
    f.version = AGES_MM_FRAME_VERSION;
    f.dt = kDt;
    f.instances = &c;
    f.instance_count = 1;
    f.inputs = &input;
    f.poses = out->pose;
    f.pose_offsets = &offset;
    f.root_motion = &out->root;
    f.results = &out->result;
    f.events = out->events;
    f.event_counts = &out->event_count;
    f.max_events = 4;
    w.lib.api->mm_update_range(w.lib.ctx, &f, 0, 1, 0);
}

bool finite(const ages_transform& t)
{
    const float v[10] = {t.rot.x, t.rot.y, t.rot.z, t.rot.w, t.pos.x, t.pos.y, t.pos.z,
                         t.scale.x, t.scale.y, t.scale.z};
    for (float f : v)
        if (!std::isfinite(f)) return false;
    return true;
}

// Largest rotation of any bone between two frames, radians.
float joint_change(const Output& a, const Output& b)
{
    float worst = 0.0f;
    for (uint32_t i = 0; i < kBones; ++i) {
        const ages_quat p = a.pose[i].rot, q = b.pose[i].rot;
        float d = fabsf(p.x * q.x + p.y * q.y + p.z * q.z + p.w * q.w);
        if (d > 1.0f) d = 1.0f;
        worst = fmaxf(worst, 2.0f * acosf(d));
    }
    return worst;
}

struct Run {
    Output frames[kFrames];
};

void run_script(World& w, ages_mm_character c, Run* run, int first = 0, int last = kFrames)
{
    static Drive drive;
    for (int i = first; i < last; ++i) {
        drive.set(w.basis, i);
        memset(&run->frames[i], 0, sizeof(Output));
        step(w, c, drive.input, &run->frames[i]);
    }
}

void test_script()
{
    static Run first, second;
    World a, b;
    const ages_asset_id db = kDatabaseBase;
    const ages_mm_character ca = create(a, character_desc(&db, 1));
    const ages_mm_character cb = create(b, character_desc(&db, 1));
    run_script(a, ca, &first);
    run_script(b, cb, &second);
    CHECK(memcmp(&first, &second, sizeof(Run)) == 0);

    int switches = 0, searches = 0, events = 0;
    for (int i = 0; i < kFrames; ++i) {
        const Output& o = first.frames[i];
        for (uint32_t k = 0; k < kBones; ++k) CHECK(finite(o.pose[k]));
        CHECK(finite(o.root) && std::isfinite(o.result.cost) && std::isfinite(o.result.time));
        CHECK(o.result.database == kDatabaseBase && o.result.pose_index >= 0 && o.result.play_rate == 1.0f);
        switches += (o.result.flags & AGES_MM_RESULT_SWITCHED) != 0;
        searches += (o.result.flags & AGES_MM_RESULT_SEARCHED) != 0;
        for (uint32_t e = 0; e < o.event_count; ++e) {
            CHECK(o.events[e].user_data == 77 && o.events[e].kind == AGES_CLIP_EVENT_CONTACT);
            ++events;
        }
    }
    CHECK(searches == kFrames);
    CHECK(switches >= 6);
    CHECK(events >= 20);

    // In the middle of each segment: the matching gait plays, and the root
    // moves over the next second as the trajectory asked.
    float worst = 0.0f;
    for (int s = 0; s < 7; ++s) {
        const int from = s * kSegmentFrames + 30;
        int right_clip = 0;
        for (int i = from; i < from + 30; ++i)
            right_clip += first.frames[i].result.clip == kClipBase + kScript[s].gait;
        CHECK(right_clip >= 27);

        // A root-motion delta is in the root's space before it.
        ages_vec3 at = {0, 0, 0};
        ages_quat heading = ages::dmath::quat_identity();
        for (int i = from + 1; i <= from + 30; ++i) {
            const ages_transform& d = first.frames[i].root;
            at = ages::dmath::add(at, ages::dmath::quat_rotate(heading, d.pos));
            heading = ages::dmath::quat_mul(heading, d.rot);
        }
        ages_vec3 p0, p1;
        float a0, a1;
        path().at(float(from) * kDt, &p0, &a0);
        path().at(float(from) * kDt + 1.0f, &p1, &a1);
        const ages_vec3 want =
            ages::dmath::quat_rotate(axis_angle(0, 1, 0, -a0), ages_vec3{p1.x - p0.x, 0.0f, p1.z - p0.z});
        const float error = hypotf(at.x - want.x, at.z - want.z);
        printf("segment %d: clip %llu in %d/30 frames, +1 s root error %.4f m\n", s,
               (unsigned long long)first.frames[from + 15].result.clip, right_clip, double(error));
        worst = fmaxf(worst, error);
    }
    CHECK(worst <= 0.25f);
    printf("script: %d switches, %d events, worst +1 s trajectory error %.4f m\n", switches, events, double(worst));
}

// A vector of a host space as (right, up, forward) metres.
ages_vec3 to_data(const Basis& basis, ages_vec3 v)
{
    const float unit = basis.def.meters_per_unit;
    return ages_vec3{ages::dmath::dot(v, basis.dir({1, 0, 0})) * unit, ages::dmath::dot(v, basis.dir({0, 1, 0})) * unit,
                     ages::dmath::dot(v, basis.dir({0, 0, 1})) * unit};
}

// The same script in the three host spaces: the same clips are picked, and
// bones and root motion agree. The pose index may differ by whole stride
// cycles: those poses are identical, and rounding decides the tie.
void test_spaces()
{
    static Run runs[3];
    for (int s = 0; s < 3; ++s) {
        World w(AGES_MM_SEARCH_PCA_KDTREE, kSpaces[s]);
        const ages_asset_id db = kDatabaseBase;
        run_script(w, create(w, character_desc(&db, 1)), &runs[s]);
    }
    const Basis a{kSpaces[1]};
    float worst = 0.0f;
    int other_clips = 0, other_phases = 0;
    for (int s = 0; s < 3; s += 2) {
        const Basis b{kSpaces[s]};
        for (int i = 0; i < kFrames; ++i) {
            const Output& x = runs[1].frames[i];
            const Output& y = runs[s].frames[i];
            if (x.result.clip != y.result.clip) {
                ++other_clips;
            } else {
                const int cycle = int(kGaits[x.result.clip - kClipBase].period * kRate + 0.5f);
                other_phases += (x.result.pose_index - y.result.pose_index) % cycle != 0;
            }
            const ages_vec3 p = to_data(a, x.root.pos), q = to_data(b, y.root.pos);
            worst = fmaxf(worst, ages::dmath::distance(p, q) / (1.0f + ages::dmath::length(p)));
            for (uint32_t k = 1; k < kBones; ++k) {
                const ages_vec3 u = to_data(a, x.pose[k].pos), v = to_data(b, y.pose[k].pos);
                worst = fmaxf(worst, ages::dmath::distance(u, v) / (1.0f + ages::dmath::length(u)));
                // Rotations, by where they turn the axes.
                for (const ages_vec3 axis : {ages_vec3{1, 0, 0}, ages_vec3{0, 1, 0}}) {
                    const ages_vec3 m = to_data(a, ages::dmath::quat_rotate(x.pose[k].rot, a.dir(axis)));
                    const ages_vec3 n = to_data(b, ages::dmath::quat_rotate(y.pose[k].rot, b.dir(axis)));
                    worst = fmaxf(worst, ages::dmath::distance(
                                             ages::dmath::scale(m, 1.0f / a.def.meters_per_unit),
                                             ages::dmath::scale(n, 1.0f / b.def.meters_per_unit)));
                }
            }
        }
    }
    printf("space invariance: %d other clips, %d other stride phases, worst difference %.2e\n", other_clips,
           other_phases, double(worst));
    CHECK(other_clips == 0 && other_phases == 0);
    CHECK(worst <= 1.0e-4f);
}

// Switching poses must not snap the joints, with the crossfade stack and with
// inertial blending.
void test_blending()
{
    static Run run;
    float worst[3];
    for (int mode = 0; mode < 3; ++mode) {
        World w;
        const ages_asset_id db = kDatabaseBase;
        CharDesc d = character_desc(&db, 1);
        if (mode == 0) d.s.blend_time = 0.0f;
        if (mode == 2) d.s.flags = AGES_MM_CHAR_INERTIAL_BLEND;
        run_script(w, create(w, d), &run);
        worst[mode] = 0.0f;
        for (int i = 1; i < kFrames; ++i) worst[mode] = fmaxf(worst[mode], joint_change(run.frames[i - 1], run.frames[i]));
        for (int i = 0; i < kFrames; ++i)
            for (uint32_t k = 0; k < kBones; ++k) CHECK(finite(run.frames[i].pose[k]));
    }
    printf("largest joint step: no blend %.3f rad, crossfade %.3f rad, inertial %.3f rad\n", double(worst[0]),
           double(worst[1]), double(worst[2]));
    CHECK(worst[1] <= worst[0] + 1.0e-4f);
    CHECK(worst[2] <= worst[0] + 1.0e-4f);
}

void test_state()
{
    static Run straight, resumed;
    for (int inertial = 0; inertial < 2; ++inertial) {
        World a, b;
        const ages_asset_id db = kDatabaseBase;
        CharDesc d = character_desc(&db, 1);
        d.s.flags = inertial ? AGES_MM_CHAR_INERTIAL_BLEND : 0u;
        const ages_mm_character c = create(a, d);
        const int cut = 3 * kSegmentFrames + 2;
        run_script(a, c, &straight, 0, cut);
        Bytes state{ages::Host(&a.lib.host.api)};
        const ages_writer w = state.writer();
        CHECK(a.lib.desc->state_save(a.lib.ctx, &w) == AGES_OK);
        run_script(a, c, &straight, cut, cut + 90);
        CHECK(b.lib.desc->state_load(b.lib.ctx, state.data.data(), state.data.size()) == AGES_OK);
        run_script(b, c, &resumed, cut, cut + 90);
        CHECK(memcmp(&straight.frames[cut], &resumed.frames[cut], 90 * sizeof(Output)) == 0);

        // Damaged states are refused and leave nothing behind.
        for (uint64_t size = 0; size < state.data.size(); size += 211)
            CHECK(b.lib.desc->state_load(b.lib.ctx, state.data.data(), size) < 0);
        CHECK(b.lib.api->mm_destroy(b.lib.ctx, c) == AGES_ERR_INVALID_HANDLE);
        state.data.clear();
    }
}

void test_flags_and_handles()
{
    World w;
    const ages_asset_id db = kDatabaseBase;
    CharDesc d = character_desc(&db, 1);
    d.s.search_throttle_time = 0.5f;
    const uint32_t curve = 12345;
    d.curve_count = 1;
    d.curve_name_ids = &curve;
    const ages_mm_character c = create(w, d);
    Drive drive;
    Output out = {};

    int searched = 0;
    for (int i = 0; i < 60; ++i) {
        drive.set(w.basis, i);
        step(w, c, drive.input, &out);
        searched += (out.result.flags & AGES_MM_RESULT_SEARCHED) != 0;
    }
    CHECK(searched >= 3 && searched <= 5);
    drive.set(w.basis, 60, AGES_MM_INPUT_FORCE_SEARCH);
    step(w, c, drive.input, &out);
    CHECK(out.result.flags & AGES_MM_RESULT_SEARCHED);

    ages_mm_candidate candidates[16];
    uint32_t count = 0;
    CHECK(w.lib.api->mm_debug_candidates(w.lib.ctx, c, candidates, 16, &count) == AGES_OK);
    CHECK(count >= 1 && count <= 16);
    for (uint32_t i = 0; i < count; ++i) {
        CHECK(std::isfinite(candidates[i].cost) && candidates[i].pose_index >= 0);
        CHECK(!i || candidates[i - 1].cost <= candidates[i].cost);
        CHECK(candidates[i].channel_cost[0] >= 0.0f && candidates[i].channel_cost[1] >= 0.0f);
    }

    drive.set(w.basis, 100, AGES_MM_INPUT_NO_SEARCH);
    const float before = out.result.time;
    step(w, c, drive.input, &out);
    CHECK(!(out.result.flags & (AGES_MM_RESULT_SEARCHED | AGES_MM_RESULT_SWITCHED)));
    CHECK(out.result.time != before);

    // RESET starts over: the same output as a new character.
    const ages_mm_character fresh = create(w, d);
    Output a = {}, b = {};
    drive.set(w.basis, 200, AGES_MM_INPUT_RESET);
    step(w, c, drive.input, &a);
    step(w, fresh, drive.input, &b);
    CHECK(memcmp(&a, &b, sizeof(Output)) == 0);

    // Swapping the database list takes effect and moves the references.
    ages_mm_db_entry idle = entry(kClipBase);
    const ages_asset_id second = kDatabaseBase + 1;
    w.cook(second, &idle, 1, AGES_MM_SEARCH_BRUTE_FORCE);
    CHECK(w.lib.api->mm_set_databases(w.lib.ctx, c, &second, 1) == AGES_OK);
    CHECK(w.lib.api->asset_unregister(w.lib.ctx, second) == AGES_ERR_STATE);
    drive.set(w.basis, 201);
    step(w, c, drive.input, &out);
    CHECK(out.result.database == second && out.result.clip == kClipBase);
    const ages_asset_id missing = 999999;
    CHECK(w.lib.api->mm_set_databases(w.lib.ctx, c, &missing, 1) == AGES_ERR_NOT_FOUND);
    CHECK(w.lib.api->mm_set_databases(w.lib.ctx, c, &second, 0) == AGES_ERR_INVALID_ARG);

    // Two databases: the running one wins when it is the better match.
    const ages_asset_id both[2] = {second, kDatabaseBase};
    CHECK(w.lib.api->mm_set_databases(w.lib.ctx, c, both, 2) == AGES_OK);
    drive.set(w.basis, 150);  // walking
    step(w, c, drive.input, &out);
    CHECK(out.result.database == kDatabaseBase);

    // Non-finite input must not spread.
    drive.set(w.basis, 202);
    drive.input.world_from_model.pos.x = NAN;
    drive.input.play_rate_multiplier = NAN;
    drive.samples[1].position.z = NAN;
    step(w, c, drive.input, &out);
    for (uint32_t k = 0; k < kBones; ++k) CHECK(finite(out.pose[k]));
    drive.set(w.basis, 203);
    drive.input.trajectory = nullptr;
    step(w, c, drive.input, &out);
    for (uint32_t k = 0; k < kBones; ++k) CHECK(finite(out.pose[k]));

    CHECK(w.lib.api->mm_destroy(w.lib.ctx, c) == AGES_OK);
    CHECK(w.lib.api->mm_destroy(w.lib.ctx, c) == AGES_ERR_INVALID_HANDLE);
    CHECK(w.lib.api->mm_debug_candidates(w.lib.ctx, c, candidates, 16, &count) == AGES_ERR_INVALID_HANDLE);
    CHECK(w.lib.api->mm_destroy(w.lib.ctx, fresh) == AGES_OK);
    CHECK(w.lib.api->asset_unregister(w.lib.ctx, second) == AGES_OK);

    ages_mm_character none = {};
    CharDesc bad = d;
    bad.version = 99;
    CHECK(w.lib.api->mm_create(w.lib.ctx, &bad, &none) == AGES_ERR_VERSION);
    bad = d, bad.database_count = 0;
    CHECK(w.lib.api->mm_create(w.lib.ctx, &bad, &none) == AGES_ERR_INVALID_ARG);
    bad = d, bad.s.blend_time = -1.0f;
    CHECK(w.lib.api->mm_create(w.lib.ctx, &bad, &none) == AGES_ERR_INVALID_ARG);
    bad = d, bad.s.max_active_blends = 1000;
    CHECK(w.lib.api->mm_create(w.lib.ctx, &bad, &none) == AGES_ERR_INVALID_ARG);
    bad = d, bad.databases = &missing;
    CHECK(w.lib.api->mm_create(w.lib.ctx, &bad, &none) == AGES_ERR_NOT_FOUND);
    bad = d, bad.skeleton = missing;
    CHECK(w.lib.api->mm_create(w.lib.ctx, &bad, &none) == AGES_ERR_NOT_FOUND);
    CHECK(none.id == AGES_NULL_ID);

    // Allocation failures leave nothing behind (checked by Library's count).
    d.s.flags = AGES_MM_CHAR_INERTIAL_BLEND;
    for (long n = 0; n < 12; ++n) {
        w.lib.host.fail_after = n;
        ages_mm_character t = {};
        const ages_result r = w.lib.api->mm_create(w.lib.ctx, &d, &t);
        w.lib.host.fail_after = -1;
        if (r == AGES_OK) CHECK(w.lib.api->mm_destroy(w.lib.ctx, t) == AGES_OK);
        else CHECK(r == AGES_ERR_OUT_OF_MEMORY);
    }
}

double seconds()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return double(t.tv_sec) + 1.0e-9 * double(t.tv_nsec);
}

// Not asserted: single-thread cost of 100 characters that search a database of
// about 20k poses every frame.
void time_characters()
{
    World w;
    static ages_mm_db_entry entries[70];
    register_variants(w.lib, w.basis, entries, 70);
    const ages_asset_id big = kDatabaseBase + 1;
    w.cook(big, entries, 70, AGES_MM_SEARCH_PCA_KDTREE);
    ages_mm_database_info info = {};
    info.size = sizeof info;
    info.version = AGES_MM_DATABASE_INFO_VERSION;
    CHECK(w.lib.api->database_info(w.lib.ctx, big, &info) == AGES_OK);

    constexpr int kCount = 100, kRounds = 60;
    static ages_mm_character characters[kCount];
    static ages_mm_input inputs[kCount];
    static Drive drives[kCount];
    static ages_transform poses[kCount * kBones], roots[kCount];
    static uint32_t offsets[kCount];
    const CharDesc d = character_desc(&big, 1);
    for (int i = 0; i < kCount; ++i) characters[i] = create(w, d), offsets[i] = uint32_t(i) * kBones;
    ages_mm_frame f = {};
    f.size = sizeof f;
    f.version = AGES_MM_FRAME_VERSION;
    f.dt = kDt;
    f.instances = characters;
    f.instance_count = kCount;
    f.inputs = inputs;
    f.poses = poses;
    f.pose_offsets = offsets;
    f.root_motion = roots;
    double spent = 0.0;
    for (int r = 0; r < kRounds; ++r) {
        for (int i = 0; i < kCount; ++i) {
            drives[i].set(w.basis, (i * 6 + r) % kFrames);
            inputs[i] = drives[i].input;
        }
        const double t0 = seconds();
        w.lib.api->mm_update_range(w.lib.ctx, &f, 0, kCount, 0);
        spent += seconds() - t0;
    }
    printf("timing: %d characters, %u poses, KD, search every frame: %.1f us per character\n", kCount,
           info.pose_count, spent * 1.0e6 / double(kCount * kRounds));
}

// Not asserted: single-thread cost of 100 inertializers of 65 bones, always
// blending (a switch every 12 frames, 0.4 s blends).
void time_inertializers()
{
    constexpr int kCount = 100, kFrameCount = 240, kRig = 65;
    for (int method = 0; method < 2; ++method) {
        Library lib;
        register_skeleton(lib, kSkeletonId, kRig);
        static ages_inertializer instances[kCount];
        static ages_transform poses[kCount * kRig], source[2][kRig];
        static uint32_t offsets[kCount];
        static ages_inertialize_request requests[kCount];
        for (int v = 0; v < 2; ++v)
            for (int b = 0; b < kRig; ++b) {
                source[v][b] = ages_transform{};
                source[v][b].rot = axis_angle(0, 1, 0, 0.01f * float(b) + 0.4f * float(v));
                source[v][b].pos = ages_vec3{0.0f, 0.1f + 0.01f * float(v), 0.0f};
                source[v][b].scale = ages_vec3{1, 1, 1};
            }
        ages_inertializer_desc d = {};
        d.size = sizeof d;
        d.version = AGES_INERTIALIZER_DESC_VERSION;
        d.skeleton = kSkeletonId;
        const ages_inertializer_settings settings = inertial_settings(method);
        d.settings = &settings;
        for (int i = 0; i < kCount; ++i) {
            CHECK(lib.api->inertializer_create(lib.ctx, &d, &instances[i]) == AGES_OK);
            offsets[i] = uint32_t(i) * kRig;
        }
        ages_inertialize_frame f = {};
        f.size = sizeof f;
        f.version = AGES_INERTIALIZE_FRAME_VERSION;
        f.dt = 1.0f / 60.0f;
        f.instances = instances;
        f.instance_count = kCount;
        f.poses = poses;
        f.pose_offsets = offsets;
        double spent = 0.0;
        for (int frame = 0; frame < kFrameCount; ++frame) {
            for (int i = 0; i < kCount; ++i)
                memcpy(poses + offsets[i], source[(frame / 12) % 2], sizeof source[0]);
            if (frame && frame % 12 == 0) {
                for (int i = 0; i < kCount; ++i) {
                    requests[i] = ages_inertialize_request{};
                    requests[i].inst = instances[i];
                    requests[i].duration = 0.4f;
                    requests[i].ease = -1;
                }
                CHECK(lib.api->inertialize_request(lib.ctx, requests, kCount) == AGES_OK);
            }
            const double t0 = seconds();
            lib.api->inertialize_range(lib.ctx, &f, 0, kCount, 0);
            spent += seconds() - t0;
        }
        printf("timing: %s, %d bones: %.2f us per instance\n", method ? "dead blend" : "inertialization", kRig,
               spent * 1.0e6 / double(kCount * kFrameCount));
    }
}

}  // namespace

int main()
{
    test_script();
    test_spaces();
    test_blending();
    test_state();
    test_flags_and_handles();
    time_characters();
    time_inertializers();
    printf("AGES-PASS motion mm character\n");
    return 0;
}
