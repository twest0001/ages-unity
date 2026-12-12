// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/GameplayTargetingSystem/Source/GameplayTargetingSystem/Private/Tasks/
//           (selection dedupe, filter order, sort scores, cylinder cut)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

// Targeting through the public table, with hand-made job replies.

#include "../../tests/gplay_test.hpp"
#include "ages/core/dmath.hpp"

using namespace gptest;

namespace {

constexpr uint64_t kPreset = 1, kSource = 100;

// TestHost leaves the axes zero.
void z_up(Library& lib)
{
    lib.host.space.up = ages_vec3{0.0f, 0.0f, 1.0f};
    lib.host.space.forward = ages_vec3{1.0f, 0.0f, 0.0f};
    lib.host.space.right = ages_vec3{0.0f, 1.0f, 0.0f};
    lib.host.space.handedness = AGES_HANDED_RIGHT;
    lib.host.space.meters_per_unit = 1.0f;
}

ages_gplay_target_task_def task(uint32_t type, uint32_t flags = 0, uint32_t shape = 0)
{
    ages_gplay_target_task_def d = {};
    d.type = type;
    d.flags = flags;
    d.shape = shape;
    return d;
}

Bytes preset(const std::vector<ages_gplay_target_task_def>& tasks, const std::vector<uint32_t>& tag_ids = {})
{
    ages_gplay_target_header h = {AGES_GPLAY_TARGET_MAGIC, AGES_GPLAY_ASSET_VERSION, 0, uint32_t(tasks.size()),
                                  uint32_t(tag_ids.size()), 0};
    h.total_size = uint32_t(sizeof(h) + tasks.size() * sizeof(ages_gplay_target_task_def) + tag_ids.size() * 4u);
    Bytes b;
    append(b, h);
    for (const auto& t : tasks) append(b, t);
    for (uint32_t id : tag_ids) append(b, id);
    return b;
}

ages_gplay_target_request start(Library& lib)
{
    ages_gplay_target_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_GPLAY_TARGET_DESC_VERSION;
    d.preset_id = kPreset;
    d.source = kSource;
    d.source_transform.rot = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
    d.aim = d.source_transform.rot;
    ages_gplay_target_request r = {0};
    CHECK(lib.api->target_start(lib.ctx, lib.world, &d, &r) == AGES_OK);
    return r;
}

std::vector<ages_gplay_target_job> step(Library& lib)
{
    uint32_t n = 0, written = 0;
    CHECK(lib.api->target_count(lib.ctx, lib.world, &n) == AGES_OK);
    std::vector<ages_gplay_target_job> jobs(n ? n : 1);
    const ages_view view = {jobs.data(), n, sizeof(ages_gplay_target_job), 0};
    CHECK(lib.api->target_step_range(lib.ctx, lib.world, 0, n, &view, &written) == AGES_OK);
    jobs.resize(written);
    return jobs;
}

ages_gplay_target_hit hit(uint64_t entity, float x, float y = 0.0f, float z = 0.0f)
{
    ages_gplay_target_hit h = {};
    h.entity = entity;
    h.entity_location = ages_vec3{x, y, z};
    return h;
}

ages_result answer(Library& lib, const ages_gplay_target_job& job, const std::vector<ages_gplay_target_hit>& hits)
{
    const ages_gplay_target_reply r = {job.request, job.task_index, uint32_t(hits.size()), hits.data(), nullptr, nullptr};
    return lib.api->target_resolve(lib.ctx, lib.world, &r, 1);
}

std::vector<ages_gplay_target_hit> results(Library& lib, ages_gplay_target_request r)
{
    std::vector<ages_gplay_target_hit> out(AGES_GPLAY_MAX_TARGETS);
    uint32_t n = 0;
    CHECK(lib.api->target_results(lib.ctx, lib.world, r, out.data(), uint32_t(out.size()), &n) == AGES_OK);
    out.resize(n);
    return out;
}

std::vector<uint64_t> entities(Library& lib, ages_gplay_target_request r)
{
    std::vector<uint64_t> e;
    for (const auto& h : results(lib, r)) e.push_back(h.entity);
    return e;
}

// GP-B-1 and GP-B-4.
void selection_and_filter()
{
    Library lib;
    z_up(lib);
    lib.create_world();
    ages_gplay_target_task_def select = task(AGES_GPLAY_TASK_SELECT_AOE, AGES_GPLAY_TASKF_IGNORE_SOURCE,
                                             AGES_GPLAY_AOE_SPHERE);
    select.radius = 5.0f;
    ages_gplay_target_task_def filter = task(AGES_GPLAY_TASK_FILTER_CLASS);
    filter.ignored_count = 1;
    CHECK(lib.add(kPreset, preset({select, filter}, {7u})) == AGES_OK);
    const ages_gplay_target_request r = start(lib);
    const auto jobs = step(lib);
    CHECK(jobs.size() == 1 && jobs[0].kind == AGES_GPLAY_JOB_OVERLAP && jobs[0].geom == AGES_GPLAY_GEOM_SPHERE);

    ages_gplay_target_reply bad = {jobs[0].request, jobs[0].task_index, 3, nullptr, nullptr, nullptr};
    CHECK(lib.api->target_resolve(lib.ctx, lib.world, &bad, 1) == AGES_ERR_INVALID_ARG);
    bad.count = 0;
    bad.task_index = 5;  // stale: dropped
    CHECK(lib.api->target_resolve(lib.ctx, lib.world, &bad, 1) == AGES_OK);
    CHECK(results(lib, r).empty());

    std::vector<ages_gplay_target_hit> hits = {hit(1, 1), hit(2, 2), hit(2, 2), hit(kSource, 0), hit(3, 3),
                                               hit(4, 4), hit(5, 5)};
    for (auto& h : hits)
        if (h.entity == 2 || h.entity == 3) {
            h.tags.count = 1;
            h.tags.ids[0] = 7u;
        }
    CHECK(answer(lib, jobs[0], hits) == AGES_OK);
    CHECK(step(lib).empty());
    // 1 2 3 4 5 from the back: 3 is replaced by 5, then 2 by 4.
    CHECK((entities(lib, r) == std::vector<uint64_t>{1, 4, 5}));
    printf("AGES-PASS GP-B-1\nAGES-PASS GP-B-4\n");
}

// GP-B-2.
void distance_sort()
{
    Library lib;
    z_up(lib);
    lib.create_world();
    const ages_gplay_target_task_def select = task(AGES_GPLAY_TASK_SELECT_HOST);
    const ages_gplay_target_task_def sort = task(AGES_GPLAY_TASK_SORT_DISTANCE, AGES_GPLAY_TASKF_ASCENDING);
    CHECK(lib.add(kPreset, preset({select, sort})) == AGES_OK);
    ages_gplay_target_request r = start(lib);
    auto jobs = step(lib);
    CHECK(jobs.size() == 1 && jobs[0].kind == AGES_GPLAY_JOB_HOST_SELECT);
    CHECK(answer(lib, jobs[0], {hit(1, 4), hit(2, 2)}) == AGES_OK);
    CHECK(step(lib).empty());
    const auto sorted = results(lib, r);
    CHECK(sorted.size() == 2 && sorted[0].entity == 2 && sorted[0].score == 0.25f && sorted[1].score == 1.0f);

    CHECK(lib.api->target_release(lib.ctx, lib.world, r) == AGES_OK);
    r = start(lib);
    jobs = step(lib);
    CHECK(answer(lib, jobs[0], {hit(3, 0), hit(4, 0)}) == AGES_OK);
    step(lib);
    const auto zero = results(lib, r);
    CHECK(zero.size() == 2 && zero[0].entity == 3 && zero[0].score == 0.0f && zero[1].score == 0.0f);
    printf("AGES-PASS GP-B-2\n");
}

// GP-B-3: the cylinder is cut in the plane normal to the host's up axis.
void cylinder()
{
    for (int convention = 0; convention < 2; ++convention) {
        Library lib;
        z_up(lib);
        if (convention == 1) {
            lib.host.space.up = ages_vec3{0.0f, 1.0f, 0.0f};
            lib.host.space.forward = ages_vec3{0.0f, 0.0f, 1.0f};
            lib.host.space.right = ages_vec3{1.0f, 0.0f, 0.0f};
            lib.host.space.handedness = AGES_HANDED_LEFT;
        }
        const ages_space& s = lib.host.space;
        lib.create_world();
        ages_gplay_target_task_def select = task(AGES_GPLAY_TASK_SELECT_AOE, 0, AGES_GPLAY_AOE_CYLINDER);
        select.half_extents[0] = 2.0f;
        select.half_extents[2] = 10.0f;
        CHECK(lib.add(kPreset, preset({select})) == AGES_OK);
        const ages_gplay_target_request r = start(lib);
        const auto jobs = step(lib);
        CHECK(jobs.size() == 1 && jobs[0].geom == AGES_GPLAY_GEOM_BOX);
        // (forward, right, up) of each entity, mapped into the host's space.
        const float scene[3][3] = {{1.0f, 1.0f, 8.0f}, {1.9f, 1.9f, 0.0f}, {0.0f, -1.5f, -3.0f}};
        std::vector<ages_gplay_target_hit> hits;
        for (uint64_t i = 0; i < 3; ++i) {
            const float f = scene[i][0], rt = scene[i][1], u = scene[i][2];
            hits.push_back(hit(i + 1, f * s.forward.x + rt * s.right.x + u * s.up.x,
                               f * s.forward.y + rt * s.right.y + u * s.up.y,
                               f * s.forward.z + rt * s.right.z + u * s.up.z));
        }
        CHECK(answer(lib, jobs[0], hits) == AGES_OK);
        CHECK((entities(lib, r) == std::vector<uint64_t>{1, 3}));
    }
    printf("AGES-PASS GP-B-3\n");
}

// GP-B-5: one request at a time gives the same jobs as one call.
void split_range()
{
    Library lib;
    z_up(lib);
    lib.create_world();
    ages_gplay_target_task_def select = task(AGES_GPLAY_TASK_SELECT_TRACE, 0, AGES_GPLAY_TRACE_LINE);
    select.length = 10.0f;
    CHECK(lib.add(kPreset, preset({select})) == AGES_OK);
    start(lib);
    start(lib);
    std::vector<ages_gplay_target_job> jobs(2);
    for (uint32_t i = 0; i < 2; ++i) {
        uint32_t written = 0;
        const ages_view view = {&jobs[i], 1, sizeof(ages_gplay_target_job), 0};
        CHECK(lib.api->target_step_range(lib.ctx, lib.world, i, i + 1, &view, &written) == AGES_OK);
        CHECK(written == 1);
    }
    CHECK(jobs[0].request.id != jobs[1].request.id);
    CHECK(jobs[0].kind == AGES_GPLAY_JOB_RAYCAST && memcmp(&jobs[0].end, &jobs[1].end, sizeof(ages_vec3)) == 0);
    CHECK(step(lib).empty());  // both are waiting
    printf("AGES-PASS GP-B-5\n");
}

// GP-B-6: a request saved while a job is out asks for it again after loading.
void swap_with_a_job_out()
{
    const Bytes asset = preset({task(AGES_GPLAY_TASK_SELECT_HOST)});
    Bytes blob;
    ages_gplay_world world;
    ages_gplay_target_request r;
    {
        Library old;
        z_up(old);
        old.create_world();
        CHECK(old.add(kPreset, asset) == AGES_OK);
        r = start(old);
        CHECK(step(old).size() == 1);
        const ages_writer writer = {&blob, write_fn};
        CHECK(old.desc->state_save(old.ctx, &writer) == AGES_OK);
        world = old.world;
    }
    Library next;
    z_up(next);
    CHECK(next.add(kPreset, asset) == AGES_OK);
    CHECK(next.desc->state_load(next.ctx, blob.data(), blob.size()) == AGES_OK);
    next.world = world;
    const auto jobs = step(next);
    CHECK(jobs.size() == 1 && jobs[0].request.id == r.id);
    CHECK(answer(next, jobs[0], {hit(8, 1)}) == AGES_OK);
    CHECK((entities(next, r) == std::vector<uint64_t>{8}));
    printf("AGES-PASS GP-B-6\n");
}

bool near3(ages_vec3 a, ages_vec3 b)
{
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return x * x + y * y + z * z < 1e-6f;
}

// (forward, right, up) in the host's space.
ages_vec3 in_space(const ages_space& s, float f, float r, float u)
{
    return ages_vec3{f * s.forward.x + r * s.right.x + u * s.up.x, f * s.forward.y + r * s.right.y + u * s.up.y,
                     f * s.forward.z + r * s.right.z + u * s.up.z};
}

// Offsets, explicit directions and the swept frame follow ages_space.
void trace_offsets_and_frames()
{
    for (int convention = 0; convention < 2; ++convention) {
        Library lib;
        z_up(lib);
        if (convention == 1) {
            lib.host.space.up = ages_vec3{0.0f, 1.0f, 0.0f};
            lib.host.space.forward = ages_vec3{0.0f, 0.0f, 1.0f};
            lib.host.space.right = ages_vec3{1.0f, 0.0f, 0.0f};
            lib.host.space.handedness = AGES_HANDED_LEFT;
        }
        const ages_space& s = lib.host.space;
        lib.create_world();
        ages_gplay_target_task_def sweep = task(AGES_GPLAY_TASK_SELECT_TRACE, 0, AGES_GPLAY_TRACE_BOX);
        sweep.offset[0] = 1.0f;
        sweep.offset[1] = 2.0f;
        sweep.offset[2] = 3.0f;
        sweep.direction[1] = 1.0f;  // to the right
        sweep.length = 10.0f;
        CHECK(lib.add(kPreset, preset({sweep})) == AGES_OK);
        start(lib);
        const auto jobs = step(lib);
        CHECK(jobs.size() == 1 && jobs[0].kind == AGES_GPLAY_JOB_SWEEP && jobs[0].geom == AGES_GPLAY_GEOM_BOX);
        CHECK(near3(jobs[0].start, in_space(s, 1.0f, 2.0f, 3.0f)));
        CHECK(near3(jobs[0].end, in_space(s, 1.0f, 12.0f, 3.0f)));
        CHECK(near3(ages::dmath::quat_rotate(jobs[0].rot, s.forward), s.right));
        CHECK(near3(ages::dmath::quat_rotate(jobs[0].rot, s.up), s.up));
        CHECK(near3(jobs[0].axis, s.up));
    }
}

// A relative offset turns with the source; the aim does not.
void relative_offset()
{
    Library lib;
    z_up(lib);
    lib.create_world();
    ages_gplay_target_task_def line = task(AGES_GPLAY_TASK_SELECT_TRACE, AGES_GPLAY_TASKF_RELATIVE_OFFSET,
                                           AGES_GPLAY_TRACE_LINE);
    line.offset[0] = 1.0f;
    line.offset[1] = 2.0f;
    line.offset[2] = 3.0f;
    line.length = 10.0f;
    CHECK(lib.add(kPreset, preset({line})) == AGES_OK);
    ages_gplay_target_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_GPLAY_TARGET_DESC_VERSION;
    d.preset_id = kPreset;
    d.source = kSource;
    d.source_transform.rot = ages_quat{0.0f, 0.0f, 0.70710678f, 0.70710678f};  // a quarter turn about up
    d.aim = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
    ages_gplay_target_request r = {0};
    CHECK(lib.api->target_start(lib.ctx, lib.world, &d, &r) == AGES_OK);
    const auto jobs = step(lib);
    CHECK(jobs.size() == 1);
    CHECK(near3(jobs[0].start, ages_vec3{-2.0f, 1.0f, 3.0f}));
    CHECK(near3(jobs[0].end, ages_vec3{8.0f, 1.0f, 3.0f}));
}

// The first AGES_GPLAY_MAX_TARGETS stay; the rest are dropped.
void target_limit()
{
    Library lib;
    z_up(lib);
    lib.create_world();
    CHECK(lib.add(kPreset, preset({task(AGES_GPLAY_TASK_SELECT_HOST)})) == AGES_OK);
    const ages_gplay_target_request r = start(lib);
    const auto jobs = step(lib);
    std::vector<ages_gplay_target_hit> hits;
    for (uint64_t i = 1; i <= AGES_GPLAY_MAX_TARGETS + 44u; ++i) hits.push_back(hit(i, 0));
    CHECK(answer(lib, jobs[0], hits) == AGES_OK);
    step(lib);
    const auto e = entities(lib, r);
    CHECK(e.size() == AGES_GPLAY_MAX_TARGETS && e.front() == 1 && e.back() == AGES_GPLAY_MAX_TARGETS);
}

}  // namespace

int main()
{
    selection_and_filter();
    distance_sort();
    cylinder();
    split_range();
    swap_with_a_job_out();
    trace_offsets_and_frames();
    relative_offset();
    target_limit();
    printf("targeting tests passed\n");
    return 0;
}
